#include "mqdsp.h"

#include <cstdio>
#include <string>

#include "mqhardware.h"

#if DSP56300_DEBUGGER
#include "dsp56kDebugger/debugger.h"
#endif

#include "mc68k/hdi08.h"

#include "dsp56kEmu/aar.h"

namespace mqLib
{
	static dsp56k::DefaultMemoryValidator g_memoryValidator;
	static constexpr dsp56k::TWord g_magicEsaiPacket = 0x654300;

	MqDsp::MqDsp(Hardware& _hardware, mc68k::Hdi08& _hdiUC, const uint32_t _index, const MemoryMap& _memoryMap)
	: m_hardware(_hardware), m_hdiUC(_hdiUC)
	, m_index(_index)
	, m_name({static_cast<char>('A' + _index)})
	, m_periphX(nullptr)
	, m_memory(g_memoryValidator, _memoryMap.pMemSize, _memoryMap.xyMemSize, _memoryMap.bridgedAddr)
	, m_dsp(m_memory, &m_periphX, &m_periphNop)
	, m_haltDSP(m_dsp)
	, m_boot(m_dsp)
	{
		if(!_hardware.isValid())
			return;

		m_periphX.getEsaiClock().setExternalClockFrequency(44100 * 768); // measured as being roughly 33,9MHz, this should be exact
		// Multi-DSP mode (Q or VE) uses higher ESAI rate for inter-DSP communication
		const bool multiDsp = _hardware.useMultipleDsps();
		m_periphX.getEsaiClock().setSamplerate(multiDsp ? 16 * 44100 : 44100);
		m_periphX.getEsaiClock().setClockSource(dsp56k::EsaiClock::ClockSource::Cycles);

		auto config = m_dsp.getJit().getConfig();

		config.aguSupportBitreverse = true;
		config.linkJitBlocks = true;
		config.dynamicPeripheralAddressing = false;
#ifdef _DEBUG
		config.debugDynamicPeripheralAddressing = true;
#endif
		config.maxInstructionsPerBlock = 0;

		// allow dynamic peripheral addressing for code following clr b M_AAR3,r2
		enableDynamicPeripheralAddressing(config, m_dsp, 0x62f41b, dsp56k::M_AAR3, 16);

		m_dsp.getJit().setConfig(config);

		// fill internal P memory with debug instruction to detect bad jumps
		// Only fill the internal range ($2000), not the full P-memory which
		// includes external SRAM space and would take too long to initialize.
		constexpr dsp56k::TWord internalPSize = 0x2000;
		for(dsp56k::TWord i=0; i < std::min(internalPSize, static_cast<dsp56k::TWord>(m_memory.sizeP())); ++i)
		{
			m_memory.set(dsp56k::MemArea_P, i, 0x000200);	// debug instruction
			m_dsp.getJit().notifyProgramMemWrite(i);
		}

		// Timers are only used to measure DSP load (the Q FX DSP brackets its
		// delay/reverb unit with TCR0 reads to budget external memory bandwidth).
		// We do not emulate cycle timing, so an enabled timer yields nonsense
		// budgets - keep them disabled, the reads then return a constant.
		getPeriph().disableTimers(true);

		m_periphX.getEsai().writeEmptyAudioIn(8);

		hdi08().setRXRateLimit(0);
		hdi08().setTransmitDataAlwaysEmpty(false);

		m_hdiUC.setRxEmptyCallback([&](const bool needMoreData)
		{
			onUCRxEmpty(needMoreData);
		});
		m_hdiUC.setWriteTxCallback([this](const uint32_t _word)
		{
			if(m_boot.hdiWriteTX(_word))
				onDspBootFinished();
		});
		m_hdiUC.setWriteIrqCallback([&](const uint8_t _irq)
		{
			hdiSendIrqToDSP(_irq);
		});
		m_hdiUC.setReadIsrCallback([&](const uint8_t _isr)
		{
			return hdiUcReadIsr(_isr);
		});
	}

	void MqDsp::exec()
	{
		m_thread->join();
		m_thread.reset();

		m_hdiUC.setRxEmptyCallback({});
		m_dsp.exec();
	}

	void MqDsp::dumpPMem(const std::string& _filename)
	{
		// Dump internal P-memory ($0-$1FFF)
		m_memory.saveAssembly((_filename + "_int.asm").c_str(), 0, 0x2000, true, false, &m_periphX);

		// Scan ALL of external P-memory in 64K chunks to find non-zero code
		const dsp56k::TWord pSize = static_cast<dsp56k::TWord>(m_memory.sizeP());
		for (dsp56k::TWord base = 0x2000; base < pSize; base += 0x10000)
		{
			const dsp56k::TWord end = std::min(base + 0x10000, pSize);
			bool hasCode = false;
			dsp56k::TWord firstNonZero = end;
			dsp56k::TWord lastNonZero = base;
			for (dsp56k::TWord i = base; i < end; ++i)
			{
				if (m_memory.get(dsp56k::MemArea_P, i) != 0)
				{
					if (!hasCode) firstNonZero = i;
					lastNonZero = i;
					hasCode = true;
				}
			}
			if (hasCode)
			{
				// Dump the region containing code
				const dsp56k::TWord dumpStart = firstNonZero & ~0xFFu;
				const dsp56k::TWord dumpLen = (lastNonZero - dumpStart + 0x100) & ~0xFFu;
				char suffix[32];
				snprintf(suffix, sizeof(suffix), "_ext_%06X.asm", dumpStart);
				m_memory.saveAssembly((_filename + suffix).c_str(), dumpStart, dumpLen, true, false, &m_periphX);
			}
		}
	}

	void MqDsp::dumpXYMem(const std::string& _filename) const
	{
		m_memory.save((_filename + "_X.txt").c_str(), dsp56k::MemArea_X);
		m_memory.save((_filename + "_Y.txt").c_str(), dsp56k::MemArea_Y);
	}

	void MqDsp::transferHostFlagsUc2Dsdp()
	{
		const uint32_t hf01 = m_hdiUC.icr() & 0x18;

		if (hf01 != m_hdiHF01)
		{
//			LOG('[' << m_name << "] HDI HF01=" << HEXN((hf01>>3),1));
			waitDspRxEmpty();

			// The DSP sees the host flags when it reads HSR, and only the last value written before that read. The Q
			// voice DSPs count tempo ticks by the toggles of HF0, and while the MC catches up with MIDI clock it
			// toggles twice in a row: replaced before the DSP has read it, the value would come back unchanged and
			// both ticks would be lost. Let the DSP read the previous value first.
			if (m_thread && hdi08().hasPendingHostFlags01())
			{
				m_hardware.ucYieldLoop([&]()
				{
					return hdi08().hasPendingHostFlags01();
				});
			}

			// see hdiSendIrqToDSP, nothing reaches a DSP once the device is torn down
			if (m_hardware.isUcTerminationRequested())
				return;

			m_hdiHF01 = hf01;
			hdi08().setPendingHostFlags01(hf01);
			wakeUp();
		}
	}

	void MqDsp::onDspBootFinished()
	{
		m_haveSentTXtoDSP = true;

		m_hdiUC.setWriteTxCallback([&](const uint32_t _word)
		{
			hdiTransferUCtoDSP(_word);
		});

#if DSP56300_DEBUGGER
		m_thread.reset(new dsp56k::DSPThread(dsp(), m_name.c_str(), std::make_shared<dsp56kDebugger::Debugger>(m_dsp)));
#else
		m_thread.reset(new dsp56k::DSPThread(dsp(), m_name.c_str()));
#endif

		m_thread->setLogToStdout(false);

		// runs on the DSP thread after every batch of instructions
		m_thread->setCallback([this](uint32_t)
		{
			waitForHostData();
		});
	}

	bool MqDsp::isWaitingForHostData()
	{
		// The boot loaders wait for every word with a branch to itself, brclr #HSR_HRDF,x:M_HSR,* (0CC300 000000).
		// Pending host flags are applied when the DSP reads HSR, so the loop has to run once more for them.
		const auto pc = m_dsp.getPC().toWord();

		return m_memory.get(dsp56k::MemArea_P, pc) == 0x0cc300 && m_memory.get(dsp56k::MemArea_P, pc + 1) == 0
			&& !hdi08().hasRXData() && !hdi08().hasPendingHostFlags01() && !m_dsp.hasPendingInterrupts();
	}

	void MqDsp::waitForHostData()
	{
		// A loader that waits for a word does nothing else until the word arrives, so it sleeps instead of spinning.
		// The Q uploads about 24000 words to its three DSPs, and each one needs both the UC thread and the DSP
		// thread. Spinning loaders kept the host cores busy: with fewer free cores than busy threads, every word
		// waited for the scheduler to hand over a core, about 20 ms, and the boot took minutes (BUG-10362).
		// The loaders are done before the audio runs.
		if (m_hardware.getEsaiFrameIndex() != 0 || !isWaitingForHostData())
			return;

		std::unique_lock lock(m_waitMutex);
		m_waitCv.wait(lock, [this]
		{
			return m_terminate || !isWaitingForHostData();
		});
	}

	void MqDsp::wakeUp()
	{
		// lock once so that a DSP that has just found nothing to do is either not yet waiting or already waiting
		{
			std::lock_guard lock(m_waitMutex);
		}
		m_waitCv.notify_one();
	}

	void MqDsp::terminateThread()
	{
		{
			std::lock_guard lock(m_waitMutex);
			m_terminate = true;
		}
		m_waitCv.notify_one();

		if (m_thread)
			m_thread->terminate();
	}

	void MqDsp::onUCRxEmpty(bool _needMoreData)
	{
		// Kick the DSP to produce more data - but only when HOTX is actually empty.
		// HOTX is a single register: if it still holds an undelivered word, forcing
		// the HTDE ISR makes it overwrite that word (writeTX discard-replace) AND
		// advance the firmware's stream pointer, silently dropping a word. The Q's
		// per-voice status poll ($C0/$F0, 9-word reply streamed by the one-word HTDE
		// ISR at P:$0062) corrupted exactly this way: shifted/duplicated envelope
		// words made the UC read a spurious zero amp level and kill voices whose
		// release was still audible. On real hardware HTDE cannot fire while HOTX
		// is full, so the ISR never overwrites.
		if (!hdi08().hasTX())
			hdi08().injectTXInterrupt();

		if (_needMoreData)
		{
			m_hardware.ucYieldLoop([&]()
			{
				return dsp().hasPendingInterrupts() || (hdi08().txInterruptEnabled() && !hdi08().hasTX());
			});
		}

		hdiTransferDSPtoUC(true);
	}

	bool MqDsp::hdiTransferDSPtoUC(const bool _ucReadRefill)
	{
		// While the DSP is streaming via its HTDE ISR (Q voice status poll: one-word
		// handler `movep y:(r6)+,HOTX`, paced purely by hardware flow control), each
		// transfer frees HOTX and thereby advances the stream. Real hardware advances
		// it only when the UC actually reads HRX - in-flight data is bounded to
		// HOTX + HRX (2 words), which the firmware's two flush reads per poll rely
		// on. The emulator has more eager transfer sites (ISR reads, per-cycle
		// pumping, the writeRx->isr() reentrancy), which let the stream gallop ahead
		// of the UC's reads and turned the 7-word envelope reply into arbitrary
		// garbage (voices were killed mid-release off a foreign zero amp level).
		// So during an active HTDE stream, only UC-read refills may transfer.
		if (!_ucReadRefill && m_index > 0 && hdi08().txInterruptEnabled()
			&& m_hardware.getModel() == DeviceModel::Q)
			return false;

		if (m_hdiUC.canReceiveData() && hdi08().hasTX())
		{
			const auto v = hdi08().readTX();
			if (v == g_magicEsaiPacket)
				m_receivedMagicEsaiPacket = true;
			m_hdiUC.writeRx(v);
			return true;
		}
		return false;
	}

	void MqDsp::hdiTransferUCtoDSP(dsp56k::TWord _word)
	{
		// see hdiSendIrqToDSP, nothing reaches a DSP once the device is torn down
		if(m_hardware.isUcTerminationRequested())
			return;

		waitBatchProcessed();

		m_haveSentTXtoDSP = true;
		hdi08().writeRX(&_word, 1);
		wakeUp();

		// TODO: back-pressure needed but current approach too slow.
		// On real hardware, TXDE enforces natural UC-DSP synchronization.
		// In the emulator, the DSP RX ring buffer absorbs everything.
		// Need a lightweight mechanism that doesn't kill throughput.
	}

	void MqDsp::hdiSendIrqToDSP(uint8_t _irq)
	{
		if (!m_thread)
			return;

		const auto cmd = static_cast<HostCommand>(_irq);

		// the batch that BatchComplete handed over must be processed before anything else arrives, see there
		waitBatchProcessed();

		// $92 (SetHF2) on the Q voice DSPs is NOT a timeout/abort path
		// like it is on the microQ — it fires every batch as part of the
		// normal protocol (~317/sec in our test). Its IRQ vector at $0092
		// does `move n6,r6` (reset HDI buffer pointer) THEN `bset HCR_HF2`.
		// Both actions are needed every batch.  Earlier code waited for
		// HF2=1 then short-circuited the injection; that broke r6 reset.
		// Now we just inject like any other IRQ — no wait, no special path.

		waitDspRxEmpty();

		// The waits above end early once the device is torn down (Hardware::requestUcTermination), and a host command
		// sent without them can overtake the data it belongs behind: a Q voice DSP then parses a batch from the wrong
		// word, jumps to a data value and runs into words that are no instruction. Nothing reaches a DSP from then on.
		if (m_hardware.isUcTerminationRequested())
			return;

		dsp().injectExternalInterrupt(_irq);
		wakeUp();

		// Wait for the external interrupt to be moved to the internal pending
		// queue by processExternalInterrupts().  Once there, it sits ahead of
		// any future HRDF in the FIFO, preserving ordering.  This is much
		// cheaper than hasPendingInterrupts() which also waits for long
		// interrupt handlers to complete.
		m_hardware.ucYieldLoop([&]()
		{
			return dsp().hasPendingExternalInterrupts();
		});

		// BatchComplete ends with `move n6,y:aa`, aa is the flag of its main loop, see waitBatchProcessed
		if (cmd == HostCommand::BatchComplete)
		{
			const auto op = m_memory.get(dsp56k::MemArea_P, static_cast<dsp56k::TWord>(HostCommand::BatchComplete) + 1);
			m_commandProcessingActive = (op & 0xffc0ff) == 0x7e0000;
			m_batchFlagAddr = (op >> 8) & 0x3f;
		}

		hdiTransferDSPtoUC();
	}

	uint8_t MqDsp::hdiUcReadIsr(uint8_t _isr)
	{
		if (m_thread)
		{
			// Yield to let the DSP process pending data. On real hardware,
			// the DSP runs at ~100MHz and processes data almost instantly.
			m_hardware.ucYieldLoop([&]()
			{
				return dsp().hasPendingInterrupts() || (hdi08().hasRXData() && hdi08().rxInterruptEnabled());
			});

			// Transfer DSP TX data to UC RX
			hdiTransferDSPtoUC();

			// While the Q loads its DSP programs, wait for the DSP to read the word instead of reporting TXDE
			// clear right away. The MC uploads word by word and busy-waits for TXDE after each one ($0B1974 in
			// OS 3.02), and its software watchdog ($09A2D0) reboots the MC after ~33s without service - which
			// the upload never gives it, it runs before the OS main loop. Letting the UC burn emulated time
			// while the host has not scheduled the DSP thread ate that budget and the MC rebooted mid-upload:
			// the firmware then resets the DSPs and uploads again, a post-boot DSP reset is ignored here, so
			// the re-upload landed as data in the running programs and the Q never booted (reliably on 1-2
			// cores, rarely on a loaded host). The waits above only cover a DSP that reads via its RX
			// interrupt - the boot loaders poll HRDF instead.
			if (hdi08().hasRXData() && m_hardware.getModel() == DeviceModel::Q && m_hardware.getEsaiFrameIndex() == 0)
			{
				// guard so a DSP that never reads cannot block the UC forever, not part of the handshake
				constexpr uint64_t maxDspInstructions = 10000000;	// ~0.1s of DSP time, a loader reads within a few
				const uint64_t start = dsp().getInstructionCounter();
				m_hardware.ucYieldLoop([&]()
				{
					return hdi08().hasRXData() && dsp().getInstructionCounter() - start < maxDspInstructions;
				});
			}

			// TXDE back-pressure: if the DSP still has unprocessed RX data,
			// clear TXDE to prevent the UC from writing more. On real hardware,
			// TXDE stays 0 until the DSP reads the word. This enforces
			// UC-DSP synchronization during firmware loading.
			if (hdi08().hasRXData())
				_isr &= ~mc68k::Hdi08::Txde;
		}

		// transfer DSP host flags HF2&3 to uc
		const auto hf23 = hdi08().readControlRegister() & 0x18;
		_isr &= ~0x18;
		_isr |= hf23;

		return _isr;
	}

	void MqDsp::waitDspRxEmpty()
	{
		m_hardware.ucYieldLoop([&]()
		{
			return (hdi08().hasRXData() && hdi08().rxInterruptEnabled()) || dsp().hasPendingExternalInterrupts();
		});
	}

	/*	A DSP receives a batch of commands into a buffer at n6, the receive interrupt writes every word to (r6)+.
		BatchComplete ($82) points r6 back to the start of the buffer and marks the batch pending: `move n6,y:aa`
		clears bit 0 of a flag, Y:$6 on the voice DSPs of the Q and on the microQ, Y:$1 on the FX DSP of the Q. The main
		loop parses the batch later, from its wait for the next audio block, and sets bit 0 again when it is done.

		Whatever the UC sends in between overwrites the batch: the next BatchStart, a host command that resets r6, and
		above all the two data words of the Y memory write ($98) that the Q OS sends to a voice DSP right after every
		BatchComplete. They land in Y:$578 and Y:$579, the command word and the first parameter. The DSP then parsed the
		address of that write, $2C, as the command to load voice 44 (Y:$19, the last command word, read $00002C in a
		dump). Its record lookup ran into the record of voice 4 and wrote the parameters into that voice's handler
		chain, the voice jumped to a parameter value, ran on to the end of P memory and the JIT dispatcher called a
		null entry: the access violation that ended about one Q demo playback in twenty under load.

		On hardware the DSP is so much faster than the UC that the main loop has long taken the batch. Here its thread
		may not even have run since. Everything that goes to the DSP after BatchComplete therefore waits until the batch
		is done; not BatchComplete itself, the UC goes on with the other DSPs meanwhile.

		BatchComplete has to be taken first, until then bit 0 still says done from the batch before: it waits among
		the pending interrupts, and while the DSP runs it the processing mode is FastInterrupt. Asked in this order,
		like hasPendingInterrupts.
	*/
	void MqDsp::waitBatchProcessed()
	{
		if(!m_commandProcessingActive)
			return;

		m_commandProcessingActive = false;

		// held in reset, it will not process anything
		if(m_haltDSP.isHalting())
			return;

		constexpr auto batchComplete = static_cast<dsp56k::TWord>(HostCommand::BatchComplete);

		m_hardware.ucYieldLoop([&]()
		{
			return dsp().hasPendingInterrupt(batchComplete) || dsp().getProcessingMode() == dsp56k::DSP::FastInterrupt
				|| (m_memory.get(dsp56k::MemArea_Y, m_batchFlagAddr) & 1) == 0;
		});
	}

}
