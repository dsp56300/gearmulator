// novaRomBuild - build a complete factory ROM the way the real hardware was flashed: boot an emulated
// device from an OS-update image, play the factory dump .mid files into its MIDI input, and save the flash
// the firmware wrote. Unlike novaRomTool (which splices an OS onto an existing donor flash image) this
// needs no donor: the presets - and the exact flash layout they end up in - come from the firmware itself.
//
// This mirrors the OS2 readme's install procedure: the device needs no special mode for the dumps, only
// memory protect turned off (NRPN 0/1 = 121). nova::Midi paces sysex to the real 31250 baud, so the
// firmware receives the dumps exactly as it would from a sequencer.
//
// The device variant follows the OS image (ROM identity @0x110): an SN2 Rack OS yields a 1.5MB ROM
// (3 flash chips), a Nova II Keyboard OS a 1.0MB one (2 chips).
//
// Known difference to a ROM dumped from hardware: the finished ROM boots into "Perf D127" instead of
// "Prog A000". The mode + slot the firmware boots into come from a flash region that a from-scratch build
// leaves erased (0xFF, which clamps to the last performance slot); it is not written by switching mode or
// program at the end of the build - verified, the flash comes out byte-identical either way.

#include <algorithm>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"
#include "novaLib/novaromloader.h"
#include "novaLib/novatypes.h"

#include "baseLib/filesystem.h"

#include "synthLib/midiToSysex.h"
#include "synthLib/midiTypes.h"

namespace
{
	constexpr uint32_t g_blockSize = 64;
	constexpr double g_midiBytesPerSecond = 3125.0;	// 31250 baud, the rate nova::Midi paces sysex at

	std::string filename(const std::string& _path)
	{
		return baseLib::filesystem::lowercase(baseLib::filesystem::getFilenameWithoutPath(_path));
	}

	// A file argument is used as-is; a directory argument contributes all the .mid/.syx files in it, sorted
	// so a build is reproducible. The OS file is skipped - it is the boot image, not a dump to send.
	void collectDumps(std::vector<std::string>& _dst, const std::string& _arg, const std::string& _osPath)
	{
		if(!baseLib::filesystem::isDirectory(_arg))
		{
			_dst.push_back(_arg);
			return;
		}

		std::vector<std::string> entries;
		baseLib::filesystem::getDirectoryEntries(entries, _arg);
		std::sort(entries.begin(), entries.end());

		for (const auto& e : entries)
		{
			if(!baseLib::filesystem::hasExtension(e, ".mid") && !baseLib::filesystem::hasExtension(e, ".syx"))
				continue;
			if(filename(e) == filename(_osPath))
				continue;
			_dst.push_back(e);
		}
	}

	bool loadOs(std::vector<uint8_t>& _os, const std::string& _path)
	{
		if(baseLib::filesystem::hasExtension(_path, ".mid"))
			return nova::RomLoader::loadFromMidi(_os, _path);
		return baseLib::filesystem::readFile(_os, _path);
	}

	// Drives the emulated device and watches its LCD. The LCD is the only progress/error feedback the
	// firmware gives while receiving a bulk dump ("if the Supernova II did not display a packet error
	// warning while it was receiving data, it is safe to assume that the data is good" - OS2 readme), so
	// every LCD update is inspected and anything that looks like an error is counted and reported.
	class Runner
	{
	public:
		explicit Runner(nova::Hardware& _hw) : m_hw(_hw) {}

		void pump(const double _seconds)
		{
			const auto blocks = static_cast<uint32_t>(_seconds * nova::g_samplerate / g_blockSize);
			for(uint32_t i=0; i<blocks; ++i)
				pumpBlock();
		}

		// Runs until the device has received everything queued, i.e. the paced feed has drained. _timeout
		// bounds a firmware that stops consuming (the H8 would never drain the queue) so a broken run ends
		// with a diagnosis instead of hanging.
		bool pumpUntilSent(const double _timeoutSeconds)
		{
			for(double t=0.0; t<_timeoutSeconds; t+=static_cast<double>(g_blockSize) / nova::g_samplerate)
			{
				if(!m_hw.getMidi().isSendingMidi())
					return true;
				pumpBlock();
			}
			return !m_hw.getMidi().isSendingMidi();
		}

		std::string lcd() const { return lcdString(); }
		uint32_t errorCount() const { return m_errors; }

		// Print every LCD change instead of only errors. Used during boot, where the LCD is the only
		// indication of what the firmware is doing (and where it got stuck if it never reaches idle).
		void setTraceLcd(const bool _trace) { m_traceLcd = _trace; }

		// MIDI only, no audio: safe on a Hardware whose constructor bailed on the boot timeout (its audio
		// pipeline was never set up), and the LCD history of the failed boot is still queued up in there.
		void drainLcd()
		{
			m_events.clear();
			m_hw.getMidi().readMidi(m_events);

			for (const auto& e : m_events)
			{
				// LCD content arrives as a front panel frame (see Hdi08::printLCD)
				std::string s;
				if(!nova::getLcdText(e.sysex, s))
					continue;

				if(s == m_lcd)
					continue;
				m_lcd = s;

				const auto lower = baseLib::filesystem::lowercase(s);
				if(lower.find("error") != std::string::npos || lower.find("missing") != std::string::npos)
				{
					++m_errors;
					std::cout << "  LCD ERROR: " << lcdString() << std::endl;
				}
				else if(m_traceLcd)
				{
					std::cout << "  LCD " << lcdString() << std::endl;
				}
			}
		}

	private:
		void pumpBlock()
		{
			m_hw.processAudio(g_blockSize);
			drainLcd();
		}

		std::string lcdString() const
		{
			const auto half = m_lcd.size() >> 1;
			return '[' + m_lcd.substr(0, half) + " / " + m_lcd.substr(half) + ']';
		}

		nova::Hardware& m_hw;
		std::vector<synthLib::SMidiEvent> m_events;
		std::string m_lcd;
		uint32_t m_errors = 0;
		bool m_traceLcd = false;
	};

	void sendCc(nova::Hardware& _hw, const uint8_t _cc, const uint8_t _value)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor, synthLib::M_CONTROLCHANGE, _cc, _value);
		_hw.getMidi().writeMidi(e);
	}
}

int main(int _argc, char** _argv)
{
	if(_argc < 4)
	{
		std::cout <<
			"novaRomBuild - build a Nova/Supernova ROM by flashing an emulated device\n"
			"Usage: novaRomBuild <os(.mid|.bin)> <output(.bin)> <dumps...>\n"
			"  <os>      OS-update .mid (e.g. s2ros20.mid) or a raw decoded OS .bin - boots the device\n"
			"  <output>  destination ROM file (= the flash content after all dumps were received)\n"
			"  <dumps>   .mid/.syx dump files, and/or directories to take all .mid/.syx files from\n"
			"Example: novaRomBuild s2ros20.mid sn2_os2.bin \"path/to/factory dumps\"\n";
		return 1;
	}

	const std::string osPath = _argv[1];
	const std::string outPath = _argv[2];

	std::vector<std::string> dumps;
	for(int i=3; i<_argc; ++i)
		collectDumps(dumps, _argv[i], osPath);

	if(dumps.empty())
	{
		std::cout << "ERROR: no dump files given\n";
		return 1;
	}

	std::vector<uint8_t> os;
	if(!loadOs(os, osPath))
	{
		std::cout << "ERROR: failed to load OS image '" << osPath << "'\n";
		return 1;
	}

	const nova::Rom osRom(std::vector<uint8_t>(os), osPath);
	const auto deviceType = osRom.getDeviceType();
	if(deviceType != nova::DeviceType::Sn2 && deviceType != nova::DeviceType::Sn2Kbd && deviceType != nova::DeviceType::Nova2)
	{
		std::cout << "ERROR: OS image is not a Supernova II / Nova II OS (identity '" << osRom.getModelString() << "')\n";
		return 1;
	}

	const size_t flashChips = deviceType == nova::DeviceType::Nova2
		? nova::DeviceProps<nova::DeviceType::Nova2>::FlashCount
		: nova::DeviceProps<nova::DeviceType::Sn2>::FlashCount;
	const size_t romSize = static_cast<size_t>(nova::g_flashSize) * flashChips;

	std::cout << "OS      : " << osPath << " (" << os.size() << " bytes)\n";
	std::cout << "Device  : '" << osRom.getModelString() << "' -> " << flashChips << " flash chips = " << romSize << " bytes\n";
	std::cout << "Dumps   : " << dumps.size() << " file(s)\n";
	std::cout << "booting..." << std::endl;

	// On the heap: Hardware embeds the whole 1.5MB flash array, which overflows the default 1MB stack.
	const auto hwp = std::make_unique<nova::Hardware>(os, osPath);
	nova::Hardware& hw = *hwp;

	// The constructor has already run the boot; its LCD history is queued up in the MIDI output.
	Runner runner(hw);
	runner.setTraceLcd(true);
	runner.drainLcd();

	if(!hw.isValid() || !hw.hasBooted())
	{
		std::cout << "ERROR: device did not reach the idle screen from this OS image (LCD trace above)\n";
		return 1;
	}

	runner.pump(3.0);
	runner.setTraceLcd(false);
	std::cout << "booted, LCD " << runner.lcd() << std::endl;

	// Memory protect off - the only prerequisite for loading the factory banks (OS2 readme)
	sendCc(hw, synthLib::MC_NRPNMSB, 0);
	sendCc(hw, synthLib::MC_NRPNLSB, 1);
	sendCc(hw, synthLib::MC_DATAENTRYMSB, static_cast<uint8_t>(nova::PackedNRPN1::MemoryProtectOff));
	runner.pump(0.5);

	for(size_t i=0; i<dumps.size(); ++i)
	{
		const auto& file = dumps[i];

		synthLib::SysexBufferList messages;
		if(!synthLib::MidiToSysex::extractSysexFromFile(messages, file))
		{
			std::cout << "WARNING: no sysex in '" << file << "', skipped\n";
			continue;
		}

		size_t bytes = 0;
		for (auto& m : messages)
		{
			bytes += m.size();
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = std::move(m);

			// Address every dump to the omni device id. The firmware only accepts a dump whose channel byte
			// matches its Global MIDI channel, unless that byte is 0x7F ("accepted on any Global MIDI ch",
			// OS2 readme p.6). The factory program/performance/drum files already use 0x7F, but "arp data.mid"
			// carries a real channel - and a device that just initialised an erased flash does not come up on
			// it, so the whole file is rejected with "Not global MIDI ch." and the ROM ends up without arp
			// patterns. Rewriting the byte makes the build independent of the device's global channel.
			if(nova::Sysex::isNovationHeader(e.sysex.data(), e.sysex.size()) && e.sysex.size() > nova::SysexIndex::Channel)
				e.sysex[nova::SysexIndex::Channel] = static_cast<uint8_t>(nova::SysexByte::DeviceIdOmni);

			hw.getMidi().writeMidi(e);
		}

		const auto seconds = static_cast<double>(bytes) / g_midiBytesPerSecond;
		std::cout << '[' << (i+1) << '/' << dumps.size() << "] " << file << ": " << messages.size()
			<< " messages, " << bytes << " bytes, ~" << static_cast<int>(seconds) << "s device time" << std::endl;

		// Generous timeout: 4x the pure transfer time covers the firmware's own flash-write pauses.
		if(!runner.pumpUntilSent(seconds * 4.0 + 10.0))
		{
			std::cout << "ERROR: device stopped accepting MIDI (LCD " << runner.lcd() << ")\n";
			return 1;
		}
		runner.pump(1.0);	// let the firmware finish writing the last dump before the next file starts
		std::cout << "      done, LCD " << runner.lcd() << '\n';
	}

	runner.pump(2.0);

	const auto& flash = hw.getFlash().data();
	std::vector<uint8_t> out(flash.begin(), flash.begin() + romSize);

	if(!baseLib::filesystem::writeFile(outPath, out))
	{
		std::cout << "ERROR: failed to write '" << outPath << "'\n";
		return 1;
	}
	std::cout << "Wrote " << out.size() << " bytes -> " << outPath << '\n';

	// Verify by reading the result back the way the plugin does: a good ROM identifies as the target device
	// and its factory banks parse out of the flash regions the firmware wrote them to.
	const nova::Rom rom(std::move(out), outPath);
	std::vector<nova::Rom::PresetBank> banks;
	rom.getPresets(banks);

	std::cout << "Result  : model='" << rom.getModelString() << "' factoryPresets=" << (rom.hasFactoryPresets() ? "yes" : "no") << '\n';
	for (const auto& b : banks)
	{
		const char* type = b.type == nova::Rom::PresetBankType::Program ? "Program"
			: b.type == nova::Rom::PresetBankType::Performance ? "Performance" : "DrumMap";
		std::cout << "          " << type << " bank " << b.letter << ": " << b.presets.size() << " presets\n";
	}
	if(runner.errorCount())
		std::cout << "WARNING: the device reported " << runner.errorCount() << " error(s) while receiving - the ROM may be incomplete\n";

	return rom.hasFactoryPresets() && !runner.errorCount() ? 0 : 2;
}
