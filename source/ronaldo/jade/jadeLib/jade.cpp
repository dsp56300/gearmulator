#include "jade.h"

#include <algorithm>
#include <cmath>

#include "firmwareHacks.h"
#include "firmwareHacksUi.h"

#include "rom.h"
#include "jadeSysex.h"
#include "jadetypes.h"

#include "dsp56kBase/logging.h"

namespace jadeLib
{
	namespace
	{
		constexpr uint64_t kH8ClockHz = 10000000;	// phi: 20 MHz crystal / 2

		// P6 (gate-array status line) reads high; P9/P11 bit 7 report the wave
		// expansions. The analog inputs read a healthy backup battery.
		constexpr uint16_t kAnalogBattery = 0x2a0;

		// models the EP->TVF bus which drops a few bits and sign extends
		int32_t epToTvf(int32_t out)
		{
			uint32_t u = (uint32_t)out;
			uint32_t in = (u & 0x0001FFFFu)            // D0..D16 pass-through
						| ((u & 0x00080000u) >> 2);    // D19 -> D17 (sign)
			return (int32_t)(in << 14) >> 14;          // sign-extend bit 17
		}

		// models the TVF->CSP bus which drops a few bits and sign extends
		int32_t tvfToCsp(int32_t out)
		{
			uint32_t u  = (uint32_t)out;
			uint32_t in = ((u & 0x0003FFFFu) << 5)   // D0..D17 -> D5..D22
						|  (u & 0x00800000u);        // D23     -> D23
			return (int32_t)(in << 8) >> 8;          // sign-extend bit 23
		}
	}

	// The v1.05 DT1 router (00:5872) writes its 0x15 "Now Receiving" status
	// to the task-5 reload low byte in on-chip RAM instead of the UI status
	// byte in page-8 SRAM (firmwareHacks.h; the old core matched the writing
	// PC). The core does not expose the PC of the instruction making a bus
	// access, so the write is recognised by what it carries: the legitimate
	// reload value is 10, and nothing else stores 0x15 there from page 0.
	// Send it where it was meant to go.
	void Jade::RamHook::write8(const uint32_t _a, const uint8_t _v)
	{
		if ((_a & 0xffff) == fw::Task5ReloadLowAddr && _v == fw::ReceivingStatusMessage &&
			board.m_machine.cpu().regs().cp == 0)
		{
			board.m_sram[fw::UiStatusMessageAddr] = _v;
			return;
		}
		mem[_a & 0x7f] = _v;
	}

	BoardRoms::BoardRoms(const std::vector<uint8_t>& _firmware, const std::vector<uint8_t>& _waveRom,
	                     const std::vector<ExpansionRom>& _expansions)
	{
		// Both the firmware and the de-scrambled 6 MiB internal wave ROM are
		// required — the synth can't make sound without the PCM. _firmware is
		// already CPU byte order and _waveRom already de-scrambled (both handled
		// by the Rom / WaveRom classes at load; see rom.h).
		valid = !_firmware.empty() && _waveRom.size() == WaveRom::Size;

		firmware.assign(FirmwareSize, 0xff);
		const auto n = std::min<size_t>(_firmware.size(), FirmwareSize);
		std::copy_n(_firmware.begin(), n, firmware.begin());

		if(!valid)
			return;

		// Assemble the EP's PCM address space: the internal chips at banks 0-5,
		// plus any removable expansion at its own bank base (PCM card = bank 6,
		// SR-JV board = bank 8). The EP addresses a byte as (bank << 20) | offset,
		// so a larger buffer with the expansion at the right bank is all it needs.
		size_t pcmSize = _waveRom.size();
		for(const auto& e : _expansions)
			pcmSize = std::max(pcmSize, static_cast<size_t>(e.bank()) * ExpansionRom::BankSize + e.getData().size());

		// A power-of-two span, so the EP masks its addresses into this buffer
		// directly instead of padding a copy of it.
		size_t span = 1;
		while(span < pcmSize)
			span <<= 1;
		pcm.assign(span, 0);
		std::copy(_waveRom.begin(), _waveRom.end(), pcm.begin());
		for(const auto& e : _expansions)
		{
			const size_t base = static_cast<size_t>(e.bank()) * ExpansionRom::BankSize;
			std::copy(e.getData().begin(), e.getData().end(), pcm.begin() + base);
			(e.kind() == ExpansionRom::Kind::PcmCard ? pcmCardPresent : srJvPresent) = true;
		}
	}

	Jade::Jade(const std::vector<uint8_t>& _firmware, const std::vector<uint8_t>& _waveRom,
	             const std::vector<ExpansionRom>& _expansions)
		: Jade(std::make_shared<const BoardRoms>(_firmware, _waveRom, _expansions))
	{
	}

	Jade::Jade(std::shared_ptr<const BoardRoms> _roms, const Config& _config)
		: m_machine(h8500::ChipModel::H8_570, 3)
		, m_sram(SramSize, 0)
		, m_roms(std::move(_roms))
		, m_follower(_config.isFollower())
		, m_stacked(_config.stackUnits > 1)
		, m_stackValue(fw::stackValue(_config.stackUnits, _config.stackNumber))
	{
		m_valid = m_roms->valid;
		const auto& rom = m_roms->firmware;

		// ---- bus -------------------------------------------------------------
		// The firmware ROM is immutable: two ROM ranges (page-0 low half with
		// the vector table + boot, and pages 1-7); the page-0 0x8000-0xFFFF
		// carve-out is battery SRAM. The register field is decoded in page 0
		// and in the top page (the machine mirrors it there).
		auto& bus = m_machine.bus();
		bus.map_device(JadeBus::kSramBase, SramSize, &m_sramDevice, h8500::BusClass::W16_S3);	// battery SRAM
		bus.map_rom(0x00000, 0x8000, h8500::BusClass::W16_S2);
		bus.load(0x00000, rom.data(), 0x8000);
		bus.map_rom(0x10000, RomSize - 0x10000, h8500::BusClass::W16_S2);
		bus.load(0x10000, rom.data() + 0x10000, RomSize - 0x10000);

		// A unit of a stack does not send what it receives on to MIDI out, see
		// fw::StackThruBranchAddr. Its own copy of the firmware in the bus
		// memory is changed, never the ROMs the units share.
		if (m_stacked && std::equal(std::begin(fw::StackThruCode), std::end(fw::StackThruCode),
			rom.begin() + (fw::StackThruBranchAddr - fw::StackThruBranchOffset)))
		{
			bus.load(fw::StackThruBranchAddr, &fw::StackThruBranchAlways, 1);
		}
		bus.map_device(0x08000, 0xf680 - 0x8000, &m_sramDevice, h8500::BusClass::W16_S3);
		bus.map_device(0x0ff80, 0x80, &m_sramDevice, h8500::BusClass::W8_S3);
		bus.map_device(fw::Task5ReloadLowAddr & ~0x7fu, 0x80, &m_ramHook, h8500::BusClass::W16_S2);
		bus.map_device(0xe0000, 0x10000, &m_pageE, h8500::BusClass::W16_S3);
		bus.map_device(0xf0000, 0xfe80, &m_pageF, h8500::BusClass::W8_S3);	// up to the register-field mirror
		m_machine.io().assign(ISPDevice::kDrBase, 64, &m_isp);
		m_machine.cpu().invalidate_all();

		// ---- chip wiring -------------------------------------------------------
		m_machine.isp_regs().set_isf_clear_hook([this](const unsigned _n) { m_isp.onISFClear(static_cast<int>(_n)); });
		m_machine.sysregs570().set_ibe_hook([this](const bool _on) { m_isp.setBusMasterEnabled(_on); });
		m_machine.pwm().set_route_hook([this](const unsigned _n)
		{
			m_machine.isp_regs().set_icf(_n == 0 ? 14 : 15, true);	// ICFH6 / ICFH7
			if (_n == 0)
				m_isp.onPWMCompare0();	// Solo Sync edge
		});
		m_machine.sci(0).set_rx_hook([this] { m_isp.onSciRxActivity(); });
		m_machine.sci(0).set_tx_sink([this](const uint8_t _b, uint64_t)
		{
			if (!m_follower)
				m_midiOutParser.write(_b);
		});
		m_machine.ports570().set_write_hook([this](const unsigned _port, const uint8_t _dr, uint8_t)
		{
			if (_port == 6)
				m_isp.onCtrl5Write(_dr);	// CTRL5 = P6.0: the DR12 handshake
		});
		m_isp.setEpBurstHooks([this] { m_epSavedPort = m_ep.saveHostPort(); }, [this] { m_ep.restoreHostPort(m_epSavedPort); });
		// A kernel call from a host-called routine is swallowed and aborts the call.
		m_machine.cpu().set_trapa_hook([this](uint8_t)
		{
			if (!m_inHostCall)
				return true;
			m_hostCallTrapa = true;
			return false;
		});

		if(!m_valid)
			return;

		// The EP's PCM address space, see BoardRoms
		m_ep.setROM(m_roms->pcm.data(), m_roms->pcm.size());

		// CSP effect DSPs: CSP1 has no external DRAM; CSP2 drives the 256Kx18
		// external delay RAM. Re-JIT is driven from the firmware's own upload
		// boundaries (see cspWrite / renderAudioFrame).
		m_csp[0].clear();
		m_csp[1].clear();
		m_csp[0].setEramConnected(false);
		m_csp[1].setEramConnected(true);
		m_csp[0].setAutoReJit(false);
		m_csp[1].setAutoReJit(false);
		m_cspReady[0] = m_cspReady[1] = false;

		// MIDI-in rate limiter → SCI at wire rate; a small pause after a long
		// sysex gives the firmware's parser time between back-to-back patch dumps.
		m_midiInRateLimiter.setSamplerate(static_cast<float>(g_sampleRate));
		m_midiInRateLimiter.setDefaultRateLimit();		// 3125 B/s = 31.25 kbaud
		m_midiInRateLimiter.setSysexPause(0.02f);		// 20 ms between sysex messages
		m_midiInRateLimiter.setSysexPauseLengthThreshold(100);
		m_midiInRateLimiter.setSysexFilter([](const synthLib::SysexBuffer& _sysex)
		{
			// The JD-990 implementation chart does not include MTS or Universal
			// Master Fine Tuning. Do not spend its emulated DIN bandwidth on them.
			return !synthLib::isUniversalTuningSysex(_sysex);
		});
		// v1.05 ignores All Sound Off, so a transport stop or jump would leave every
		// note sounding; it answers All Notes Off, after the hold pedal is lifted.
		m_midiInRateLimiter.setSilence(synthLib::MidiRateLimiter::Silence::HoldOffAllNotesOff);
		m_midiInRateLimiter.setSysexReadyCallback([this](const synthLib::SMidiEvent& _event)
		{
			return isSysexReady(_event);
		});

		powerOn();

		// Editor front-panel transport. Button/Rotary/RequestState frames arrive
		// via addMidiEvent (this worker thread), so the handlers touch the board
		// from the same thread that runs it. LcdVram/Leds go the other way (see
		// emitLcd/emitLeds, drained in readMidiOut). The SED1335 raises evChanged
		// at most once per flush() (called once per renderSample).
		m_lcd.evChanged.addListener([this]() { m_lcdDirty = true; });
		m_remote.evButtonChanged.addListener([this](const uint32_t _button, const bool _pressed) { remoteButton(_button, _pressed); armPanelRefresh(); });
		m_remote.evRotaryChanged.addListener([this](const bool _clockwise) { setEncoder(_clockwise); armPanelRefresh(); });
		m_remote.evRequestState.addListener([this]() { requestFullState(); });
		// An explicit snapshot request is not a panel gesture: its dumps must
		// never carry the LiveRecordBegin marker, or the editor would apply the
		// whole record as per-parameter Ui gestures instead of a preset change.
		// A patch change still on its way to the firmware is not in the SRAM
		// yet, and a torn record cannot be read: both publish once the wire has
		// settled, like after a mode change.
		m_remote.evRequestTempPatch.addListener([this]()
		{
			if (m_midiInRateLimiter.idle(sysex::changesLiveRecord) && emitLiveRecord(false))
				return;
			m_publishLiveRecordAfterWireIdle = true;
			armTempPatchRefresh();
		});
		// The editor's changes up to this mark are in the MIDI-in queue (frames
		// and MIDI arrive in order), and a publication waits for them to reach
		// the firmware: stamped with it, it tells the editor what it includes.
		m_remote.evStateMark.addListener([this](const uint32_t _mark)
		{
			m_stateMark = _mark;
			// A panel record published under the previous mark may reach the
			// editor after this change and be dropped there as stale: publish
			// once more, after this change has reached the firmware.
			if (m_panelPublishedSinceMark)
			{
				m_panelPublishedSinceMark = false;
				armPanelRefresh();
			}
		});
		// Mode-as-boot-parameter: a SetPlayMode frame (the first frame of every
		// device state blob, and the editor's mode buttons) warm-boots the
		// firmware into the requested mode, synchronously on this worker thread,
		// so frames queued behind it (a restore's state dumps) reach the wire
		// only after the reboot has landed.
		m_remote.evSetPlayMode.addListener([this](const uint8_t _mode)
		{
			if (_mode > static_cast<uint8_t>(fw::PlayMode::Rhythm))
				return;
			const auto mode = static_cast<fw::PlayMode>(_mode);
			if (fw::playMode(m_sram) == mode)
				return;	// already there — a reboot would only cost time
			if (!bootIntoMode(mode))
				LOG("Firmware did not reach play mode " << static_cast<int>(_mode));
		});
		// UI augmentation (fw::UiDriver): click-to-focus, screen jumps and
		// focus-gated encoder drags, arriving over the same transport. Drags
		// edit values, so they arm the republish like any other panel input.
		m_remote.evUiClick.addListener([this](const uint8_t _cy, const uint8_t _cx) { m_ui->clickCell(_cy, _cx); });
		m_remote.evUiDoubleClick.addListener([this](const uint8_t _cy, const uint8_t _cx, const std::vector<uint8_t>& _initPatch)
		{
			m_ui->doubleClickCell(_cy, _cx, _initPatch);
			armPanelRefresh();
		});
		m_remote.evUiHover.addListener([this](const uint8_t _cy, const uint8_t _cx) { m_ui->hoverCell(_cy, _cx); });
		m_remote.evUiJump.addListener([this](const uint8_t _id) { m_ui->jumpToScreen(_id); });
		m_remote.evUiDrag.addListener([this](const int _detents) { m_ui->encoderDrag(_detents); armPanelRefresh(); });
		m_remote.evUiDragFixed.addListener([this](const bool _start, const int _pixels) { m_ui->encoderDragFixed(_start, _pixels); armPanelRefresh(); });
		m_remote.evUiDragAt.addListener([this](const int _detents, const uint8_t _cy, const uint8_t _cx)
		{
			if (m_ui->encoderDragAt(_detents, _cy, _cx))
				armPanelRefresh();
		});
		m_remote.evUiDragFixedAt.addListener([this](const bool _start, const int _pixels, const uint8_t _cy, const uint8_t _cx)
		{
			if (m_ui->encoderDragFixedAt(_start, _pixels, _cy, _cx))
				armPanelRefresh();
		});

		// UI augmentation driver — must exist before the factory reset below,
		// which already pumps renderSample.
		m_ui.reset(new fw::UiDriver(*this));

		// The battery SRAM is empty (we don't persist it), so initialise the
		// factory patch memory the way the front panel would — headless.
		runFactoryReset();

		m_analogPath[0].setSampleRate(static_cast<float>(g_sampleRate));
		m_analogPath[1].setSampleRate(static_cast<float>(g_sampleRate));
	}

	Jade::~Jade() = default;

	// Power-on reset: the CPU with its peripherals, the ISP's volatile state,
	// the board pins. The battery SRAM and the tone generator state are kept.
	void Jade::powerOn()
	{
		m_machine.reset();
		// The previous core zeroed the on-chip RAM on every reset and the
		// firmware's warm boot depends on it (stale task and LCD-queue state
		// otherwise leaves the splash on the display); a power cycle clears it.
		std::fill_n(m_machine.bus().mem() + m_machine.config().ram_base, m_machine.config().ram_size, uint8_t(0));
		std::fill(std::begin(m_ramHook.mem), std::end(m_ramHook.mem), uint8_t(0));
		m_isp.reset();
		m_h8CycleTarget = m_machine.now();
		m_h8CycleFrac = 0;
		for (unsigned ch = 0; ch < 4; ++ch)
			m_machine.adc().set_input(ch, kAnalogBattery);
		// Input pins: everything reads low except the gate-array status line
		// (P6, tied high) and the expansion presence bits (P9/P11 bit 7).
		for (unsigned port = 1; port <= 12; ++port)
			m_machine.ports570().set_pins(port, 0x00);
		m_machine.ports570().set_pins(6, 0xff);
		m_machine.ports570().set_pins(9, m_roms->pcmCardPresent ? 0x80 : 0x00);
		m_machine.ports570().set_pins(11, m_roms->srJvPresent ? 0x80 : 0x00);
	}

	bool Jade::hostCall(const uint8_t _cp, const uint16_t _pc, const uint16_t _r0, const uint8_t _dp, const uint8_t _ep)
	{
		auto& cpu = m_machine.cpu();
		// A pending exception at entry would dispatch into the hijacked
		// context on the first step — defer to the caller instead.
		if (cpu.exception_pending())
			return false;

		const State saved = cpu.regs();
		const bool savedSleep = cpu.sleeping();

		auto& st = cpu.regs();
		cpu.set_sleeping(false);
		st.r[0] = _r0;
		// Small pad below the live SP; callers are responsible for invoking
		// this only in a context whose stack can take the callee (see
		// UiDriver::onInstructionBoundary).
		st.r[7] = static_cast<uint16_t>((st.r[7] - 0x08) & ~1u);
		st.dp = _dp;
		st.ep = _ep;
		st.sr |= 0x0700;	// hold off all maskable interrupts for the call (a
							// field-map build would otherwise be interleaved with the firmware)
		constexpr uint16_t kSentinelPC = 0xfffe;
		st.r[7] = static_cast<uint16_t>(st.r[7] - 2);
		m_machine.bus().write16(cpu.stack_addr(st.r[7]), kSentinelPC);
		st.cp = _cp;
		st.pc = _pc;

		m_inHostCall = true;
		m_hostCallTrapa = false;
		const uint64_t cyclesBefore = m_machine.now();
		// Interrupts may run inside the call (the callee can lower the mask; the
		// ISR returns to it), so only faults abort: address error, trace, and
		// a kernel TRAPA swallowed by the hook.
		const uint64_t faultsBefore = cpu.faults_taken();
		bool ok = false;
		for (long steps = 0; steps < 4000000; ++steps)
		{
			// The CPU alone: no scheduler events during the call. The ISP's OS
			// tick (ISF9) would otherwise let the RTOS context-switch away from
			// the hijacked routine; the peripherals catch up afterwards, as the
			// old per-instruction core effectively did too.
			cpu.step();
			if (cpu.regs().pc == kSentinelPC && cpu.regs().cp == _cp)
			{
				ok = true;
				break;
			}
			// A kernel call was swallowed by the TRAPA hook, or a fault (address
			// error, trace) was taken at this boundary: its handler has not run
			// yet — bail out and roll back.
			if (m_hostCallTrapa || cpu.faults_taken() != faultsBefore)
				break;
		}
		m_inHostCall = false;

		// The call consumed emulated time (peripheral time bases must stay
		// monotonic, so the clock is not rolled back); credit the render
		// loop's budget instead, so the firmware isn't starved of execution
		// for the equivalent stretch of samples afterwards — a field-map build
		// (dozens of renders) would otherwise freeze it for seconds.
		m_h8CycleTarget += m_machine.now() - cyclesBefore;

		cpu.regs() = saved;
		cpu.set_sleeping(savedSleep);
		cpu.discard_pending_exceptions();
		return ok;
	}

	// =========================================================================
	// External bus: pages E and F
	// =========================================================================
	uint8_t Jade::pageERead(const uint16_t _off)
	{
		if (_off < 0x0080)	// EP register file
		{
			const uint8_t v = m_ep.read(_off);
			// A read can clear the sample-end latch (the IRQ0 ISR ack).
			m_machine.intc().set_irq_pin(0, m_ep.irqPending());
			return v;
		}
		if (_off >= 0x4000 && _off < 0x4080) return m_tvf.read(static_cast<uint16_t>(_off - 0x4000));	// TVF
		if (_off >= 0x8000) return m_sram[_off];	// page-E SRAM mirror
		return 0xff;
	}

	void Jade::pageEWrite(const uint16_t _off, const uint8_t _val)
	{
		// EP register writes never touch the IRQ0 latch (it changes only in
		// reset, the reg-9 ack read and renderVoice), so no refresh here.
		if (_off < 0x0080) { m_ep.write(_off, _val); return; }
		if (_off >= 0x4000 && _off < 0x407f) { m_tvf.write(static_cast<uint16_t>(_off - 0x4000), _val); return; }
		if (_off >= 0x8000) m_sram[_off] = _val;
	}

	uint8_t Jade::pageFRead(const uint16_t _off)
	{
		if (_off == 0xa000) return m_lcd.readData();
		if (_off == 0xa002) return 0x00;			// LCD status: ready
		// CSP1/2 status port: bit 0 = data-valid (the firmware polls this
		// during microcode upload). Always ready.
		if (_off == 0x0000 || _off == 0x4000) return 0x01;
		if (_off < 0x4000) return cspRead(0, _off);
		if (_off < 0x8000) return cspRead(1, static_cast<uint16_t>(_off - 0x4000));
		return 0xff;
	}

	void Jade::pageFWrite(const uint16_t _off, const uint8_t _val)
	{
		if (_off == 0xa000) { m_lcd.writeData(_val);    return; }
		if (_off == 0xa002) { m_lcd.writeCommand(_val); return; }
		if (_off < 0x4000) { cspWrite(0, _off, _val); return; }
		if (_off < 0x8000) cspWrite(1, static_cast<uint16_t>(_off - 0x4000), _val);
	}

	void Jade::cspWrite(const int _chip, const uint16_t _off, const uint8_t _val)
	{
		auto& dsp = m_csp[_chip];

		if(_off == 0x0805)
		{
			m_cspMode[_chip] = _val;
			if(_val == 0x03)      { dsp.clear(); setCspReady(_chip, false); }
			else if(_val == 0x02) { dsp.cacheProgram(); setCspReady(_chip, true); }
		}

		// Host-readback sync point: the real chip kept executing while the H8
		// modified its program, so catch it up before exposing the latch.
		if(_off >= 0x2800 && _off < 0x3000)
		{
			if(dsp.programTainted())
				dsp.cacheProgram();
			for(int f = 0; f < 64; ++f) { dsp.runProgram(); dsp.sync(); }
			dsp.hostWrite(_off, _val);
			return;
		}

		dsp.hostWrite(_off, _val);

		// A firmware write that completed a pinned coefficient (its low byte comes last) is put back at once
		if(_chip == 0 && (_off & 1) && _off < 0x0800 && m_audioInput)
		{
			for(const auto& pin : m_cspPins)
			{
				if(pin.slot == _off >> 1)
					writeCspPin(pin);
			}
		}

		// Firmware-driven re-JIT (the dispatcher's auto re-JIT is off for Jade):
		//  * A CRAM/PRAM write that actually changed the compiled program marks
		//    the chip dirty; renderAudioFrame recompiles a LIVE chip the same
		//    sample. (memOffs/delay-tap edits do NOT bump structuralWrites —
		//    array mode reads them live, no recompile.)
		//  * csp_upload_all ends a whole-program upload by writing its marker to
		//    base+0x80B (0xF6 CSP1 / 0xFB CSP2) — recompile immediately on that.
		if(_off < 0x0800 || (_off >= 0x1000 && _off < 0x2000))	// CRAM or PRAM
		{
			const uint64_t sw = dsp.structuralWrites();
			if(sw != m_cspLastStructural[_chip])
			{
				m_cspDirty[_chip] = true;
				m_cspLastStructural[_chip] = sw;
			}
		}
		else if(_off == 0x080b)	// csp_upload_all end-of-upload marker
		{
			if(_chip == 0 && m_audioInput)
				applyInputLanePins();
			dsp.cacheProgram();
			m_cspDirty[_chip] = false;
		}

		// Final run-mode byte (02 80 07 to 0x805..807): decode + settle.
		if(_off == 0x0807 && m_cspMode[_chip] == 0x02)
		{
			if(_chip == 0 && m_audioInput)
				applyInputLanePins();
			dsp.cacheProgram();
			m_cspDirty[_chip] = false;
			for(int f = 0; f < 64; ++f) { dsp.runProgram(); dsp.sync(); }
			setCspReady(_chip, true);
		}
	}

	uint8_t Jade::cspRead(const int _chip, const uint16_t _off)
	{
		return m_csp[_chip].hostRead(_off);
	}

	void Jade::setCspReady(const int _chip, const bool _ready)
	{
		m_cspReady[_chip] = _ready;
		if(!_ready)
			m_csp[_chip].clearSIO();	// a stale SIO chain must not ring into the next program
	}

	void Jade::setAudioInputEnabled(const bool _enabled)
	{
		m_audioInput = _enabled;
		m_input = {0, 0};

		if(_enabled)
			applyInputLanePins();
		else
			m_cspPins.clear();	// the firmware sets the lanes up again at the next note on them
	}

	void Jade::applyInputLanePins()
	{
		// CSP1 mixes each voice lane with three multiplies, in this order: left, right and a third route that is 0 for
		// a tone on MIX. The firmware writes them at note-on and on live pan edits. An input lane is a voice on MIX,
		// panned hard to its side (L50 = 7fff / 0000, R50 = 0000 / 7fff, as the firmware writes them)
		m_cspPins.clear();

		const auto& prg = m_csp[0].base();
		constexpr uint32_t lanes[] = {g_inputLaneL, g_inputLaneR};

		for(size_t side = 0; side < 2; ++side)
		{
			const auto iram = static_cast<uint16_t>(0xe6 + lanes[side]);

			std::vector<uint16_t> slots;
			for(uint16_t pc = 0; pc < PRAM_SIZE; ++pc)
			{
				const CSPInstr in(prg.instr0[pc], prg.instr1[pc], prg.instr2[pc], 0);
				if((in.opcode == 0x20 || in.opcode == 0x30) && in.storeCtrl == 0 && in.memOffs == iram)
					slots.push_back(pc);
			}

			if(slots.size() != 3)
			{
				LOG("Audio input muted: the CSP1 program has " << slots.size() << " multiplies on lane " << lanes[side] << " instead of 3");
				m_cspPins.clear();
				return;
			}

			for(size_t i = 0; i < 3; ++i)
				m_cspPins.push_back({slots[i], static_cast<int16_t>(i == side ? 0x7fff : 0)});
		}

		for(const auto& pin : m_cspPins)
			writeCspPin(pin);
	}

	void Jade::writeCspPin(const CspPin& _pin)
	{
		auto& dsp = m_csp[0];

		// CRAM is big-endian on the H8 bus: high byte first, the low byte completes the slot
		const auto coef = static_cast<uint16_t>(_pin.coef);
		dsp.hostWrite(static_cast<size_t>(_pin.slot) * 2, static_cast<uint8_t>(coef >> 8));
		dsp.hostWrite(static_cast<size_t>(_pin.slot) * 2 + 1, static_cast<uint8_t>(coef & 0xff));

		const uint64_t sw = dsp.structuralWrites();
		if(sw != m_cspLastStructural[0])
		{
			m_cspDirty[0] = true;
			m_cspLastStructural[0] = sw;
		}
	}

	void Jade::renderAudioFrame(int32_t _out[2])
	{
		int32_t epFrame[EPEmulator::kMaxVoiceCount];
		int32_t synthBus[EPEmulator::kMaxVoiceCount];

		m_ep.renderFrame(epFrame);
		// A voice sample-end asserts IRQ0; the CPU takes it at its next
		// instruction boundary.
		m_machine.intc().set_irq_pin(0, m_ep.irqPending());
		for (int i = 0; i < EPEmulator::kMaxVoiceCount; i++)
			synthBus[i] = epToTvf(epFrame[i]);
		m_tvf.processFrame<EPEmulator::kMaxVoiceCount>(epFrame, synthBus);

		// Select the memOffs codegen from the current play mode: Patch bakes
		// (static taps, faster), Performance/Rhythm/demo defer to the array path
		// (live delay-tap edits, no recompile). Sniffed from SRAM 0xCCD5.
		const bool bake = m_sram[0x0CCD5] == 0;	// 0 Patch / 1 Performance / 2 Rhythm
		if(bake != m_cspBakeMemOffs)
		{
			m_cspBakeMemOffs = bake;
			m_csp[0].setMemOffsBaked(bake);
			m_csp[1].setMemOffsBaked(bake);
		}

		// Give each dispatcher its per-sample chance to (re)compile. A structural
		// edit that landed this sample on a LIVE chip is compiled now — the same
		// point the interpreter re-caches — so the JIT tracks it bit-exactly; a
		// whole-program upload runs muted in load mode and defers to the end
		// strobe (0x805/0x807/0x80B).
		for(int c = 0; c < 2; ++c)
		{
			if(m_cspReady[c])
			{
				m_csp[c].checkTaint();
				if(m_cspDirty[c]) { m_csp[c].cacheProgram(); m_cspDirty[c] = false; }
			}
		}
		auto& rt0 = m_csp[0].runtime();
		auto& rt1 = m_csp[1].runtime();

		for (int i = 0; i < 4; i++)
			rt0.synthInput[i] = tvfToCsp(synthBus[20 + i]);
		for (int i = 0; i < 20; i++)
			rt0.synthInput[4 + i] = tvfToCsp(synthBus[i]);
		std::fill(rt0.synthInput + 24, rt0.synthInput + 32, 0);
		if(m_audioInput)
		{
			rt0.synthInput[g_inputLaneL] = m_input.first;
			rt0.synthInput[g_inputLaneR] = m_input.second;
		}
		// QUESTION: if the tvf -> csp voices are here shifted by 20, why is there a 1:1 correspondence in the real hardware?

		// Both CSPs execute their frame before the SIO connection advances,
		// matching the one-sample inter-chip latency.
		if(m_cspReady[0]) { m_csp[0].sync(); m_csp[0].runProgram(); }
		if(m_cspReady[1]) { m_csp[1].sync(); m_csp[1].runProgram(); }
		if(m_cspReady[0] && m_cspReady[1])
			std::copy(rt0.sioOutput, rt0.sioOutput + 32, rt1.sioInput);

		const auto toS18 = [](const int64_t _v)
		{
			if(_v > 131071)  return static_cast<int32_t>(131071);
			if(_v < -131072) return static_cast<int32_t>(-131072);
			return static_cast<int32_t>(_v);
		};
		_out[0] = toS18(int64_t(rt1.sioOutput[4]) >> 6);
		_out[1] = toS18(int64_t(rt1.sioOutput[7]) >> 6);
	}

	void Jade::addMidiEvent(const synthLib::SMidiEvent& _event)
	{
		if (_event.type == synthLib::MidiEventType::TransportDiscontinuity)
		{
			m_midiInRateLimiter.transportDiscontinuity(_event.transportGeneration);
			return;
		}

		// Front-panel transport frames (F0 7D) are consumed here — on this worker
		// thread — so setButton/setEncoder touch the board from the same thread
		// that runs it (no cross-thread race with renderSample).
		if(!_event.sysex.empty() && m_remote.receive(_event))
			return;

		// Coalesce patch loads: browsing quickly queues one full temp-patch dump
		// per click at 31.25 kbaud (~0.3 s each) and the firmware's UI stays busy
		// for the whole backlog. A new dump supersedes any queued (not yet
		// transmitting) temp-patch dumps — only the newest patch is worth
		// delivering. The first DT1 of a group (temp base, offset 0) triggers
		// the purge, so a group never drops its own later chunks.
		const auto isTempPatchDt1 = [](const synthLib::SysexBuffer& _s)
		{
			return _s.size() > 9 && _s[0] == 0xf0 && _s[1] == 0x41 && _s[3] == 0x57 &&
				_s[4] == 0x12 && _s[5] == sysex::AreaTempPatch;
		};
		if (isTempPatchDt1(_event.sysex) && _event.sysex[7] == 0 && _event.sysex[8] == 0)
		{
			m_midiInRateLimiter.purgePendingSysex([&isTempPatchDt1](const synthLib::SMidiEvent& _e)
			{
				return isTempPatchDt1(_e.sysex);
			});
		}

		// Coalesce parameter streams the same way: host automation and MIDI Learn
		// send a value per audio block, more than the wire carries (a one-byte DT1
		// is 12 bytes, 3.8 ms at 31.25 kbaud). Queued, the stale values would play
		// a sweep back late and in slow motion and hold up every note behind them.
		// A DT1 that writes the same bytes as one still waiting (same address, same
		// length) takes its place in the queue, so the queue holds at most one value
		// per address and every automated parameter gets its turn on the wire: each
		// reaches the firmware with the newest value as fast as the wire allows.
		// Behind a queued DT1 that writes some of the same bytes (a patch dump) it
		// must not overtake, and it queues at the end instead.
		sysex::Dt1View dt1;
		if (sysex::parseDT1(_event.sysex, dt1))
		{
			const auto& msg = _event.sysex;
			const auto begin = dt1.address;
			const auto end = dt1.address + static_cast<uint32_t>(dt1.dataLen);

			m_midiInRateLimiter.writeSuperseding(synthLib::SMidiEvent(_event),
				[&msg](const synthLib::SMidiEvent& _e)
				{
					return _e.sysex.size() == msg.size() && std::equal(msg.begin(), msg.begin() + 9, _e.sysex.begin());
				},
				[begin, end](const synthLib::SMidiEvent& _e)
				{
					sysex::Dt1View other;
					return sysex::parseDT1(_e.sysex, other) &&
						other.address < end && begin < other.address + static_cast<uint32_t>(other.dataLen);
				});
			return;
		}

		// Everything else is real MIDI: the rate limiter drip-feeds the bytes
		// into the SCI at wire rate, gated on the firmware's own RX-ring backlog
		// (see renderSample) so bulk transfers can never overrun the firmware
		// parser ("MIDI Buffer Full"). It extracts the exact byte count for
		// channel messages (0 data bytes are real) and the full sysex block.
		//
		// Dense controller streams are thinned on the way in, see
		// ControllerIntervalSamples - the limiter itself drops nothing, so
		// without this a host sending faster than the wire backs up without
		// bound and delays every note behind it.
		m_controllerThinner.write(synthLib::SMidiEvent(_event), static_cast<uint32_t>(m_samplesRendered));
	}

	void Jade::readMidiOut(std::vector<synthLib::SMidiEvent>& _events)
	{
		const auto append = [&_events](std::vector<synthLib::SMidiEvent>& _src)
		{
			if(_src.empty())
				return;
			if(_events.empty())
				std::swap(_events, _src);
			else
			{
				_events.insert(_events.end(), _src.begin(), _src.end());
				_src.clear();
			}
		};

		// a follower has nothing: its MIDI out, panel frames and live records are never produced
		if (m_follower)
			return;

		m_midiOutParser.getEvents(m_midiOutEvents);
		append(m_midiOutEvents);		// firmware SCI MIDI-out
		append(m_pendingRemoteOut);		// editor transport (LcdVram/Leds)
	}

	void Jade::beginFirmwareDigest()
	{
		m_firmwareDigesting = true;
		m_digestSince = m_samplesRendered;
	}

	bool Jade::firmwareDigested() const
	{
		// A firmware that never sleeps (a demo song, a full stack of voices) must not
		// hold the edits back forever; this is longer than one rebuild.
		constexpr uint64_t kDigestTimeoutSamples = static_cast<uint64_t>(g_sampleRate) / 10;
		return !m_firmwareDigesting || m_samplesRendered - m_digestSince >= kDigestTimeoutSamples;
	}

	bool Jade::isSysexReady(const synthLib::SMidiEvent& _event) const
	{
		if (firmwareDigested())
			return true;
		// Only parameter writes wait, see firmwareDigested: patch dumps are long enough
		// to give the firmware its time on the wire, and their chunks must not each
		// pay for a rebuild.
		constexpr size_t kParameterMaxBytes = 4;
		sysex::Dt1View dt1;
		return !sysex::parseDT1(_event.sysex, dt1) || dt1.dataLen > kParameterMaxBytes;
	}

	Jade::SampleFrame Jade::renderSample()
	{
		if(!m_valid)
			return {0, 0};

		++m_samplesRendered;

		// The place in the stack is not the firmware's to change: the System
		// Setup page reaches every unit alike, and units that all end up with
		// the same setting play the same notes, or none. Not while a headless
		// boot or factory reset is setting the SRAM up.
		if (m_stacked && !m_headless)
			m_sram[fw::StackAddr] = m_stackValue;

		// Hand over any controller value held back whose interval has passed, so it
		// reaches the limiter in time to be drained below.
		m_controllerThinner.flush(static_cast<uint32_t>(m_samplesRendered));

		// Release up to one wire-rate byte of buffered MIDI-in into the SCI
		// before the H8 runs this sample — but only while the FIRMWARE's own RX
		// ring backlog is small (it discards the ENTIRE backlog on overflow and
		// shows "MIDI Buffer Full"; one slow parser stretch — patch/perf writes
		// re-initialising voices and effects — during a bulk transfer such as
		// the state restore after a card-swap reboot is enough). A real sender
		// cannot see the ring; we can (fw::midiRxBacklog), so delivery simply
		// matches the firmware's actual consumption. The gate is byte-level:
		// realtime and channel messages wait with the rest, which the hardware
		// wire would force anyway at saturation.
		if (fw::midiRxBacklog(*this) < 64)
			m_midiInRateLimiter.processSample();

		// UI augmentation housekeeping: key-tap releases, screen-jump
		// sequencing, deferred-work nudges (see firmwareHacksUi.h).
		m_ui->process();

		// Deferred editor-button edges (remoteButton min-hold): apply queued
		// presses/releases once their edge gap has elapsed.
		processRemoteButtons();

		// Advance the H8 by one audio sample's worth of phi states. phi is
		// 10 MHz: the firmware programs SCI BRR=9/CKS=0 for MIDI, H8/570 table
		// 12.1 maps that to a 20 MHz crystal, and §8.3 divides fOSC by two.
		// 10 MHz / 44.1 kHz = 226 + 33400/44100 states per sample: the whole
		// part goes straight in and m_h8CycleFrac carries the remainder
		// (integer Bresenham — exact, no float drift). The machine runs the CPU in
		// slices bounded by its scheduler's events (ISP services, peripherals);
		// deferred UI work needs the PC at instruction boundaries, so while any
		// is pending the slice is a single instruction.
		const auto rate = static_cast<uint32_t>(g_sampleRate);
		m_h8CycleTarget += kH8ClockHz / rate;
		m_h8CycleFrac   += static_cast<uint32_t>(kH8ClockHz % rate);
		if(m_h8CycleFrac >= rate)
		{
			m_h8CycleFrac -= rate;
			++m_h8CycleTarget;
		}
		while(m_machine.now() < m_h8CycleTarget)
		{
			if (m_ui->hasDeferredWork())
			{
				m_machine.run(1);	// one instruction, events and interrupts included
				m_ui->onInstructionBoundary();
			}
			else
			{
				m_machine.run(m_h8CycleTarget - m_machine.now());
			}
		}

		// The firmware has digested the last input once it sleeps with nothing left
		// to take, see firmwareDigested.
		if (m_firmwareDigesting && m_machine.cpu().sleeping() && fw::midiRxBacklog(*this) == 0 && !m_isp.encoderDeltaPending())
			m_firmwareDigesting = false;

		// Publish front-panel edits after this sample's H8 slice. In particular,
		// this lets an ISF10 encoder interrupt finish before its SRAM snapshot is
		// considered, rather than racing a mouse event that has only just filled
		// DR31H. Patch/performance snapshots are throttled; rhythm and post-reboot
		// publications retain their slower settling window.
		processLiveRecordRefresh();

		// Coalesce any display writes this sample and mirror the panel (graphical
		// LCD + lamp LEDs) to a connected editor. Skipped during the headless
		// factory reset — no editor is attached yet and it would emit thousands
		// of throwaway frames; the reset forces one full re-sync when it lands.
		m_lcd.flush();
		if(m_lcdThrottle)
			--m_lcdThrottle;
		if(!m_headless && !m_follower)
		{
			emitLcd(m_emitFullState);
			emitLeds(m_emitFullState);
			m_emitFullState = false;
		}

		// During the headless factory reset no notes play, so the audio chain is
		// silent anyway; running the 24-voice engine per sample would just make
		// the reset crawl — emit silence and skip it. (The CSP still receives its
		// program via the page-F register writes above; only the audio render is
		// skipped.)
		if(m_headless)
		{
			return {0, 0};
		}

		int32_t frame[2] = {0, 0};
		renderAudioFrame(frame);

		// Post-DAC analog output path — the last stage of the hardware chain
		// before the jack. Opt-in (see setAnalogEmulation): the filters keep no
		// useful history while off, so flush them on the way in or the first
		// enabled sample plays back whatever was left in the FIR.
		const bool analog = m_analogEnabled.load(std::memory_order_relaxed);
		if(analog != m_analogActive)
		{
			m_analogActive = analog;
			if(analog)
			{
				m_analogPath[0].reset();
				m_analogPath[1].reset();
			}
		}

		SampleFrame result;
		if(!analog)
			result = {frame[0], frame[1]};
		else
			result = {static_cast<int32_t>(std::lround(m_analogPath[0].process(static_cast<float>(frame[0])))),
				static_cast<int32_t>(std::lround(m_analogPath[1].process(static_cast<float>(frame[1]))))};
		return result;
	}

	void Jade::setButton(const uint32_t _button, const bool _pressed)
	{
		if(_button >= static_cast<uint32_t>(Button::Count))
			return;
		// Drive the corresponding scan-matrix bit; the ISP re-scans the affected
		// sense line, so the firmware sees the press/release (ISF3).
		const PanelKey key = g_buttonMatrix[_button];
		m_isp.panelSetBit(key.row, key.col, _pressed);
	}

	void Jade::remoteButton(const uint32_t _button, const bool _pressed)
	{
		if(_button >= static_cast<uint32_t>(Button::Count))
			return;

		// Preview plays its notes on every unit in full, whatever the Stack
		// setting: the first unit plays it alone.
		if (m_follower && _button == static_cast<uint32_t>(Button::Preview))
			return;

		auto& b = m_remoteButtons[_button];

		// State this key ends up in once every queued toggle has been applied;
		// an event that wouldn't change it is a duplicate and is dropped.
		const bool projected = b.applied ^ ((b.pendingToggles & 1) != 0);
		if(_pressed == projected)
			return;

		++b.pendingToggles;
		++m_remoteButtonsPending;

		// Apply immediately when the gap already allows it — the common case.
		processRemoteButtons();
	}

	void Jade::processRemoteButtons()
	{
		if(!m_remoteButtonsPending)
			return;

		for(uint32_t i = 0; i < static_cast<uint32_t>(Button::Count); ++i)
		{
			auto& b = m_remoteButtons[i];
			if(!b.pendingToggles)
				continue;
			if(m_samplesRendered - b.lastEdge < MinButtonEdgeGapSamples)
				continue;	// this key's contact (or gap) has not lasted long enough yet

			b.applied = !b.applied;
			b.lastEdge = m_samplesRendered;
			--b.pendingToggles;
			--m_remoteButtonsPending;
			setButton(i, b.applied);
		}
	}

	void Jade::setEncoder(const bool _clockwise)
	{
		// One detent per event → ±1 step on the alpha dial (DR31H + ISF10).
		m_isp.encoderDelta(_clockwise ? 1 : -1);
	}

	uint32_t Jade::computeLedBitmap() const
	{
		// Bit 24: firmware is on a play screen (patch, performance or rhythm
		// select page). Bits 25-26: the play mode — published here rather than
		// read by the plugin, because the bitmap is computed on the board's own
		// thread where the SRAM read is race-free. Bit 27: Patch/Common/General,
		// where the editor replaces the character-by-character name control.
		uint32_t uiState = fw::isOnPlayScreen(m_sram) ? (1u << 24) : 0;
		uiState |= static_cast<uint32_t>(fw::playMode(m_sram)) << 25;
		if (fw::currentUiScreen(m_sram) == fw::PatchCommonGeneralScreenId)
			uiState |= 1u << 27;
		// bit i = lit state of Led i (the firmware-written lamp bytes in SRAM).
		uint32_t bitmap = 0;
		for(uint32_t i = 0; i < static_cast<uint32_t>(Led::Count); ++i)
		{
			if(led(static_cast<Led>(i)))
				bitmap |= (1u << i);
		}
		return uiState | (bitmap);
	}

	bool Jade::emitTempPatch(const bool _panelOrigin)
	{
		// Runs on the board's own thread, so the H8 is not mid-instruction and
		// the SRAM read is a plain, race-free snapshot. A record the firmware
		// has not finished writing fails the extractor's validity gate.
		if (!fw::readTempPatch(m_sram, m_liveRecordScratch))
			return false;

		if (_panelOrigin)
		{
			SysexRemoteControl::sendSysexLiveRecordBegin(m_pendingRemoteOut, sysex::AreaTempPatch, m_stateMark);
			m_panelPublishedSinceMark = true;
		}

		std::vector<synthLib::SysexBuffer> dumps;
		sysex::buildTempPatchDumps(m_liveRecordScratch.data(), dumps);
		for (auto& dump : dumps)
		{
			auto& e = m_pendingRemoteOut.emplace_back(synthLib::MidiEventSource::Internal);
			e.sysex = std::move(dump);
		}
		return true;
	}

	bool Jade::emitTempRhythm(const bool _panelOrigin)
	{
		if (!fw::readTempRhythm(m_sram, m_liveRecordScratch))
			return false;

		if (_panelOrigin)
		{
			SysexRemoteControl::sendSysexLiveRecordBegin(m_pendingRemoteOut, sysex::AreaTempRhythm, m_stateMark);
			m_panelPublishedSinceMark = true;
		}

		const auto base = sysex::makeAddress(sysex::AreaTempRhythm, 0, 0, 0);
		for (uint32_t o = 0; o < sysex::RhythmSize; o += sysex::MaxDumpChunk)
		{
			const auto len = std::min(sysex::MaxDumpChunk, sysex::RhythmSize - o);
			auto& e = m_pendingRemoteOut.emplace_back(synthLib::MidiEventSource::Internal);
			e.sysex = sysex::buildDT1(base + o, m_liveRecordScratch.data() + o, len);
		}
		return true;
	}

	bool Jade::emitLiveRecord(const bool _panelOrigin)
	{
		// the first unit's record is the stack's
		if (m_follower)
			return true;

		// Publish whichever record the unit is actually editing. In rhythm mode
		// the temp patch is not what the panel touches, and the rhythm setup is
		// 13x larger, so exactly one of the two goes out.
		return fw::playMode(m_sram) == fw::PlayMode::Rhythm
			? emitTempRhythm(_panelOrigin)
			: emitTempPatch(_panelOrigin);
	}

	void Jade::armTempPatchRefresh()
	{
		m_tempPatchRefresh = static_cast<uint32_t>(g_sampleRate) / 2;	// 0.5 s after the LAST input
	}

	void Jade::armPanelRefresh()
	{
		const bool alreadyPending = m_liveRecordPanelOrigin;
		m_liveRecordPanelOrigin = true;

		if (fw::playMode(m_sram) == fw::PlayMode::Rhythm)
		{
			armTempPatchRefresh();
			// Start the cap on the first input of a burst only — re-arming it on
			// every detent would defeat it.
			if (!m_liveRecordMaxWait)
				m_liveRecordMaxWait = static_cast<uint32_t>(g_sampleRate) * 2;
			return;
		}

		// Start the periodic clock only for a new gesture. Subsequent input
		// restarts the trailing sync but never postpones the next live update.
		if (!alreadyPending)
			m_livePatchRefresh = LivePatchRefreshSamples;
		m_livePatchFinal = LivePatchFinalSamples;
	}

	void Jade::processLiveRecordRefresh()
	{
		if (m_follower)
			return;

		const auto mode = fw::playMode(m_sram);

		// A mode change rewrites the temp window, so a publish still pending
		// from the previous mode has nothing valid left to read — its branch
		// below would also never be serviced again. Drop the gesture and arm
		// the standard post-change publication instead. bootIntoMode arms the
		// same one-shot itself; every other mode-change path (a firmware-side
		// mode key, a cross-mode UiJump) lands here.
		if (mode != m_liveRecordMode)
		{
			m_liveRecordMode = mode;
			m_liveRecordPanelOrigin = false;
			m_livePatchRefresh = 0;
			m_livePatchFinal = 0;
			if (!m_publishLiveRecordAfterWireIdle)
			{
				m_publishLiveRecordAfterWireIdle = true;
				m_liveRecordMaxWait = 0;
				armTempPatchRefresh();
			}
		}

		// MIDI still on its way to the firmware that changes the patch, a
		// restore's DT1s for example: the firmware still holds the patch from
		// before it, and publishing that would overwrite the restored mirror. Wait
		// for the wire, then give the firmware one live interval to apply the last
		// message. Only such MIDI waits: any steady traffic (a DAW's clock, notes,
		// another device's SysEx on a shared port) would postpone a panel edit's
		// publication forever.
		if (!m_midiInRateLimiter.idle(sysex::changesLiveRecord))
		{
			m_livePatchRefresh = std::max(m_livePatchRefresh, LivePatchRefreshSamples);
			if (m_tempPatchRefresh)
				m_tempPatchRefresh = std::max(m_tempPatchRefresh, LivePatchRefreshSamples);
			// a post-mode-change publication waits out the whole replay
			if (m_publishLiveRecordAfterWireIdle)
				armTempPatchRefresh();
			return;
		}

		// A post-mode-change publication must outwait the entire wire-rate state
		// replay. Rhythm panel edits use the same slow path because publishing
		// their 6.5 KiB record at 30 Hz would be needlessly expensive.
		if (m_publishLiveRecordAfterWireIdle ||
		    (m_liveRecordPanelOrigin && mode == fw::PlayMode::Rhythm))
		{
			if ((!m_tempPatchRefresh && !m_liveRecordMaxWait) || m_ui->hasPendingWork())
				return;

			const bool settled = m_tempPatchRefresh  && --m_tempPatchRefresh  == 0;
			const bool overdue = m_liveRecordMaxWait && --m_liveRecordMaxWait == 0;
			if (!settled && !overdue)
				return;

			if (!emitLiveRecord(m_liveRecordPanelOrigin))
			{
				m_tempPatchRefresh = LiveRecordRetrySamples;	// a torn SRAM record: back off, retry
				return;
			}

			m_tempPatchRefresh = 0;
			m_liveRecordMaxWait = 0;
			m_publishLiveRecordAfterWireIdle = false;
			m_liveRecordPanelOrigin = false;
			return;
		}

		if (!m_liveRecordPanelOrigin)
			return;

		if (m_livePatchRefresh)
			--m_livePatchRefresh;
		if (m_livePatchFinal)
			--m_livePatchFinal;

		// The interval expiring merely makes a snapshot eligible. Wait until the
		// firmware has acknowledged the currently latched encoder chunk and any
		// click-to-focus work has completed; do not restart the clock meanwhile.
		if (m_livePatchRefresh || m_ui->hasPendingWork() || m_isp.encoderDeltaPending())
			return;

		const bool final = !m_livePatchFinal &&
			!m_ui->hasQueuedEncoderDeltas() && !m_remoteButtonsPending;
		if (!emitLiveRecord(true))
		{
			m_livePatchRefresh = LiveRecordRetrySamples;	// torn record: back off, retry
			return;
		}

		if (final)
		{
			m_liveRecordPanelOrigin = false;
			m_livePatchRefresh = 0;
			m_livePatchFinal = 0;
		}
		else
		{
			m_livePatchRefresh = LivePatchRefreshSamples;
		}
	}

	void Jade::emitLcd(const bool _force)
	{
		if(!_force)
		{
			if(!m_lcdDirty || m_lcdThrottle)	// nothing changed, or still rate-limited
				return;
		}

		// ~30 Hz cap: a graphical frame is ~6.4 KB of SysEx, and the firmware can
		// touch VRAM every sample. The editor doesn't need more than screen rate.
		constexpr uint32_t kLcdEmitIntervalSamples = 1470;	// 44.1 kHz / 30

		m_lcdDirty = false;
		m_lcdThrottle = kLcdEmitIntervalSamples;

		// The firmware repaints its screen for every parameter it receives, mostly
		// with what is already there: during automation that is a stream of
		// identical frames, each one decoded and redrawn by the editor. Only a
		// picture that changed goes out, or a forced one (an editor that connects).
		m_lcd.renderMono(m_lcdMono);
		if (!_force && m_lcdMono == m_lcdSentMono)
			return;
		m_lcdSentMono = m_lcdMono;

		SysexRemoteControl::sendSysexLcd(m_pendingRemoteOut,
			static_cast<uint16_t>(m_lcd.width()), static_cast<uint16_t>(m_lcd.height()), m_lcdMono);
	}

	void Jade::emitLeds(const bool _force)
	{
		const auto bitmap = computeLedBitmap();
		if(!_force && bitmap == m_lastLedBitmap)
			return;
		SysexRemoteControl::sendSysexLeds(m_pendingRemoteOut, bitmap);
		m_lastLedBitmap = bitmap;
	}

	void Jade::runFactoryReset()
	{
		// A fresh unit has empty battery SRAM, so the firmware boots into its
		// "Internal All = Factory Preset" prompt (after an "Internal Battery Low"
		// notice). Reproduce the user's own reset by driving the real front-panel
		// keys: F6 (select Factory Preset) then F5 (Execute), on a BLIND
		// FIXED-SAMPLE timeline (no firmware UI state is polled, so the sequence
		// has no coupling to one build's memory layout). All headless, at max
		// speed.
		if(!m_valid)
			return;

		m_headless = true;

		// Samples @ 44.1 kHz. Generous, since the prompt/confirm screens are
		// stable — only kBootToPrompt has a lower bound (past the battery notice).
		constexpr uint32_t kBootToPrompt    = 90000;	// ~2.0 s: past the battery notice, prompt up
		constexpr uint32_t kKeyHold         =  3000;	// ~68 ms closed contact — a panel scan sees it
		constexpr uint32_t kPromptToConfirm = 40000;	// ~0.9 s for the confirmation screen
		constexpr uint32_t kExecuteSettle   = 70000;	// ~1.6 s: run the copy + reach the play screen

		const auto run = [this](uint32_t _n) { while(_n-- > 0) renderSample(); };
		const auto tap = [this, &run](Button _b, uint32_t _hold)
		{
			setButton(static_cast<uint32_t>(_b), true);
			run(_hold);
			setButton(static_cast<uint32_t>(_b), false);
		};

		run(kBootToPrompt);				// 1. boot until the Factory Preset prompt is up
		tap(Button::F6, kKeyHold);		// 2. select Factory Preset → confirmation screen
		run(kPromptToConfirm);
		tap(Button::F5, kKeyHold);		// 3. Execute → run the real factory patch copy
		run(kExecuteSettle);			//    let the copy finish + settle on the play screen

		m_headless = false;

		resyncPanelAfterHeadless();
	}

	bool Jade::bootIntoMode(const fw::PlayMode _mode)
	{
		if(!m_valid)
			return false;

		// Sysex queued before the reboot was addressed to the firmware that is
		// about to cease to exist; delivering its tail to the new boot would
		// feed the parser a truncated message. The message currently on the
		// wire is unaffected — that truncation is exactly what a real power
		// cycle does, and the firmware's parser resyncs on the next status.
		m_midiInRateLimiter.purgePendingSysex([](const synthLib::SMidiEvent&) { return true; });

		// Seed the byte the firmware restores its play mode from at boot — the
		// same saved_play_mode the CSP memOffs sniffer and fw::UiDriver read.
		m_sram[fw::UiModeAddr] = static_cast<uint8_t>(_mode);

		// The ctor's power-on sequence, with the battery SRAM kept: a valid
		// SRAM makes the factory init unnecessary.
		m_cspReady[0] = m_cspReady[1] = false;
		powerOn();

		// The UI driver's settle timers and cursor model describe firmware
		// state that just ceased to exist. So does a panel republish still
		// pending from before the mode change: the boot loop below pumps
		// renderSample for seconds, which would fire it against a half-booted
		// board. The publication this function arms at the end replaces it.
		m_ui.reset(new fw::UiDriver(*this));
		m_tempPatchRefresh = 0;
		m_liveRecordMaxWait = 0;
		m_liveRecordPanelOrigin = false;
		m_livePatchRefresh = 0;
		m_livePatchFinal = 0;

		// Boot to the play screen: a valid SRAM shows no battery notice and no
		// prompt, so a plain blind settle is enough; the restored mode's patch
		// uploads its CSP effect program during it (page-F access is not
		// gated while headless). The boot animation runs at real pace: the
		// logo scrolls in until ~0.85 s, blinks from 1.5 to 2.15 s, and the
		// play screen reaches the LCD at ~3.3 s after reset.
		m_headless = true;
		constexpr uint32_t kWarmBootSettle = 176400;	// ~4.0 s @ 44.1 kHz: past the boot animation
		for(uint32_t i = 0; i < kWarmBootSettle; ++i)
			renderSample();
		m_headless = false;

		resyncPanelAfterHeadless();

		// Publish the live record (temp patch, or the kit in rhythm mode) once
		// the wire has settled: any state replay queued behind the mode frame
		// is still streaming at this point, and every byte it delivers pushes
		// the deadline out, so the publication reflects the fully restored
		// state — and fills the mirror with the boot-fresh record when nothing
		// gets replayed at all.
		m_publishLiveRecordAfterWireIdle = true;
		armTempPatchRefresh();

		return fw::playMode(m_sram) == _mode;
	}

	void Jade::resyncPanelAfterHeadless()
	{
		m_pendingRemoteOut.clear();
		m_lcdDirty      = false;
		m_lcdThrottle   = 0;
		m_lastLedBitmap = 0xffffffff;
		m_emitFullState = true;
	}
}
