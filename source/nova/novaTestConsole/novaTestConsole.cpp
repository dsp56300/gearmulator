// Renders the factory demo of whatever ROM is found in the working directory to a wav file and reports
// how fast the machine renders it relative to realtime.
//
// Demo mode is entered from the front panel by holding Global and Find together (OS2 readme), then a
// flashing Part select button starts a demo. The keys are the editor's logical SN2 codes run through
// mapKeyCode, so a Nova II presses its own Globals/Demo keys.
//
// Usage: novaTestConsole [seconds] [output.wav]

#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <string>

#include "dsp56kEmu/types.h"

#include "novaLib/novafrontpanel.h"
#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"

#include "synthLib/consoleTools.h"

namespace
{
	constexpr uint32_t g_blockSize = 64;

	std::string g_lcd;

	void drain(nova::Hardware& _hw)
	{
		std::vector<synthLib::SMidiEvent> events;
		_hw.getMidi().readMidi(events);

		for (const auto& e : events)
		{
			std::string lcd;
			if(!nova::getLcdText(e.sysex, lcd))
				continue;

			if(lcd == g_lcd)
				continue;

			g_lcd = lcd;
			const auto half = lcd.size() >> 1;
			std::cout << "  LCD [" << lcd.substr(0, half) << " / " << lcd.substr(half) << ']' << std::endl;
		}
	}

	void pump(nova::Hardware& _hw, const double _seconds)
	{
		const auto blocks = static_cast<uint32_t>(_seconds * nova::g_samplerate / g_blockSize);
		for(uint32_t i=0; i<blocks; ++i)
		{
			_hw.processAudio(g_blockSize);
			drain(_hw);
		}
	}

	// The firmware only registers a key it sees held across several of its periodic panel scans.
	void tap(nova::Hardware& _hw, const uint8_t _key, const uint8_t _key2 = 0xff)
	{
		_hw.getFrontPanel().setPressed(static_cast<nova::KeyCode>(_key), true);
		if(_key2 != 0xff)
			_hw.getFrontPanel().setPressed(static_cast<nova::KeyCode>(_key2), true);

		pump(_hw, 0.35);

		_hw.getFrontPanel().setPressed(static_cast<nova::KeyCode>(_key), false);
		if(_key2 != 0xff)
			_hw.getFrontPanel().setPressed(static_cast<nova::KeyCode>(_key2), false);

		pump(_hw, 0.35);
	}

	bool inDemoMode()
	{
		return g_lcd.find("DEMO") != std::string::npos || g_lcd.find("Demo") != std::string::npos;
	}
}

int main(int _argc, char** _argv)
{
	const std::unique_ptr<nova::Hardware> hw(new nova::Hardware());

	if(!hw->isValid())
	{
		std::cout << "ROM not found\n";
		return -1;
	}

	// the full load is what the machine has to manage, and it compares with older versions
	hw->setPauseIdleVoiceDsps(false);

	const auto renderSeconds = _argc > 1 ? std::stoul(_argv[1]) : 600;
	const std::string wavName = _argc > 2 ? _argv[2] : "nova_out.wav";

	const auto deviceType = hw->getRom().getDeviceType();
	const auto key = [deviceType](const nova::KeyCode _logical) { return mapKeyCode(deviceType, static_cast<uint8_t>(_logical)); };

	std::cout << "ROM: '" << hw->getRom().getModelString() << "' (" << hw->getRom().filename() << ")\n";

	std::cout << "booting...\n";
	pump(*hw, 10.0);

	// Global + Find held together (OS2 readme) - the same logical keys the editor's Demo button sends, so
	// this exercises the per-device key mapping too.
	std::cout << "entering demo mode...\n";
	tap(*hw, key(nova::KeyGlobal), key(nova::KeyFind));

	if(!inDemoMode())
		std::cout << "WARNING: LCD does not report demo mode, rendering anyway\n";

	std::cout << "starting demo 1...\n";
	tap(*hw, key(nova::KeyPart1));

	synthLib::StereoWavSink wav(wavName, nova::g_samplerate);

	std::array<dsp56k::TWord, g_blockSize> left{};
	std::array<dsp56k::TWord, g_blockSize> right{};

	const uint32_t totalBlocks = static_cast<uint32_t>(renderSeconds) * nova::g_samplerate / g_blockSize;

	std::cout << "rendering " << renderSeconds << " seconds to " << wavName << "..." << std::endl;

	// How much audio the machine renders per second of wall clock. 1.0x is exactly realtime, so the average
	// is the headroom this machine has for the device. Reported once per wall second, with std::endl on
	// purpose: stdout is block buffered the moment it is redirected to a file, and a benchmark whose log
	// comes out empty is worse than no benchmark. The first interval still carries the JIT warm-up.
	using Clock = std::chrono::high_resolution_clock;

	const auto tStart = Clock::now();
	auto tInterval = tStart;
	uint64_t totalSamples = 0;
	uint64_t intervalSamples = 0;

	for(uint32_t b = 0; b < totalBlocks; ++b)
	{
		hw->processAudio(g_blockSize);
		drain(*hw);

		auto& outs = hw->getAudioOutputs();

		// all outputs mixed into one stereo pair
		for(size_t i=0; i<g_blockSize; ++i)
		{
			left[i] = 0;
			right[i] = 0;

			for(size_t o=0; o<outs.size(); o += 2)
			{
				left[i] += outs[o+0][i];
				right[i] += outs[o+1][i];
			}
		}

		wav.write(left.data(), right.data(), g_blockSize);

		totalSamples += g_blockSize;
		intervalSamples += g_blockSize;

		const auto now = Clock::now();
		const std::chrono::duration<double> intervalSecs = now - tInterval;

		if(intervalSecs.count() < 1.0)
			continue;

		const std::chrono::duration<double> totalSecs = now - tStart;

		const auto rtInterval = static_cast<double>(intervalSamples) / (intervalSecs.count() * nova::g_samplerate);
		const auto rtAverage  = static_cast<double>(totalSamples)    / (totalSecs.count()    * nova::g_samplerate);

		std::cout << "  " << (totalSamples / nova::g_samplerate) << "s / " << renderSeconds << "s"
		          << "  realtime " << std::fixed << std::setprecision(2) << rtInterval
		          << "x (avg " << rtAverage << "x)" << std::endl;

		tInterval = now;
		intervalSamples = 0;
	}

	const std::chrono::duration<double> renderSecs = Clock::now() - tStart;

	std::cout << "Done, wrote " << wavName << std::endl;
	std::cout << "Rendered " << (totalSamples / nova::g_samplerate) << "s of audio in "
	          << std::fixed << std::setprecision(1) << renderSecs.count() << "s = "
	          << std::setprecision(2) << (static_cast<double>(totalSamples) / (renderSecs.count() * nova::g_samplerate))
	          << "x realtime" << std::endl;

	return 0;
}
