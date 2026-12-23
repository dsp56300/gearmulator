// Headless probe for the state-restore mode switch. Two things:
//  1) Isolated: boot, then press PerfMode held - proves the held-key mode switch works when the H8 is idle.
//  2) Faithful restore repro: press PerfMode BEFORE boot (as Device::setState does at plugin load), then flood
//     the H8 with a restore-sized sysex burst the instant boot finishes. If the mode then fails to switch, the
//     dump flood is what starves the panel scan during the hold - the real bug.

#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"

#include "synthLib/midiTypes.h"

namespace
{
	std::string g_lastLcd;

	void drain(nova::Hardware& _hw)
	{
		std::vector<synthLib::SMidiEvent> out;
		_hw.getMidi().readMidi(out);
		for(const auto& e : out)
		{
			std::string lcd;
			if(nova::getLcdText(e.sysex, lcd))
				g_lastLcd = lcd;
		}
	}

	// pump N whole seconds
	void pump(nova::Hardware& _hw, const double _seconds)
	{
		const auto blocks = static_cast<uint32_t>(_seconds * nova::g_samplerate / 64.0);
		for(uint32_t i = 0; i < blocks; ++i) { _hw.processAudio(64); drain(_hw); }
	}

	// pump until the idle screen (…A000) shows, i.e. boot finished; returns seconds waited
	double pumpUntilBooted(nova::Hardware& _hw)
	{
		uint32_t blocks = 0;
		while(g_lastLcd.find("A000") == std::string::npos && blocks < 15 * nova::g_samplerate / 64)
		{
			_hw.processAudio(64); drain(_hw); ++blocks;
		}
		return blocks * 64.0 / nova::g_samplerate;
	}

	void feedSysex(nova::Hardware& _hw, uint8_t _msgType, uint8_t _buf, size_t _dataBytes)
	{
		std::vector<uint8_t> s = {0xf0, 0x00, 0x20, 0x29, 0x01,
			static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00, _msgType, _buf};
		s.insert(s.end(), _dataBytes, 0x40);
		s.push_back(0xf7);
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex.assign(s.begin(), s.end());
		_hw.getMidi().writeMidi(e);
	}

	// A restore-sized burst: globals + 9 part programs (main+ext) + performance triple - like the real trace.
	void feedRestoreFlood(nova::Hardware& _hw)
	{
		feedSysex(_hw, 0x0f, 0x00, 260);	// global
		feedSysex(_hw, 0x15, 0x28, 280);	// global ext
		for(uint8_t part = 0; part < 9; ++part)
		{
			feedSysex(_hw, 0x00, part, 240);	// program main
			feedSysex(_hw, 0x1e, part, 60);		// program ext
		}
		feedSysex(_hw, 0x05, 0x00, 900);	// perf main
		feedSysex(_hw, 0x1b, 0x00, 120);	// perf cont
		feedSysex(_hw, 0x20, 0x00, 700);	// perf ext
	}
}

int main()
{
	const std::unique_ptr<nova::Hardware> hwp(new nova::Hardware());
	nova::Hardware& hw = *hwp;
	if(!hw.isValid()) { std::cout << "ROM not found\n"; return -1; }

	// ---- Scenario R: faithful restore repro (key pressed BEFORE boot, flood at boot-end) ----
	std::cout << "[R] press PerfMode before boot, then flood at boot-end..." << std::endl;
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, true);
	const double bootSecs = pumpUntilBooted(hw);
	std::cout << "    booted at " << bootSecs << "s, LCD=[" << g_lastLcd << "]" << std::endl;
	feedRestoreFlood(hw);				// flood the instant boot finished
	pump(hw, 0.4);						// key still held ~0.4s into the flood (5s-hold minus ~4.6s boot)
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, false);
	pump(hw, 4.0);						// let the flood drain
	const bool rSwitched = g_lastLcd.find("Perf") != std::string::npos;
	std::cout << "    LCD=[" << g_lastLcd << "]  => " << (rSwitched ? "Perf (switched)" : "Prog (FAILED to switch)") << std::endl;

	// reset to a known idle
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyProgram, true); pump(hw, 3.0);
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyProgram, false); pump(hw, 1.0);

	// ---- Scenario F: fix concept (un-flooded window BEFORE the flood) ----
	std::cout << "[F] press PerfMode, wait 1.5s un-flooded, THEN flood..." << std::endl;
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, true);
	pump(hw, 1.5);						// un-flooded: mode should switch here
	const bool fSwitchedEarly = g_lastLcd.find("Perf") != std::string::npos;
	feedRestoreFlood(hw);
	pump(hw, 0.4);
	hw.getFrontPanel().setPressed(nova::KeyCode::KeyPerformance, false);
	pump(hw, 4.0);
	const bool fSwitched = g_lastLcd.find("Perf") != std::string::npos;
	std::cout << "    switchedBeforeFlood=" << fSwitchedEarly << "  final LCD=[" << g_lastLcd << "]  => "
	          << (fSwitched ? "Perf (fix works)" : "Prog (fix failed)") << std::endl;

	std::cout << "done" << std::endl;
	return 0;
}
