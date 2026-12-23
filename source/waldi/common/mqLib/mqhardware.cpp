#include "mqhardware.h"

#include "synthLib/midiBufferParser.h"
#include "synthLib/deviceException.h"

#include <algorithm>
#include <cstdlib>	// getenv, strtoul
#include <cstring>	// memcpy

namespace mqLib
{
	Hardware::Hardware(const ROM& _rom, const DeviceModel _model, const bool _qVoiceExpansion)
		: wLib::Hardware(44100)
		, m_rom(_rom)
		, m_model(_model)
		, m_useMultipleDsps(usesMultipleDsps(_model))
		, m_expansionDsps(_model == DeviceModel::Q && _qVoiceExpansion)
		, m_uc(m_rom, _model, m_expansionDsps)
		, m_midi(m_uc.getQSM(), 44100)
	{
		if(!m_rom.isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing);

		const auto dspMemoryMap = MqDsp::getMemoryMap(_model);

		if (m_useMultipleDsps)
		{
			// the voice expansion board of the Q adds the voice DSPs D and E, see MqMc's host ports
			const uint32_t dspCount = m_expansionDsps ? 5 : 3;

			for (uint32_t i = 0; i < dspCount; ++i)
				m_dsps.push_back(std::make_unique<MqDsp>(*this, m_uc.getHdi08(i), i, dspMemoryMap));

			// On real VE/Q hardware, Port C bit 4 (FST pin) is physically tied high on
			// Set Port C bits for voice DSP role detection.
			// The firmware at P:$E1C checks PDRC bit 2 to determine master/slave:
			//   bit 2 = 1: master voice DSP (first in chain, receives from ADC)
			//   bit 2 = 0: slave voice DSP (subsequent, receives from previous voice DSP)
			// Bit 4 ($10) is also set (purpose TBD, possibly expansion-related).
			for (size_t i = 1; i < m_dsps.size(); ++i)
			{
				auto& portC = m_dsps[i]->getPeriph().getPortC();
				const uint8_t bits = (i == 1) ? 0x14 : 0x10;  // bit 2 set for first voice DSP only
				portC.setControl(bits);
				portC.hostWrite(bits);
			}

			// Set ESAI clock dividers so frame rates are aligned from the first frame: a divider of n advances the slot
			// counter once every n+1 ticks, divider = 32 / words per frame - 1. A sends 2 words to the DAC, the head of
			// the voice chain receives 2 from the ADC, every other port moves 32. With the voice expansion the OS makes
			// D the head (measured from TCCR/RCCR), B then receives 32 words like C
			for (uint32_t i = 0; i < m_dsps.size(); ++i)
			{
				const uint32_t tx = i == 0 ? 15 : 0;
				const uint32_t rx = i == getChainHeadDsp() ? 15 : 0;
				m_dsps[i]->getPeriph().getEsaiClock().setEsaiDivider(&m_dsps[i]->getPeriph().getEsai(), tx, rx);
			}
		}
		else
		{
			m_dsps.push_back(std::make_unique<MqDsp>(*this, m_uc.getHdi08(0), 0, dspMemoryMap));
		}

		// Q uses a PIC for front panel communication via QSPI
		if (_model == DeviceModel::Q)
		{
			m_qPic = std::make_unique<QPic>(m_uc);

			// Feed MIDI input at the speed of a MIDI cable (31250 baud, 10 bits per byte). Handed over as fast as
			// the firmware reads them, bytes that arrive while it transmits dumps get lost: a sound written to the
			// Q while it still answered the editor's requests arrived with bytes missing and played far too quietly.
			m_midi.setByteDelay(10.0f / 31250.0f);

			// Q boot completion: detected via Port F direction change.
			// The OS configures Port F after DSP firmware is loaded and
			// the main loop starts. Combined with m_allDspsBooted, this
			// ensures the boot pump runs through the full DSP init sequence.
			m_uc.getPortF().setDirectionChangeCallback([&](const mc68k::Port& _port)
			{
				if(_port.getDirection() != 0 && !m_bootCompleted)
				{
					m_bootCompleted = true;
					setGlobalDefaultParameters();
				}
			});
		}
		else
		{
			m_uc.getPortF().setDirectionChangeCallback([&](const mc68k::Port& _port)
			{
				if(_port.getDirection() == 0xff)
					setGlobalDefaultParameters();
			});
		}
	}

	Hardware::~Hardware()
	{
		// Stop every DSP thread BEFORE any DSP is destroyed. The voice-DSP ESAI
		// callbacks installed by initVoiceExpansion route audio into sibling DSPs'
		// RX rings; if a DSP thread is still running while a sibling DSP is being
		// torn down it writes into freed memory (use-after-free at shutdown).
		// DSPThread::terminate() ->
		// DSP::terminate() -> Audio::terminate() replaces each ESAI callback with a no-op
		// and gates readRX/writeTX, and wakes any blocked ring waits so join() cannot hang.
		// Terminate all first, then join all (previously only DSP A's callback was cleared,
		// leaving the voice DSPs B/C live -> intermittent crash or hang at teardown).
		// Q: a voice DSP that waits for the other one or for room in A's input returns, A waiting for the bus too
		m_qBus.terminate();
		m_qFxInput.terminate();
		for (auto& dsp : m_dsps)
			dsp->terminateThread();
		for (auto& dsp : m_dsps)
		{
			if (dsp->hasThread())
				dsp->thread().join();
		}
	}

	void Hardware::process()
	{
		processUcCycle();
	}

	void Hardware::setBootMode(const BootMode _mode)
	{
		auto setButton = [&](const Buttons::ButtonType _type, const bool _pressed = true)
		{
			m_uc.getButtons().setButton(_type, _pressed);
		};

		switch (_mode)
		{
		case BootMode::Default:
			setButton(Buttons::ButtonType::Inst1, false);
			setButton(Buttons::ButtonType::Inst3, false);
			setButton(Buttons::ButtonType::Shift, false);
			setButton(Buttons::ButtonType::Global, false);
			setButton(Buttons::ButtonType::Multi, false);
			setButton(Buttons::ButtonType::Play, false);
			break;
		case BootMode::FactoryTest:
			setButton(Buttons::ButtonType::Inst1);
			setButton(Buttons::ButtonType::Global);
			break;
		case BootMode::EraseFlash:
			setButton(Buttons::ButtonType::Inst3);
			setButton(Buttons::ButtonType::Global);
			break;
		case BootMode::WaitForSystemDump:
			setButton(Buttons::ButtonType::Shift);
			setButton(Buttons::ButtonType::Global);
			break;
		case BootMode::DspClockResetAndServiceMode:
			setButton(Buttons::ButtonType::Multi);
			break;
		case BootMode::ServiceMode:
			setButton(Buttons::ButtonType::Global);
			break;
		case BootMode::MemoryGame:
			setButton(Buttons::ButtonType::Global);
			setButton(Buttons::ButtonType::Play);
			break;
		}
	}

	void Hardware::resetMidiCounter()
	{
		// wait for DSP to enter blocking state

		const auto& esai = m_dsps.front()->getPeriph().getEsai();

		auto& inputs = esai.getAudioInputs();
		auto& outputs = esai.getAudioOutputs();

		// the Q's DSP A reads the bus instead of its ESAI ring, see initQBus
		auto inputCount = [&]() -> size_t
		{
			if (m_model == DeviceModel::Q)
				return static_cast<size_t>(m_qFxInput.writeCount() - m_qFxInput.readCount(m_qFxInputConsumer));
			return inputs.size();
		};

		while(inputCount() > 2 && !outputs.full())
			std::this_thread::yield();

		m_midiOffsetCounter = 0;
	}

	void Hardware::hdiProcessUCtoDSPNMIIrq()
	{
		// QS6 is connected to DSP NMI pin but I've never seen this being triggered
#if SUPPORT_NMI_INTERRUPT
		const uint8_t requestNMI = m_uc.requestDSPinjectNMI();

		if(m_requestNMI && !requestNMI)
		{
//			LOG("uc request DSP NMI");
			m_dsps.front()->hdiSendIrqToDSP(dsp56k::Vba_NMI);

			m_requestNMI = requestNMI;
		}
#endif
	}

	// Convert a TX frame to an RX frame for ESAI routing between DSPs.
	// TX slots have 6 words, RX slots have 4 — copy the first 4 words of each slot.
	static void txToRx(const dsp56k::Audio::TxFrame& _tx, dsp56k::Audio::RxFrame& _rx)
	{
		_rx.resize(_tx.size());
		for (uint32_t s = 0; s < _tx.size(); ++s)
		{
			for (uint32_t w = 0; w < dsp56k::Audio::RxRegisterCount; ++w)
				_rx[s][w] = _tx[s][w];
		}
	}

	// Build an all-zero (silent) RX frame of _slots slots. The ESAI "ADC
	// replacement" feeds below must WRITE the silence they intend: an
	// Audio::Frame only carries the slots a producer actually writes -
	// resize() alone sets the slot count but leaves the slot data untouched,
	// so a consumer (a DSP reading its ESAI RX) would otherwise pick up stale
	// memory. Feeding explicit zeroes keeps the "never read what was never
	// written" contract without value-initialising every Frame in the emulator.
	static dsp56k::Audio::RxFrame makeSilentRxFrame(const uint32_t _slots)
	{
		dsp56k::Audio::RxFrame frame;
		frame.resize(_slots);
		for (uint32_t s = 0; s < _slots; ++s)
			frame[s] = dsp56k::Audio::RxSlot{};
		return frame;
	}

	void Hardware::initVoiceExpansion()
	{
		{
			std::string msg = "initVoiceExpansion: dsps=" + std::to_string(m_dsps.size()) + " model=" + toString(m_model);
			LOG(msg);
		}
		if (m_dsps.size() < 3)
		{
			LOG("Single DSP mode, skipping VE init");
			setupEsaiListener();
			return;
		}

		LOG("Starting multi-DSP initialization (" << m_dsps.size() << " DSPs)");

		m_dsps[1]->getPeriph().getPortC().hostWrite(0x10);
		m_dsps[2]->getPeriph().getPortC().hostWrite(0x10);

		{
		auto& esaiA = m_dsps[0]->getPeriph().getEsai();
		auto& esaiB = m_dsps[1]->getPeriph().getEsai();
		auto& esaiC = m_dsps[2]->getPeriph().getEsai();

		// During boot, set empty callbacks on all ESAI interfaces to prevent DSP threads from blocking
		esaiA.setCallback([](dsp56k::Audio*) {});
		esaiB.setCallback([](dsp56k::Audio*) {});
		esaiC.setCallback([](dsp56k::Audio*) {});
		for (size_t i = 3; i < m_dsps.size(); ++i)
			m_dsps[i]->getPeriph().getEsai().setCallback([](dsp56k::Audio*) {});

		// Boot pump loop: route ESAI data in a ring between all 3 DSPs
		// Ring: A TX -> B RX -> B TX -> C RX -> C TX -> A RX
		uint32_t routedCA = 0;

		while (true)
		{
			auto& txOutA = esaiA.getAudioOutputs();
			auto& txOutB = esaiB.getAudioOutputs();
			auto& txOutC = esaiC.getAudioOutputs();
			auto& rxInA  = esaiA.getAudioInputs();
			auto& rxInB  = esaiB.getAudioInputs();
			auto& rxInC  = esaiC.getAudioInputs();

			// A TX -> B RX
			while (!txOutA.empty() && !rxInB.full())
			{
				dsp56k::Audio::RxFrame rx;
				txToRx(txOutA.pop_front(), rx);
				rxInB.push_back(std::move(rx));
			}

			// Route the FULL ring (A->B above, B->C and C->A below) and inject the
			// handshake for the WHOLE boot pump, until the ESAI is actually alive
			// (see exit check). The boot pump is the SOLE router here -- the
			// steady-state B->C/C->A callbacks are installed only AFTER this loop,
			// so nothing else touches these single-producer/single-consumer rings
			// concurrently (that race desynced their non-atomic counters before).

			// B TX -> C RX
			while (!txOutB.empty() && !rxInC.full())
			{
				dsp56k::Audio::RxFrame rx;
				txToRx(txOutB.pop_front(), rx);
				rxInC.push_back(std::move(rx));
			}

			// C TX -> A RX
			while (!txOutC.empty() && !rxInA.full())
			{
				dsp56k::Audio::RxFrame rx;
				txToRx(txOutC.pop_front(), rx);
				rxInA.push_back(std::move(rx));
				++routedCA;
			}

			// Keep ESAI inputs fed during init — if a DSP's input runs dry,
			// its thread blocks forever on the blocking ring buffer.
			//
			// Handshake injection (Q): DSP A (idx 0) and DSP C (idx 2) each
			// spin on their ESAI RX waiting to receive the $654300 "chain
			// alive / DSP present" word (A at P:$85F, C at P:$E57) before they
			// enable their DMA channels and run. On real hardware this word
			// flows B->C->A over the ESAI chain, but that depends on precise
			// inter-DSP frame timing that the emulator's threaded model can't
			// reproduce deterministically — so the handshake races and DSP A
			// (and sometimes C) hangs forever. Instead we inject $654300
			// DIRECTLY into A's and C's RX until each has completed its
			// handshake (DSP A writes $DACDAC to x:$0, DSP C writes $DACDAC to
			// y:$8). After completion we feed silence like the others.
			//
			// Every voice DSP but the head of the chain waits like C: with the voice expansion the OS makes D the
			// head, and B, C and E wait at P:$E57.
			bool allHandshakesDone = true;
			for (size_t di = 0; di < m_dsps.size(); ++di)
			{
				auto& dsp = *m_dsps[di];
				auto& in = dsp.getPeriph().getEsai().getAudioInputs();

				const bool waitsForHandshake = di != getChainHeadDsp();
				bool handshakeDone = true;
				if (waitsForHandshake)
				{
					auto& mem = dsp.memory();
					handshakeDone = (di == 0)
						? (mem.get(dsp56k::MemArea_X, 0x0) == 0xDACDAC)
						: (mem.get(dsp56k::MemArea_Y, 0x8) == 0xDACDAC);
				}
				allHandshakesDone &= handshakeDone;

				while (!in.full() && in.size() < 16)
				{
					auto frame = makeSilentRxFrame(32);
					if (waitsForHandshake && !handshakeDone)
					{
						// RX0 is word 0 of each slot; fill several slots so the
						// handshake matches regardless of the current RX slot.
						constexpr dsp56k::TWord g_magicEsaiPacket = 0x654300;
						for (uint32_t s = 0; s < frame.size(); ++s)
							frame[s][0] = g_magicEsaiPacket;
					}
					in.push_back(std::move(frame));
				}
			}
			// Drain excess output from all DSPs
			for (auto& dsp : m_dsps)
			{
				auto& out = dsp->getPeriph().getEsai().getAudioOutputs();
				while (out.size() > 64)
					out.pop_front();
			}

			// Q mode: DSPs are booted by the OS AFTER boot completes.
			// Don't wait for DSP ESAI activity — just exit when boot is done.
			// microQ/VE: DSPs are booted by the boot ROM, so we need ESAI routing.
			if (m_model == DeviceModel::Q)
			{
				// Check if all DSPs have received their bootstrap
				if (!m_allDspsBooted)
				{
					bool allBooted = true;
					for (auto& dsp : m_dsps)
					{
						if (!dsp->haveSentTXToDSP())
						{
							allBooted = false;
							break;
						}
					}
					if (allBooted)
					{
						m_allDspsBooted = true;
						// Set up ESAI routing callbacks NOW so DSPs can proceed
						// through ESAI init while the boot pump keeps running.
						setupEsaiListener();
					}
				}
				// Do NOT hand off to steady-state until the ESAI is actually alive.
				// m_allDspsBooted only means bootstrap TX was sent, m_bootCompleted only
				// that the UC OS started -- neither implies the FX program is loaded, the
				// $654300 handshakes are done, or A's ESAI master clock is running.
				// Exiting on those left A in its boot monitor with esaiFrameIndex==0, so
				// the chain never frame-locked and the output was silent. esaiFrameIndex
				// is bumped by A's onEsaiCallback (set via setupEsaiListener above) only
				// once A is loaded, handshaked and producing frames. Requiring a margin
				// of frames (not just >0) guarantees the B->C->A chain has frame-locked
				// before the routing handoff below; otherwise the handoff can catch the
				// chain mid-establishment and the output is intermittently silent. This
				// is a frame count, not wall-clock, so it is identical chain progress on
				// any machine -- deterministic and timing-independent (Debug/Release/Pi).
				// A member that waits for the handshake does not run its main loop, the OS would wait for it forever
				static constexpr uint32_t framesUntilChainLocked = 2048;
				if (m_allDspsBooted && m_bootCompleted && m_esaiFrameIndex > framesUntilChainLocked && allHandshakesDone)
					break;
			}
			else
			{
				if (m_bootCompleted && routedCA > 0)
					break;
			}


			std::this_thread::yield();
		}

		LOG("Voice Expansion / Q DSP initialization completed");


		setupEsaiListener();

		// Steady-state ESAI ring routing (microQ voice expansion only): drain each
		// voice DSP's TX into the next DSP's RX (B->C, C->A). A->B is handled in
		// processAudio alongside host audio extraction. The Q does not use these -
		// its voice DSPs run in parallel, see the Q branch below and processAudio.
		auto makeRingRouter = [this](const size_t _dstDsp)
		{
			return [this, _dstDsp](dsp56k::Audio* _audio)
			{
				auto& txOut = _audio->getAudioOutputs();
				auto& rxIn  = m_dsps[_dstDsp]->getPeriph().getEsai().getAudioInputs();
				while (!txOut.empty())
				{
					dsp56k::Audio::RxFrame rx;
					txToRx(txOut.front(), rx);
					txOut.pop_front();
					rxIn.push_back(std::move(rx));
				}
			};
		};

		if (m_model == DeviceModel::Q)
		{
			// how the programs configured their ports, one line per DSP
			for (auto& dsp : m_dsps)
			{
				const auto& esai = dsp->getPeriph().getEsai();
				LOG("Q: DSP " << static_cast<char>('A' + dsp->getIndex()) << " TCR " << HEX(esai.readTransmitControlRegister())
					<< " TCCR " << HEX(esai.readTransmitClockControlRegister()) << " RCR " << HEX(esai.readReceiveControlRegister())
					<< " RCCR " << HEX(esai.readReceiveClockControlRegister()) << std::dec << " TX words " << esai.getTxWordCount()
					<< " RX words " << esai.getRxWordCount());
			}

			// Deterministic hand-off from boot to steady state.
			//
			// The boot pump above leaves the chain frame-locked, but the DSP threads keep
			// running and would consume any primed RX (and DSP A would drain its own TX)
			// before createInitState's first read - leaving A's TX empty and the steady-
			// state reader (processAudio) blocked forever on pop_front. The old code primed
			// RX while the threads ran, so the prime raced them and the hand-off was non-
			// deterministic.
			//
			// Instead, quiesce every DSP first. dsp56k::HaltDSP injects a registered
			// interrupt whose handler runs ON the DSP thread and parks it there, so a
			// halted DSP cannot touch its own ESAI rings. A DSP only services the interrupt
			// while executing, so we keep feeding silent RX until each has parked (a DSP
			// blocked on an empty RX would never run its handler). This window is safe:
			// syncUcToDSP is gated off until m_voiceExpansionReady (set after this returns),
			// so nothing halts DSP A in onEsaiCallback meanwhile, and no steady-state
			// producer or consumer touches the ESAI rings yet - during this window each
			// ring has a single producer (us).
			LOG("Q: halting DSPs for deterministic steady-state hand-off");
			for (auto& dsp : m_dsps)
				dsp->getHaltDSP().haltDSP(false);

			for (uint32_t guard = 0; guard < 1000000; ++guard)
			{
				bool allHalting = true;
				for (auto& dsp : m_dsps)
				{
					if (dsp->getHaltDSP().isHalting())
						continue;
					allHalting = false;
					auto& in = dsp->getPeriph().getEsai().getAudioInputs();
					if (!in.full())
						in.push_back(makeSilentRxFrame(32));
				}
				if (allHalting)
					break;
				std::this_thread::yield();
			}

			// All DSPs parked in their halt handlers -> we own the ESAI rings. Drain RX+TX
			// completely and prime the voice DSPs with exactly 8 silent RX frames, DSP A gets
			// its 8 in initQBus. Priming A makes it produce 8 TX frames independently of B/C,
			// so the steady-state read of A's TX can never deadlock on a cold chain.
			for (auto& dsp : m_dsps)
			{
				if (!dsp->getHaltDSP().isHalting())
				{
					LOG("Q: WARNING DSP " << dsp->getIndex() << " did not halt; skipping ESAI prep");
					continue;
				}
				auto& esai = dsp->getPeriph().getEsai();
				auto& in  = esai.getAudioInputs();
				auto& out = esai.getAudioOutputs();
				while (!in.empty())
					in.pop_front();
				while (!out.empty())
					out.pop_front();
				if (dsp == m_dsps.front())
					continue;
				for (int j = 0; j < 8; ++j)
					in.push_back(makeSilentRxFrame(32));
			}

			// The callbacks of the bus are swapped in while every DSP is parked, a DSP thread calls them unlocked
			initQBus();

			LOG("Q: resuming DSPs into steady state");
			for (auto& dsp : m_dsps)
				dsp->getHaltDSP().resumeDSP();
		}
		else
		{
			// microQ voice expansion: original (racy but working) hand-off. Drain stale
			// boot-time TX so the chain starts from a known-empty producer side (drain TX
			// only, never RX - the DSP threads are the sole consumers of their own RX; a
			// second consumer here desyncs the SPSC counters and deadlocks).
			for (auto& dsp : m_dsps)
			{
				auto& tx = dsp->getPeriph().getEsai().getAudioOutputs();
				while (!tx.empty())
					tx.pop_front();
			}
			// Prime EVERY DSP's ESAI RX with 8 frames as cold-start safety.
			for (auto& dsp : m_dsps)
			{
				auto& in = dsp->getPeriph().getEsai().getAudioInputs();
				for (int j = 0; j < 8; ++j)
					in.push_back(makeSilentRxFrame(32));
			}
			m_dsps[1]->getPeriph().getEsai().setCallback(makeRingRouter(2));	// B -> C
			m_dsps[2]->getPeriph().getEsai().setCallback(makeRingRouter(0));	// C -> A
		}
		}
	}

	Hardware::QBusFrame Hardware::toQBusFrame(const dsp56k::Audio::TxFrame& _tx, QBusCarry& _carry, const uint32_t _delay, const uint32_t _mutedSlots)
	{
		// the words of a muted slot do not reach A
		auto rxSlot = [&](const uint32_t _slot)
		{
			dsp56k::Audio::RxSlot slot{};
			if (_slot >= _mutedSlots)
				std::copy_n(_tx[_slot].begin(), slot.size(), slot.begin());
			return slot;
		};

		// delays the active slots by _delay, the words of the inactive slots never reach the next DSP
		QBusFrame out{};
		out.slotCount = std::min(_tx.size(), g_qActiveSlots);
		for (uint32_t s = 0; s < out.slotCount; ++s)
			out.slots[s] = s < _delay ? _carry[s] : rxSlot(s - _delay);

		const auto keep = std::min(_delay, out.slotCount);
		for (uint32_t s = 0; s < keep; ++s)
			_carry[_delay - keep + s] = rxSlot(out.slotCount - keep + s);

		return out;
	}

	void Hardware::initQBus()
	{
		// Steady state runs the voice DSPs side by side instead of the hardware's linear B -> C -> A chain. On the
		// hardware C receives B's TDM stream and adds its own voices to it, which serializes B and C per frame. The
		// voice program is purely additive, so both get the ADC frame directly (C gets silence where B's audio would
		// have been, see processAudio) and their frames are added up instead: the signal arriving at A is the same,
		// but B and C render their halves of the voices concurrently. Each one hands its frames to the bus on its own
		// thread and the one that completes a frame passes the sum on to A, so the three DSPs render ahead of the host
		// as far as the input that processAudio gives B and C allows.
		//
		// On hardware B's TDM stream passes THROUGH C, which repeats it with a one-slot delay - the firmware
		// pre-compensates by writing each DSP's voices one slot later than the previous chain member (slot trace: B's
		// voices sit in slots 2/3, C's in 3/4). The parallel topology skips the pass-through, so B must stay one slot
		// behind C. On top of that both streams share a common phase relative to A's slot counter: the firmware's slot
		// 0 leaves the voice DSPs two slot-times before A's frame expects it, so both streams are advanced by two slots
		// via a one-frame carry. With the wrong phase the dry slots stay audible (the mix sums all of them) but the FX
		// send slots land in the wrong FX unit input buffer on A - FX knob edits appeared completely dead and only a
		// mode toggle's ESAI re-latch lottery could revive them. Only the 18 active slots are on the bus, so the words
		// wrap around after slot 17: A's last slot gets the input from C's slot 1, and C's last voice word from its
		// slot 0. Calibrated empirically (qPerformanceTest --pan-test: FX unit input probes + chorus L/R
		// decorrelation, --input-test); QESAI_SHIFT_B/_C override for recalibration.
		auto shift = [](const char* _env, const uint32_t _default)
		{
			const auto* v = std::getenv(_env);
			return v && *v ? static_cast<uint32_t>(strtoul(v, nullptr, 10) % g_qActiveSlots) : _default;
		};
		//
		// With the voice expansion D is the head of the chain and B, C, E are members (see getChainHeadDsp). The same
		// rule holds: the head one slot behind the members (pan test: every voice DSP on its side, FX sends in unit 0)
		auto defaultShift = [this](const uint32_t _dsp)
		{
			return _dsp == getChainHeadDsp() ? g_qActiveSlots - 1 : g_qActiveSlots - 2;
		};
		const std::array<uint32_t, QMaxVoiceDsps> shifts
		{
			shift("QESAI_SHIFT_B", defaultShift(1)),
			shift("QESAI_SHIFT_C", defaultShift(2)),
			shift("QESAI_SHIFT_D", defaultShift(3)),
			shift("QESAI_SHIFT_E", defaultShift(4))
		};

		const auto voiceDspCount = static_cast<uint32_t>(m_dsps.size()) - 1;

		// every lane before the first frame, see SharedAudioReducer::addProducer
		for (uint32_t v = 0; v < voiceDspCount; ++v)
			m_qBusLanes[v] = m_qBus.addProducer();
		m_qFxInputConsumer = m_qFxInput.addConsumer();

		// TDM slot words are 24-bit two's complement: adding the raw words and masking to 24 bits wraps exactly like
		// the accumulate on the hardware bus. Waits while A has QBusCapacity frames to read, which holds B and C back
		m_qBus.setCompletionCallback([this](uint64_t, const QBusFrame& _sum)
		{
			dsp56k::Audio::RxFrame rx;
			rx.resize(_sum.slotCount);
			for (uint32_t s = 0; s < _sum.slotCount; ++s)
			{
				for (size_t w = 0; w < rx[s].size(); ++w)
					rx[s][w] = _sum.slots[s][w] & 0x00ffffff;
			}
			m_qFxInput.push(rx);
		});

		for (uint32_t i = 0; i < QBusCapacity; ++i)
			m_qFxInput.push(makeSilentRxFrame(32));

		m_dsps[0]->getPeriph().getEsai().setReadRxCallback([this](uint64_t& _frameIndex, dsp56k::Audio::RxFrame& _frame)
		{
			_frame = m_qFxInput.pop(m_qFxInputConsumer);
			++_frameIndex;
		});

		// The head of the chain passes the external input on in its first two slots, A gets it from the members only, as
		// on hardware, where the head's copy reaches A through them
		for (uint32_t v = 0; v < voiceDspCount; ++v)
		{
			const auto mutedSlots = v + 1 == getChainHeadDsp() ? 2u : 0u;
			m_dsps[v + 1]->getPeriph().getEsai().setWriteTxCallback([this, v, shift = shifts[v], mutedSlots](uint64_t& _frameIndex, const dsp56k::Audio::TxFrame& _frame)
			{
				++_frameIndex;
				m_qBus.addFrame(m_qBusLanes[v], toQBusFrame(_frame, m_qTxCarry[v], shift, mutedSlots));
			});
		}
	}

	void Hardware::startDspThreads()
	{
		for (size_t i = 0; i < m_dsps.size(); ++i)
		{
			auto& dsp = m_dsps[i];
			if (!dsp->haveSentTXToDSP())
				dsp->onDspBootFinished();
		}
	}

	void Hardware::setupEsaiListener()
	{
		auto& esaiA = m_dsps.front()->getPeriph().getEsai();

		esaiA.setCallback([&](dsp56k::Audio*)
		{
			onEsaiCallback(esaiA);
		});
	}

	void Hardware::processUcCycle()
	{
		// Q mode: skip UC-ESAI sync DURING BOOT — the UC must run freely to load
		// the OS's DSP code (the FX program can be >128KB streamed via HDI08).
		// Once initVoiceExpansion has handed the ESAI chain to steady state
		// (m_voiceExpansionReady), enable it like the microQ: the UC is clocked to
		// the ESAI frame rate and any DSP running more than g_syncHaltDspEsaiThreshold
		// (16) ESAI frames ahead is halted. Without this the DSPs ran free against
		// the large ESAI rings, so DSP B and C drifted apart and per-voice note
		// timing diverged (some notes early, some late).
		const bool syncDsps = (m_model != DeviceModel::Q) || m_voiceExpansionReady;
		if (syncDsps)
			syncUcToDSP();

		const auto deltaCycles = m_uc.exec();
		if(m_esaiFrameIndex > 0 && syncDsps)
			m_remainingUcCycles -= static_cast<int64_t>(deltaCycles);

		// Q mode: the ESAI chain (ADC→B,C→bus→A→DAC) is driven entirely by
		// processAudio (it feeds B's and C's RX and drains A's TX) plus the bus on
		// the DSP threads (initQBus). The UC thread must NOT touch the chain rings
		// here. Previously this primed B's/A's RX and drained B's/C's TX, which
		// made the UC thread a SECOND producer of those RX rings (racing
		// processAudio and the C→A callback) and a second consumer of the TX
		// rings (racing the routers). Those SPSC ring buffers have non-atomic
		// counters, so the concurrent push lost an m_writeCount increment and
		// desynced the counters: size() underflowed to a huge value, full()
		// stuck true, processAudio stopped feeding, and DSP B starved on an
		// empty RX — wedging the whole chain at note-on (the intermittent
		// render deadlock). With this gone each chain ring has exactly one
		// producer and one consumer. Boot-time chain pumping is handled by
		// initVoiceExpansion; processAudio takes over before the primed frames
		// drain.

		// Transfer DSP TX data to UC. On real hardware, the HDI08 RX is
		// always ready — the DSP writes and the UC polls. In the emulator,
		// we must explicitly transfer. This is needed for the DSP init
		// response (SysEx-like data) that advances $3BAA8 to 5, enabling
		// multi-DSP voice detection.
		if (m_model == DeviceModel::Q)
		{
			for (auto& dsp : m_dsps)
				dsp->hdiTransferDSPtoUC();
		}

		for (auto& dsp : m_dsps)
			dsp->transferHostFlagsUc2Dsdp();

		hdiProcessUCtoDSPNMIIrq();

		for (auto& dsp : m_dsps)
			dsp->hdiTransferDSPtoUC();

		if(m_uc.requestStartDspThreads())
		{
			LOG("UC requested DSP thread start — starting DSP threads");
			startDspThreads();
			m_uc.notifyDSPBooted();
		}

		if(m_uc.requestDSPReset())
		{
			static uint32_t resetCount = 0;
			++resetCount;
			if (resetCount <= 5)
				LOG("DSP reset requested (count=" << resetCount << "), haveSentTX=" << m_dsps.front()->haveSentTXToDSP());

			bool anyHasTx = false;
			for (auto& dsp : m_dsps)
			{
				if(dsp->haveSentTXToDSP())
				{
					anyHasTx = true;
					break;
				}
			}

			if (anyHasTx)
			{
				// Q mode: DSP threads may already be running when the UC port
				// toggles trigger another reset cycle. Ignore stale reset requests.
				if (m_model != DeviceModel::Q)
				{
					LOG("DSP already has TX data, cannot reset (not implemented)");
					m_uc.dumpMemory("DSPreset");
					assert(false && "DSP needs reset even though it got data already. Needs impl");
				}
			}
			m_uc.notifyDSPBooted();
		}
	}

	void Hardware::setGlobalDefaultParameters()
	{
		// microQ only: set "Controller Send = SysEx" and "Controller Receive = on" so the
		// device round-trips SysEx parameter edits. This is NOT what unblocks
		// State::createInitState - a dump *request* (GLBR) is always answered regardless of
		// Controller Send (MIDI spec §1.3.4); the Q just boots too slowly for the first
		// request and createInitState re-issues it. These indices (GlobalParameterChange
		// 0x24, PAL 0x07/0x08) and device ID 0x10 are microQ-specific: the Q's Global data
		// layout is entirely different (spec §2.4.5 - no version byte at idx 0, Controller
		// Send is at PAL 0x0E, etc.), so a correct Q equivalent needs a dedicated Q GDAT
		// parameter map. Left out for the Q until that map exists.
		if (m_model != DeviceModel::Q)
		{
			const uint8_t devId = 0x10;
			m_midi.write({0xf0,0x3e,devId,0x7f,0x24,0x00,0x07,0x02,0xf7});	// Control Send = SysEx
			m_midi.write({0xf0,0x3e,devId,0x7f,0x24,0x00,0x08,0x01,0xf7});	// Control Receive = on
		}

		LOG("Boot completed signal: Port F direction change");
		m_bootCompleted = true;
	}

	void Hardware::processAudio(uint32_t _frames, uint32_t _latency)
	{
		ensureBufferSize(_frames);

		// Q mode: skip esaiFrame check. The Q's DSPs boot late and the
		// main thread may not see the ESAI frame index update due to threading.
		// The non-blocking processAudioOutput check handles the case where
		// DSP A hasn't produced output yet.
		if (m_model != DeviceModel::Q)
		{
			if(m_esaiFrameIndex == 0)
				return;
		}
		else if (!m_bootCompleted)
		{
			return;
		}

		m_midi.process(_frames);

		beginProcessAudio();

		auto& esai = m_dsps.front()->getPeriph().getEsai();

		const dsp56k::TWord* inputs[16]{nullptr};
		dsp56k::TWord* outputs[16]{nullptr};

		// TODO: Right audio input channel needs to be delayed by one frame

		inputs[0] = &m_audioInputs[0].front();
		inputs[1] = &m_audioInputs[1].front();
		inputs[2] = m_dummyInput.data();
		inputs[3] = m_dummyInput.data();
		inputs[4] = m_dummyInput.data();
		inputs[5] = m_dummyInput.data();
		inputs[6] = m_dummyInput.data();
		inputs[7] = m_dummyInput.data();

		outputs[1] = &m_audioOutputs[0].front();
		outputs[0] = &m_audioOutputs[1].front();
		outputs[3] = &m_audioOutputs[2].front();
		outputs[2] = &m_audioOutputs[3].front();
		outputs[5] = &m_audioOutputs[4].front();
		outputs[4] = &m_audioOutputs[5].front();
		outputs[6] = m_dummyOutput.data();
		outputs[7] = m_dummyOutput.data();
		outputs[8] = m_dummyOutput.data();
		outputs[9] = m_dummyOutput.data();
		outputs[10] = m_dummyOutput.data();
		outputs[11] = m_dummyOutput.data();

		// DSP A's ESAI TX frame -> the 12 host output channels (two stereo-pair
		// groups of 6). Shared by the Q linear-chain and microQ-VE ring output
		// paths, which previously each inlined this identical mapping.
		auto writeTxFrameToOutputs = [&outputs](const size_t _frame, const dsp56k::Audio::TxFrame& _tx)
		{
			if (_tx.empty())
				return;
			outputs[0 ][_frame] = _tx[0][0];
			outputs[2 ][_frame] = _tx[0][1];
			outputs[4 ][_frame] = _tx[0][2];
			outputs[6 ][_frame] = _tx[0][3];
			outputs[8 ][_frame] = _tx[0][4];
			outputs[10][_frame] = _tx[0][5];
			if (_tx.size() < 2)
				return;
			outputs[1 ][_frame] = _tx[1][0];
			outputs[3 ][_frame] = _tx[1][1];
			outputs[5 ][_frame] = _tx[1][2];
			outputs[7 ][_frame] = _tx[1][3];
			outputs[9 ][_frame] = _tx[1][4];
			outputs[11][_frame] = _tx[1][5];
		};

		// One wait until DSP A has written all but 8 frames of the block, the pop of the frames waits for the rest
		auto waitForOutput = [&](const uint32_t _processCount)
		{
			const auto requiredSize = _processCount > 8 ? _processCount - 8 : 0;

			if(esai.getAudioOutputs().size() >= requiredSize)
				return;

			std::unique_lock uLock(m_requestedFramesAvailableMutex);
			m_requestedFrames = requiredSize;
			m_requestedFramesAvailableCv.wait(uLock, [&]()
			{
				if(esai.getAudioOutputs().size() < requiredSize)
					return false;
				m_requestedFrames = 0;
				return true;
			});
		};

		while (_frames)
		{
			const auto processCount = std::min(_frames, static_cast<uint32_t>(1024));
			_frames -= processCount;

			if (m_useMultipleDsps)
			{
				auto& rxInB = m_dsps[1]->getPeriph().getEsai().getAudioInputs();

				if (m_model == DeviceModel::Q)
				{
					// Q: ADC -> (B, C) -> bus -> A (FX) -> DAC. This thread only feeds B and C and collects what A sent, the
					// bus between them runs on the DSP threads, see initQBus.
					//
					// The ADC sends the external input to B in the two slots of B's receive frame. B passes it on in the
					// first two of its 18 active transmit slots and writes its voices to the other 16. Because every DSP of
					// the chain passes the words on later than it receives them (see initQBus), the DSPs after B find the
					// input in the last active slot of the previous frame (left) and in the first slot (right): C's voices
					// read it there and C passes it on to A the same way. C gets silence where B's audio would have been,
					// the bus adds it instead.
					//
					// Both get the same latency: B and C must receive the same number of frames, the bus pairs them up
					// With the voice expansion D is the head of the chain and B a member like C, see getChainHeadDsp
					m_dsps[getChainHeadDsp()]->getPeriph().getEsai().processAudioInput<dsp56k::TWord>(processCount, _latency, [&](const size_t _s, dsp56k::Audio::RxFrame& _rx)
					{
						_rx = makeSilentRxFrame(32);
						_rx[0][0] = inputs[0][_s];
						_rx[1][0] = inputs[1][_s];
					});
					// the members of the chain read the input where C does
					for (size_t v = 1; v < m_dsps.size(); ++v)
					{
						if (v == getChainHeadDsp())
							continue;
						auto prevR = m_qInputPrevR;
						m_dsps[v]->getPeriph().getEsai().processAudioInput<dsp56k::TWord>(processCount, _latency, [&](const size_t _s, dsp56k::Audio::RxFrame& _rx)
						{
							_rx = makeSilentRxFrame(32);
							_rx[g_qActiveSlots - 1][0] = inputs[0][_s];
							_rx[0][0] = prevR;	// the right side that belongs to the left side of the previous frame
							prevR = inputs[1][_s];
						});
						if (v + 1 == m_dsps.size())
							m_qInputPrevR = prevR;
					}

					waitForOutput(processCount);

					esai.processAudioOutput<dsp56k::TWord>(processCount, [&](const size_t _frame, const dsp56k::Audio::TxFrame& _tx)
					{
						writeTxFrameToOutputs(_frame, _tx);
					});
				}
				else
				esai.processAudioOutput<dsp56k::TWord>(processCount, [&](size_t _frame, dsp56k::Audio::TxFrame& _tx)
				{
					writeTxFrameToOutputs(_frame, _tx);

					// Route A->B to complete the ring
					dsp56k::Audio::RxFrame rx;
					txToRx(_tx, rx);
					rxInB.push_back(std::move(rx));
				});
			}
			else
			{
				esai.processAudioInputInterleaved(inputs, processCount, _latency);
				waitForOutput(processCount);
				esai.processAudioOutputInterleaved(outputs, processCount);
			}

			inputs[0] += processCount;
			inputs[1] += processCount;

			for (auto& output : outputs)
			{
				if (output)
					output += processCount;
			}
		}

		endProcessAudio();
	}

	void Hardware::ensureBufferSize(uint32_t _frames)
	{
		if(m_audioInputs.front().size() < _frames)
		{
			for (auto& input : m_audioInputs)
				input.resize(_frames);
		}

		if(m_audioOutputs.front().size() < _frames)
		{
			for (auto& output : m_audioOutputs)
				output.resize(_frames);
		}

		if(m_dummyInput.size() < _frames)
			m_dummyInput.resize(_frames);
		if(m_dummyOutput.size() < _frames)
			m_dummyOutput.resize(_frames);
	}
}
