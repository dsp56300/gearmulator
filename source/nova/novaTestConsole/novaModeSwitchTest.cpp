// BUG-10496 check: a mode key of the editor has to land, and what the editor sends behind it has to wait for the mode.
// Drives a real nova::Device with the editor's front panel frames, each case on a freshly booted device:
//  - a performance loaded from program mode, the PerfMode press and its release in one audio block, as after a stall of
//    the host's audio thread. The firmware never saw such a press: the performance went into a device in program mode
//  - the same load straight after a program-mode state was restored. The restore switched back to program mode
//  - the key of the mode the device is in leaves a menu for the main screen, held or pressed in one block
// And what a restored state has to do with the modes and with what is sent meanwhile:
//  - a state saved in program mode plays on the first MIDI channel, whatever channels its performance uses
//  - an edit made while it is being restored reaches the synth, an answer of the synth is marked as a reply to who asked
//  - an edit the device has not processed yet is part of a saved state
//  - a ROM without factory data plays, in both modes and after a restore
// usage: novaModeSwitchTest [rom image]   without one, the ROM is searched for as the plugin does

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "novaLib/novadevice.h"
#include "novaLib/novamiditypes.h"
#include "novaLib/novarom.h"
#include "novaLib/novaromloader.h"

#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiToSysex.h"

namespace
{
	constexpr uint32_t g_blockSize = 64;

	class Probe
	{
	public:
		explicit Probe(const nova::Rom& _rom)
		{
			synthLib::DeviceCreateParams params;
			params.romData = _rom.data();
			params.romName = _rom.filename();
			m_device.reset(new nova::Device(params));

			for(size_t c = 0; c < m_in.size(); ++c)
				m_in[c] = m_inBuf[c].data();
			for(size_t c = 0; c < m_out.size(); ++c)
				m_out[c] = m_outBuf[c].data();
		}

		nova::Device& device() const { return *m_device; }
		const std::string& lcd() const { return m_lcd; }

		std::vector<synthLib::SMidiEvent> m_dumps;	// what the device sent, but for the front panel
		float m_peak = 0.0f;

		void block(const std::vector<synthLib::SMidiEvent>& _midiIn = {})
		{
			std::vector<synthLib::SMidiEvent> midiOut;
			m_device->process(m_in, m_out, g_blockSize, _midiIn, midiOut);
			for(const auto& e : midiOut)
			{
				if(!nova::getLcdText(e.sysex, m_lcd) && !synthLib::fp::isFrontPanel(e.sysex) && !e.sysex.empty())
					m_dumps.push_back(e);
			}
			for(const auto s : m_outBuf[0])
				m_peak = std::max(m_peak, std::abs(s));
		}

		void run(const double _seconds)
		{
			for(uint32_t i = 0; i < static_cast<uint32_t>(_seconds * nova::g_samplerate / g_blockSize); ++i)
				block();
		}

		static void button(std::vector<synthLib::SMidiEvent>& _dst, const nova::KeyCode _key, const bool _pressed)
		{
			const auto first = _dst.size();
			synthLib::fp::sendButton(_dst, static_cast<uint32_t>(_key), _pressed);
			for(auto i = first; i < _dst.size(); ++i)
				_dst[i].source = synthLib::MidiEventSource::Editor;
		}

		// as the editor presses a key: held for 120 ms
		void key(const nova::KeyCode _key)
		{
			std::vector<synthLib::SMidiEvent> ev;
			button(ev, _key, true);
			block(ev);
			run(0.12);
			ev.clear();
			button(ev, _key, false);
			block(ev);
		}

		// press and release in one block
		void tap(const nova::KeyCode _key)
		{
			std::vector<synthLib::SMidiEvent> ev;
			button(ev, _key, true);
			button(ev, _key, false);
			block(ev);
		}

		static void sysex(std::vector<synthLib::SMidiEvent>& _dst, const std::vector<uint8_t>& _data)
		{
			synthLib::SysexBufferList messages;
			synthLib::MidiToSysex::splitMultipleSysex(messages, synthLib::SysexBuffer(_data.begin(), _data.end()));
			for(auto& m : messages)
			{
				synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
				e.sysex = std::move(m);
				_dst.push_back(std::move(e));
			}
		}

	private:
		std::unique_ptr<nova::Device> m_device;
		std::array<std::array<float, g_blockSize>, std::tuple_size_v<synthLib::TAudioInputs>> m_inBuf{};
		std::array<std::array<float, g_blockSize>, std::tuple_size_v<synthLib::TAudioOutputs>> m_outBuf{};
		synthLib::TAudioInputs m_in{};
		synthLib::TAudioOutputs m_out{};
		std::string m_lcd;
	};

	int g_failed = 0;

	void check(const Probe& _p, const char* _what, const char* _name, const char* _mode)
	{
		const auto& lcd = _p.lcd();
		const bool ok = lcd.find(_name) == 0 && lcd.find(std::string(_mode) + " A000") != std::string::npos;
		g_failed += ok ? 0 : 1;
		std::printf("%s %s: '%s'\n", ok ? "ok  " : "FAIL", _what, lcd.c_str());
	}

	void check(const bool _ok, const char* _what, const double _value)
	{
		g_failed += _ok ? 0 : 1;
		std::printf("%s %s: %g\n", _ok ? "ok  " : "FAIL", _what, _value);
	}

	nova::Rom loadRom(const char* _path)
	{
		if(!_path)
			return nova::RomLoader::findRom();
		std::ifstream f(_path, std::ios::binary);
		std::vector<uint8_t> data{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
		return {std::move(data), _path};
	}
}

int main(const int _argc, char** _argv)
{
	const auto rom = loadRom(_argc > 1 ? _argv[1] : nullptr);

	// Performance Bank B 030 'Con-figed Arps', the reporter's example
	std::vector<uint8_t> perf;
	std::vector<nova::Rom::PresetBank> banks;
	rom.getPresets(banks);
	for(const auto& b : banks)
	{
		if(b.type == nova::Rom::PresetBankType::Performance && b.letter == 'B' && b.presets.size() > 30)
			perf = b.presets[30];
	}
	if(perf.empty())
	{
		std::printf("no ROM with performance B030 found\n");
		return 1;
	}

	const auto boot = [&]
	{
		auto p = std::make_unique<Probe>(rom);
		p->run(3.0);
		return p;
	};

	// what PatchManager::activateArrangement sends behind the mode key: the performance, the programs of its parts
	// and the request that refreshes the editor
	const auto loadPerformance = [&](std::vector<synthLib::SMidiEvent>& _ev)
	{
		Probe::sysex(_ev, perf);
		std::vector<uint8_t> programs;
		rom.appendPerformancePartPrograms(programs, perf.data() + nova::Sysex::PerfDataStart);
		Probe::sysex(_ev, programs);
		Probe::sysex(_ev, {0xf0, 0x00, 0x20, 0x29, 0x01, static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00,
			static_cast<uint8_t>(nova::SysexMessageType::SinglePerformanceRequest), 0xf7});
	};

	{
		const auto p = boot();
		std::vector<synthLib::SMidiEvent> ev;
		Probe::button(ev, nova::KeyCode::KeyPerformance, true);
		Probe::button(ev, nova::KeyCode::KeyPerformance, false);
		loadPerformance(ev);
		p->block(ev);
		p->run(15.0);
		check(*p, "performance loaded, Perf pressed and released in one block", "Con-figed Arps", "Perf");
	}

	{
		const auto p = boot();
		std::vector<uint8_t> state;
		p->device().getState(state, synthLib::StateTypeGlobal);
		// another program first: the device skips a state that it holds already (BUG-10540)
		p->block({synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_PROGRAMCHANGE, 5)});
		p->run(1.0);
		p->device().setState(state, synthLib::StateTypeGlobal);
		std::vector<synthLib::SMidiEvent> ev;
		Probe::button(ev, nova::KeyCode::KeyPerformance, true);
		loadPerformance(ev);
		p->block(ev);
		p->run(0.12);
		ev.clear();
		Probe::button(ev, nova::KeyCode::KeyPerformance, false);
		p->block(ev);
		p->run(15.0);
		check(*p, "performance loaded right after a program-mode state was restored", "Con-figed Arps", "Perf");
	}

	{
		const auto p = boot();
		const auto menu = [&] { p->key(nova::KeyCode::KeyOscMenu); p->run(1.0); };
		menu();
		p->key(nova::KeyCode::KeyProgram);
		p->run(1.5);
		check(*p, "Prog leaves a menu in program mode", "Uni*Syn", "Prog");
		menu();
		p->tap(nova::KeyCode::KeyProgram);
		p->run(1.5);
		check(*p, "Prog pressed and released in one block leaves a menu", "Uni*Syn", "Prog");
		p->tap(nova::KeyCode::KeyPerformance);
		p->run(1.5);
		check(*p, "Perf pressed and released in one block", "SuperPhattie", "Perf");
		menu();
		p->tap(nova::KeyCode::KeyPerformance);
		p->run(1.5);
		check(*p, "Perf pressed and released in one block leaves a menu in performance mode", "SuperPhattie", "Perf");
	}

	{
		// a performance whose parts all listen on channel 10, then program mode
		auto channel10 = perf;
		for(size_t part = 0; part < nova::Sysex::PerfPartCount; ++part)
			channel10[nova::Sysex::PerfDataStart + nova::Sysex::PerfHdrSize + part * nova::Sysex::PerfPartSize + nova::PerfPartOffset::Channel] = 9;

		std::vector<uint8_t> state;
		{
			const auto p = boot();
			// the editor asks for both, so that the device knows its program and the global settings
			const auto request = [&](const nova::SysexMessageType _type)
			{
				std::vector<synthLib::SMidiEvent> ev;
				Probe::sysex(ev, {0xf0, 0x00, 0x20, 0x29, 0x01, static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00, static_cast<uint8_t>(_type), 0xf7});
				p->block(ev);
				p->run(3.0);
			};
			request(nova::SysexMessageType::SingleProgramRequest);
			request(nova::SysexMessageType::GlobalParametersRequest);

			std::vector<synthLib::SMidiEvent> ev;
			Probe::button(ev, nova::KeyCode::KeyPerformance, true);
			Probe::sysex(ev, channel10);
			p->block(ev);
			p->run(8.0);
			p->key(nova::KeyCode::KeyProgram);
			p->run(2.0);
			p->device().getState(state, synthLib::StateTypeGlobal);
		}

		constexpr auto cutoff = static_cast<uint8_t>(nova::MidiController::FilterCutoffFreq);
		constexpr size_t cutoffIndex = nova::Sysex::ProgramDataStart + 211;

		const auto p = boot();
		p->device().setState(state, synthLib::StateTypeGlobal);
		p->run(0.5);
		p->block({synthLib::SMidiEvent(synthLib::MidiEventSource::Editor, synthLib::M_CONTROLCHANGE, cutoff, 101)});
		p->run(15.0);

		p->m_peak = 0.0f;
		p->block({synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_NOTEON, 60, 110)});
		p->run(1.0);
		p->block({synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_NOTEOFF, 60, 0)});
		check(p->m_peak > 0.01f, "a program plays on channel 1 after the restore, its performance uses channel 10. Peak", p->m_peak);

		// The mod wheel is in no dump, so the synth itself has to answer the request
		p->m_dumps.clear();
		std::vector<synthLib::SMidiEvent> ev{synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_CONTROLCHANGE, 1, 1)};
		Probe::sysex(ev, {0xf0, 0x00, 0x20, 0x29, 0x01, static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00,
			static_cast<uint8_t>(nova::SysexMessageType::SingleProgramRequest), 0xf7});
		p->block(ev);
		p->run(3.0);
		int value = -1;
		size_t replies = 0;
		for(const auto& e : p->m_dumps)
		{
			replies += e.replyTo == synthLib::MidiEventSource::Editor;
			if(e.sysex.size() == nova::Sysex::ProgramMainSysexSize)
				value = e.sysex[cutoffIndex];
		}
		check(value == 101, "the synth has the edit made during the restore", value);
		check(replies && replies == p->m_dumps.size(), "all dumps are marked as replies to the editor. Count", static_cast<double>(replies));

		std::vector<uint8_t> pending;
		p->device().getStateWithPendingMidi(pending, synthLib::StateTypeGlobal,
			{synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_CONTROLCHANGE, cutoff, 33)});
		nova::State saved;
		std::vector<synthLib::SMidiEvent> unused;
		saved.setState(unused, pending);
		const auto main = saved.getActiveProgramMain(0);
		value = main.size() > cutoffIndex ? main[cutoffIndex] : -1;
		check(value == 33, "an edit that waits to be processed is saved", value);
	}

	{
		// The OS alone, as an OS update has it: the device starts with default settings and sounds of the OS
		const nova::Rom osOnly(std::vector<uint8_t>(rom.data().begin(), rom.data().begin() + nova::g_flashSize), "OS only");
		check(!osOnly.hasFactoryPresets(), "the OS alone has no factory data", osOnly.hasFactoryPresets());

		const auto peak = [](Probe& _p)
		{
			_p.m_peak = 0.0f;
			_p.block({synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_NOTEON, 60, 110)});
			_p.run(1.0);
			_p.block({synthLib::SMidiEvent(synthLib::MidiEventSource::Host, synthLib::M_NOTEOFF, 60, 0)});
			_p.run(1.0);
			return _p.m_peak;
		};

		std::vector<uint8_t> state;
		const auto start = [&](const char* _what, const char* _mode)
		{
			auto p = std::make_unique<Probe>(osOnly);
			if(!state.empty())
				p->device().setState(state, synthLib::StateTypeGlobal);
			p->run(15.0);
			const auto level = peak(*p);
			std::printf("     '%s'\n", p->lcd().c_str());
			check(level > 0.01f && p->lcd().find(_mode) != std::string::npos, _what, level);
			return p;
		};

		const auto p = start("the OS alone plays in program mode. Peak", "Prog A000");
		p->key(nova::KeyCode::KeyPerformance);
		p->run(2.0);
		std::vector<synthLib::SMidiEvent> ev;
		loadPerformance(ev);
		p->block(ev);
		p->run(10.0);
		const auto level = peak(*p);
		check(level > 0.01f && p->lcd().find("Con-figed Arps") == 0, "and a performance loaded into it. Peak", level);
		p->device().getState(state, synthLib::StateTypeGlobal);
		const auto restored = start("a performance restored into the OS alone plays. Peak", "Perf ");
		restored->key(nova::KeyCode::KeyProgram);
		restored->run(2.0);
		const auto programLevel = peak(*restored);
		std::printf("     '%s'\n", restored->lcd().c_str());
		check(programLevel > 0.01f, "and its program mode. Peak", programLevel);
	}

	std::printf("%s\n", g_failed ? "FAILED" : "PASSED");
	return g_failed ? 2 : 0;
}
