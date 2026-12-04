#include "88lib/boards/nu20b.h"

#include <algorithm>

namespace emu88Lib
{
	using sh2::Bus;

	namespace
	{
		constexpr uint32_t g_area = 0x01000000;
		constexpr uint32_t g_dramBase = 0x01000000;
		constexpr uint32_t g_dramSize = 0x80000;
		constexpr uint32_t g_sramBase = 0x02000000;
		constexpr uint32_t g_sramSize = 0x10000;
		constexpr uint32_t g_area3Base = 0x03000000;
		constexpr uint32_t g_area3Size = 0x10000;
		constexpr uint32_t g_area4Base = 0x04000000;
		constexpr uint32_t g_area4Size = 0x400000;
		constexpr uint32_t g_xpBase = 0x04000000;
		constexpr uint32_t g_cspBase = 0x04200000;
		constexpr uint32_t g_cspSize = 0x4000;
		constexpr uint32_t g_lcdBase = 0x04280000;
		constexpr uint32_t g_gaBase = 0x04380000;
		constexpr uint32_t g_area5Base = 0x05000000;
		constexpr uint32_t g_area5Size = 0x10000;
		// Area 5 ends where the on-chip register field's page starts.
		constexpr uint32_t g_area5End = 0x05ff0000;
		constexpr uint32_t g_programBase = 0x06000000;

		constexpr unsigned g_irqGateArray = 7;
		constexpr unsigned g_irqXp = 6;

		// Gate-array registers. The ones below 0x05 are the switch-matrix rows.
		constexpr uint8_t g_gaScanRows = 5;
		constexpr uint8_t g_gaPortIn0 = 0x3a;
		constexpr uint8_t g_gaPortIn1 = 0x3b;
		constexpr uint8_t g_gaIrqStatus = 0x3c;
		constexpr uint8_t g_gaIrqKey = 0x3e;

		// What the status register reports.
		constexpr uint8_t g_irqKey = 0x00;
		constexpr uint8_t g_irqControlTick = 0x08;
		constexpr uint8_t g_irqTimerTick = 0x09;

		// The RTOS tick runs from power-on. The 100 Hz control pass paces the LFOs, and the
		// boot code is not ready for it during its first three seconds.
		constexpr uint64_t g_timerTickStates = Nu20b::CpuClockHz / 1000;
		constexpr uint64_t g_controlTickStates = Nu20b::CpuClockHz / 100;
		constexpr uint64_t g_controlTickHoldOff = 3 * uint64_t{Nu20b::CpuClockHz};

		// One display byte per DREQ0 pulse, should the firmware ever have the DMAC write the panel.
		constexpr uint64_t g_lcdDmaByteStates = 800;

		// AD inputs. The firmware accepts this level as a healthy backup battery on AN1; what the
		// other channels watch is not known, and the same level satisfies them.
		constexpr uint16_t g_analogLevel = 0x266;

		// The CSP's three effect units read SIO 18-23 and return on the same slots. The XP's
		// program strobes six words out of SDOA per frame, and reads as many from SDIA.
		constexpr size_t g_insertSlot = 18;
		constexpr size_t g_insertWords = 6;

		// Key codes, switch-matrix row * 8 + column. The gate array reports a press with
		// bit 7 set and a release without it.
		constexpr uint8_t g_keyDec = 0x08;
		constexpr uint8_t g_keyF6 = 0x10;
		constexpr uint8_t g_keyUtility = 0x20;
		constexpr uint8_t g_keyF1 = 0x21;
		constexpr uint8_t g_keyShift = 0x26;
		constexpr uint8_t g_keyPerform = 0x27;

		// The panel is scanned at 100 Hz: a key has to stay closed across a scan to count as
		// a press and open across another to count as a release.
		constexpr uint32_t g_keyHold = Nu20b::SampleRate * 40 / 1000;
		constexpr uint32_t g_keyGap = Nu20b::SampleRate * 300 / 1000;
	}

	Nu20b::Nu20b(const std::vector<uint8_t>& _cpuRom, const std::vector<uint8_t>& _programRom,
	             std::vector<uint8_t> _waveRom, const bool _factoryReset)
		: m_waveRom(std::move(_waveRom))
	{
		if(_cpuRom.size() != CpuRomSize || _programRom.size() != ProgramRomSize || m_waveRom.size() != WaveRomSize)
			return;

		// Every chip select decodes fewer address lines than its area has, so each one repeats
		// through the whole area. The access classes are the areas' own, which the bus state
		// controller times from the firmware's wait-state setup.
		auto& bus = m_machine.bus();
		bus.load(0, _cpuRom.data(), _cpuRom.size());
		bus.map_ram(g_dramBase, g_dramSize, Bus::kClsDram);
		for(uint32_t address = g_dramBase + g_dramSize; address < g_dramBase + g_area; address += g_dramSize)
			bus.mirror(address, g_dramSize, g_dramBase);
		bus.map_ram(g_sramBase, g_sramSize, Bus::kClsCs1);
		for(uint32_t address = g_sramBase + g_sramSize; address < g_sramBase + g_area; address += g_sramSize)
			bus.mirror(address, g_sramSize, g_sramBase);
		bus.map_ram(g_area3Base, g_area3Size, Bus::kClsCs2);
		for(uint32_t address = g_area3Base + g_area3Size; address < g_area3Base + g_area; address += g_area3Size)
			bus.mirror(address, g_area3Size, g_area3Base);
		// Area 4: RAM underneath, the chips decoded on top of it.
		bus.map_ram(g_area4Base, g_area4Size, Bus::kClsCs3);
		for(uint32_t address = g_area4Base + g_area4Size; address < g_area4Base + g_area; address += g_area4Size)
			bus.mirror(address, g_area4Size, g_area4Base);
		bus.map_device(g_xpBase, 0x4000, &m_xpDevice, Bus::kClsCs3);
		bus.map_device(g_cspBase, g_cspSize, &m_cspDevice, Bus::kClsCs3);
		bus.map_device(g_lcdBase, Bus::kLineSize, &m_lcdDevice, Bus::kClsCs3);
		bus.map_device(g_gaBase, Bus::kLineSize, &m_gaDevice, Bus::kClsCs3);
		bus.set_noexec(g_xpBase, 0x4000);
		bus.set_noexec(g_cspBase, g_cspSize);
		bus.set_noexec(g_lcdBase, Bus::kLineSize);
		bus.set_noexec(g_gaBase, Bus::kLineSize);
		bus.map_ram(g_area5Base, g_area5Size, Bus::kClsArea5);
		for(uint32_t address = g_area5Base + g_area5Size; address < g_area5End; address += g_area5Size)
			bus.mirror(address, g_area5Size, g_area5Base);
		bus.map_rom(g_programBase, ProgramRomSize, Bus::kClsArea6);
		bus.load(g_programBase, _programRom.data(), _programRom.size());
		for(uint32_t address = g_programBase + ProgramRomSize; address < g_programBase + g_area; address += ProgramRomSize)
			bus.mirror(address, ProgramRomSize, g_programBase);
		for(uint32_t area = 1; area <= 6; ++area)
			bus.mirror(0x08000000 + area * g_area, area == 5 ? g_area5End - g_area5Base : g_area, area * g_area);
		m_machine.cpu().invalidate_all();

		m_xp.mapWaveRom(0, m_waveRom.data(), m_waveRom.size(), xpLib::XP::PhysicalWaveRomWidth::bits16);
		m_xp.setInterruptCallback([this](const bool _level) { m_machine.set_irq_pin(g_irqXp, _level); });
		m_machine.sci(0).set_tx_sink([this](const uint8_t _value, bool, uint64_t) { m_midiOut.write(_value); });
		m_machine.adc().set_sampler([](unsigned) -> uint16_t { return g_analogLevel; });

		// The effects DSP has its own DRAM. Its program is compiled when the firmware starts it
		// and when a write changes it, not on every write.
		m_csp.setEramConnected(true);
		m_csp.setAutoReJit(false);
		m_csp.clear();

		m_midiIn = std::make_unique<synthLib::MidiRateLimiter>([this](const uint8_t _value)
		{
			m_machine.sci(0).receive_byte(_value);
		});
		m_midiIn->setSamplerate(SampleRate);
		m_midiIn->setRateLimit(3125);
		m_midiIn->setPreserveEventOrder(true);
		m_midiIn->setResetPause(0.05f);

		m_valid = true;
		reset();
		boot(_factoryReset);
	}

	Nu20b::~Nu20b()
	{
		cancelEvents();
	}

	void Nu20b::cancelEvents()
	{
		for(auto* event : {&m_timerTickEvent, &m_controlTickEvent, &m_lcdDmaEvent})
		{
			if(*event) m_machine.sched().cancel(*event);
			*event = 0;
		}
	}

	void Nu20b::reset()
	{
		cancelEvents();
		m_machine.reset();
		// The card-sense inputs on port B: no card in any slot.
		m_machine.ports().set_input_b(0);
		m_xp.reset();
		m_gaRegisters.fill(0);
		m_keyEvents.clear();
		m_heldKeys = 0;
		m_irqPending = m_timerTickPending = m_controlTickPending = false;
		setCspReady(false);
		m_cspDirty = false;
		m_cspMode = 0;
		// The machine's state counter is monotonic across a reset: the sample pacing
		// re-anchors to it.
		m_cycleTarget = m_machine.now();
		m_timerTickEvent = m_machine.sched().schedule(m_cycleTarget + g_timerTickStates, &onTimerTick, this);
		m_controlTickEvent = m_machine.sched().schedule(m_cycleTarget + g_controlTickHoldOff, &onControlTick, this);
	}

	// =====================================================================
	// Setup
	// =====================================================================

	void Nu20b::boot(const bool _factoryReset)
	{
		// A blind timeline of key presses, as a user would type them, rather than watching
		// firmware state. The play screen is up well within the first six seconds.
		run(6 * SampleRate);

		if(_factoryReset)
		{
			// UTILITY, F6 twice to page the menu to the one with 7 Factory, F1 to pick it and
			// F6 to execute. User memory starts write protected, so that brings up a notice
			// instead; DEC turns the protection off, F6 closes the notice, and F6 executes for
			// real. The firmware lands on the patch play screen by itself.
			for(const auto key : {g_keyUtility, g_keyF6, g_keyF6, g_keyF1, g_keyF6, g_keyDec, g_keyF6, g_keyF6})
				tap(key, g_keyHold, g_keyGap);
			run(4 * SampleRate);
		}

		setKey(g_keyShift, true);
		run(SampleRate * 60 / 1000);
		tap(g_keyPerform, SampleRate * 100 / 1000, 0);
		setKey(g_keyShift, false);
		run(SampleRate);

		// Nothing the setup sent out belongs to the song.
		std::vector<synthLib::SMidiEvent> discarded;
		m_midiOut.getEvents(discarded);
	}

	void Nu20b::run(uint32_t _samples)
	{
		while(_samples-- > 0)
			renderSample();
	}

	void Nu20b::tap(const uint8_t _code, const uint32_t _hold, const uint32_t _gap)
	{
		setKey(_code, true);
		run(_hold);
		setKey(_code, false);
		run(_gap);
	}

	void Nu20b::setKey(const uint8_t _code, const bool _pressed)
	{
		if(_pressed)
			m_heldKeys |= uint64_t{1} << _code;
		else
			m_heldKeys &= ~(uint64_t{1} << _code);
		m_keyEvents.push_back(static_cast<uint8_t>(_pressed ? (_code | 0x80) : _code));
		if(!m_irqPending)
			deliverIrq();
	}

	// =====================================================================
	// Gate array
	// =====================================================================

	uint8_t Nu20b::gateArrayRead(const uint8_t _reg)
	{
		if(_reg < g_gaScanRows)
			return static_cast<uint8_t>(m_heldKeys >> (_reg * 8));

		const uint8_t value = m_gaRegisters[_reg];
		switch(_reg)
		{
		case g_gaPortIn0:
			return 0xfe; // active low; bit 0 drives an LED
		case g_gaPortIn1:
			return 0xff; // the VALUE dial's switch and the volume knob's PHRASE PREVIEW switch
		case g_gaIrqStatus:
			// A tick is acknowledged by its status, a key only once its code is read.
			if(m_irqPending && value != g_irqKey)
				acknowledgeIrq();
			break;
		case g_gaIrqKey:
			if(m_irqPending && m_gaRegisters[g_gaIrqStatus] == g_irqKey)
				acknowledgeIrq();
			break;
		default:
			break;
		}
		return value;
	}

	// Everything shares IRQ7, which stays asserted until the firmware has taken the event;
	// keys go first, then the control tick, then the RTOS tick.
	void Nu20b::deliverIrq()
	{
		if(!m_keyEvents.empty())
		{
			m_gaRegisters[g_gaIrqStatus] = g_irqKey;
			m_gaRegisters[g_gaIrqKey] = m_keyEvents.front();
			m_keyEvents.pop_front();
		}
		else if(m_controlTickPending)
		{
			m_controlTickPending = false;
			m_gaRegisters[g_gaIrqStatus] = g_irqControlTick;
		}
		else if(m_timerTickPending)
		{
			m_timerTickPending = false;
			m_gaRegisters[g_gaIrqStatus] = g_irqTimerTick;
		}
		else
		{
			return;
		}
		m_irqPending = true;
		m_machine.set_irq_pin(g_irqGateArray, true);
	}

	void Nu20b::acknowledgeIrq()
	{
		m_irqPending = false;
		m_machine.set_irq_pin(g_irqGateArray, false);
		deliverIrq();
	}

	void Nu20b::onTimerTick(void* _self, const uint64_t _when, uint64_t)
	{
		auto* board = static_cast<Nu20b*>(_self);
		board->m_timerTickPending = true;
		if(!board->m_irqPending)
			board->deliverIrq();
		board->m_timerTickEvent = board->m_machine.sched().schedule(_when + g_timerTickStates, &onTimerTick, board);
	}

	void Nu20b::onControlTick(void* _self, const uint64_t _when, uint64_t)
	{
		auto* board = static_cast<Nu20b*>(_self);
		board->m_controlTickPending = true;
		if(!board->m_irqPending)
			board->deliverIrq();
		board->m_controlTickEvent = board->m_machine.sched().schedule(_when + g_controlTickStates, &onControlTick, board);
	}

	// DMAC channel 0 in external-request mode, aimed at the display: the gate array would pulse
	// DREQ0 once per byte, as it does for the JV-1080's character display.
	bool Nu20b::lcdDmaWanted()
	{
		auto& dmac = m_machine.dmac();
		if(!dmac.enabled(0) || ((dmac.chcr(0) >> sh2::Dmac7034::kRsShift) & 0xf) != 0)
			return false;
		const uint32_t target = dmac.dar(0) & 0x07ffffff;
		return target >= g_lcdBase && target < g_lcdBase + 2;
	}

	void Nu20b::onLcdDma(void* _self, const uint64_t _when, uint64_t)
	{
		auto* board = static_cast<Nu20b*>(_self);
		board->m_lcdDmaEvent = 0;
		if(!board->lcdDmaWanted())
			return;
		board->m_machine.dmac().set_dreq(0, true);
		board->m_machine.dmac().set_dreq(0, false);
		board->m_lcdDmaEvent = board->m_machine.sched().schedule(_when + g_lcdDmaByteStates, &onLcdDma, board);
	}

	// =====================================================================
	// CSP
	// =====================================================================
	//
	// The host interface is the JD-990's: CRAM writes at 0000, configuration registers at 0800,
	// PRAM writes at 1000, and read strobes for CRAM, the host register and PRAM at 2000, 2800 and
	// 3000. The firmware polls the busy bit at offset 0 around every transfer; nothing here takes
	// time the host can see, so it never finds the chip busy.

	void Nu20b::cspWrite(const uint16_t _offset, const uint8_t _value)
	{
		// A host register read. The chip kept running while the CPU changed its program, so it
		// catches up before the latch is read.
		if(_offset >= 0x2800 && _offset < 0x3000)
		{
			if(m_csp.programTainted())
				m_csp.cacheProgram();
			for(int i = 0; i < 64; ++i)
			{
				m_csp.runProgram();
				m_csp.sync();
			}
			m_csp.hostWrite(_offset, _value);
			return;
		}

		m_csp.hostWrite(_offset, _value);

		// CRAM or PRAM: a write that changed the compiled program is compiled at the next sample.
		// A delay tap is read live and changes nothing.
		if(_offset < 0x0800 || (_offset >= 0x1000 && _offset < 0x2000))
		{
			const auto writes = m_csp.structuralWrites();
			if(writes != m_cspStructuralWrites)
			{
				m_cspDirty = true;
				m_cspStructuralWrites = writes;
			}
			return;
		}

		// Configuration register A, written as 00 mm 80 07: mode 03 loads a program, 02 runs it,
		// and the last byte commits it.
		if(_offset == 0x0805)
		{
			m_cspMode = _value;
			if(_value == 0x03)
			{
				m_csp.clear();
				setCspReady(false);
			}
			else if(_value == 0x02)
			{
				m_csp.cacheProgram();
				m_cspDirty = false;
				setCspReady(true);
			}
		}
		else if(_offset == 0x0807 && m_cspMode == 0x02)
		{
			m_csp.cacheProgram();
			m_cspDirty = false;
			for(int i = 0; i < 64; ++i)
			{
				m_csp.runProgram();
				m_csp.sync();
			}
			setCspReady(true);
		}
	}

	void Nu20b::setCspReady(const bool _ready)
	{
		m_cspReady = _ready;
		// A stale serial chain must not ring into the next program.
		if(!_ready)
			m_csp.clearSIO();
	}

	// The XP keeps the voices, the mix and the outputs; the CSP is an insert loop on its serial
	// ports. The words of this frame's SDOA strobes go to the effect units, and what they return
	// reaches the XP's SDIA taps during the next frame: the two chips' serial pipelines, as one
	// frame of latency.
	void Nu20b::runInsertLoop()
	{
		auto& dsp = m_xp.dsp();
		auto* const input = m_csp.getSIOInput();
		const auto& sends = dsp.serialOutput(xpLib::Dsp::SerialBus::a);
		const auto sendCount = std::min<size_t>(dsp.serialOutputCount(xpLib::Dsp::SerialBus::a), g_insertWords);
		for(size_t i = 0; i < g_insertWords; ++i)
			input[g_insertSlot + i] = i < sendCount ? sends[i] : 0;

		std::array<int32_t, g_insertWords> returns{};
		if(m_cspReady)
		{
			m_csp.checkTaint();
			if(m_cspDirty)
			{
				m_csp.cacheProgram();
				m_cspDirty = false;
			}
			m_csp.sync();
			m_csp.runProgram();
			const auto* const output = m_csp.getSIOOutput();
			std::copy_n(output + g_insertSlot, g_insertWords, returns.begin());
		}
		dsp.setSerialInput(xpLib::Dsp::SerialBus::a, returns.data(), returns.size());
	}

	// =====================================================================
	// MIDI
	// =====================================================================

	void Nu20b::addMidiEvent(const synthLib::SMidiEvent& _event)
	{
		m_midiIn->write(synthLib::SMidiEvent{_event});
	}

	void Nu20b::readMidiOut(std::vector<synthLib::SMidiEvent>& _events)
	{
		m_midiOut.getEvents(_events);
	}

	void Nu20b::transportDiscontinuity(const uint32_t _generation)
	{
		m_midiIn->transportDiscontinuity(_generation);
	}

	// =====================================================================
	// Frame
	// =====================================================================

	Nu20b::SampleFrame Nu20b::renderSample()
	{
		if(!m_valid)
			return {0, 0};

		m_midiIn->processSample();
		if(!m_lcdDmaEvent && lcdDmaWanted())
			m_lcdDmaEvent = m_machine.sched().schedule(m_machine.now() + 1, &onLcdDma, this);

		// One audio frame of the CPU clock, exactly 625 states.
		m_cycleTarget += CpuClockHz / SampleRate;
		while(m_machine.now() < m_cycleTarget)
			m_machine.run(m_cycleTarget - m_machine.now());

		m_xp.step();
		runInsertLoop();

		const auto& dsp = m_xp.dsp();
		const auto& output = dsp.serialOutput(xpLib::Dsp::SerialBus::b);
		return dsp.serialOutputCount(xpLib::Dsp::SerialBus::b) >= 2 ? SampleFrame{output[0], output[1]}
		                                                            : SampleFrame{0, 0};
	}
}
