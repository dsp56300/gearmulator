#include <iostream>

#include "synthLib/wavWriter.h"

#include "mqLib/microq.h"
#include "mqLib/mqhardware.h"
#include "mqLib/qpic.h"
#include "mqLib/device.h"
#include "mqLib/mqstate.h"

#include "synthLib/midiToSysex.h"

#include "synthLib/device.h"
#include "synthLib/deviceException.h"

#include "dsp56kEmu/jitunittests.h"
#include "dsp56kBase/threadtools.h"
#include "dsp56kBase/logging.h"

#include <vector>
#include <algorithm>
#include <array>
#include <string>
#include <thread>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <cstdio>
#include <cmath>

#include "synthLib/midiTypes.h"

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

// Waldorf Q performance test. Mirrors mqPerformanceTest: boot the device, enter
// factory demo playback via the front panel and render it to qOutput.wav.
//
// Demo entry (Q User's Manual p24): press Multimode + Peek simultaneously to show
// the demo selection, then Start/Stop to play all demo songs in sequence. The Q
// front panel is driven through the PIC (see mqLib::QPic / QKeyboardButton).

// Audio input test: the host input carries 440 Hz left and 660 Hz right at half the level. Global Mix In routes it
// through the FX DSP without a note, a sound whose noise source is the external input plays sequential notes,
// which alternate between the two voice DSPs, and every note must contain the tones of the selected input side.
// Last, the vocoder analyses the input.
// --ve: every Q of the tests has the voice expansion board, DSPs D and E
static bool g_qVoiceExpansion = false;

static uint32_t qCustomData()
{
	return g_qVoiceExpansion ? 3u : 2u;	// bit 1 = Waldorf Q, bit 0 = voice expansion
}

static int runInputTest()
{
	synthLib::DeviceCreateParams params;
	params.customData = qCustomData();	// Q
	// on the heap, main's frame already holds the devices of the other tests
	const auto device = std::make_unique<mqLib::Device>(params);
	if(!device->isValid())
		return -2;

	constexpr uint32_t blockSize = 64;
	constexpr double sr = 44100.0;
	constexpr double pi = 3.14159265358979323846;
	std::vector<std::vector<float>> inBufs, outBufs;
	synthLib::TAudioInputs ins{};
	synthLib::TAudioOutputs outs{};
	inBufs.resize(std::size(ins), std::vector<float>(blockSize, 0.f));
	outBufs.resize(std::size(outs), std::vector<float>(blockSize, 0.f));
	for(size_t i = 0; i < std::size(ins); ++i)
		ins[i] = inBufs[i].data();
	for(size_t i = 0; i < std::size(outs); ++i)
		outs[i] = outBufs[i].data();

	std::vector<synthLib::SMidiEvent> midiIn, midiOut;
	auto& deviceBase = static_cast<synthLib::Device&>(*device);

	bool inputOn = false;
	uint64_t pos = 0;

	// Goertzel magnitudes of both test tones on both outputs, plus the rms
	struct Measure { double s1[4]{}, s2[4]{}, sum = 0; uint64_t n = 0; };
	constexpr double freqs[2] = {440.0, 660.0};
	Measure m;
	bool measuring = false;

	auto processSeconds = [&](const double _s)
	{
		const auto blocks = static_cast<uint32_t>(_s * sr / blockSize);
		for(uint32_t i = 0; i < blocks; ++i)
		{
			for(uint32_t s = 0; s < blockSize; ++s)
			{
				const auto t = static_cast<double>(pos + s) / sr;
				inBufs[0][s] = inputOn ? static_cast<float>(0.5 * std::sin(2.0 * pi * freqs[0] * t)) : 0.f;
				inBufs[1][s] = inputOn ? static_cast<float>(0.25 * std::sin(2.0 * pi * freqs[1] * t)) : 0.f;
			}
			deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
			midiIn.clear();
			midiOut.clear();
			pos += blockSize;

			if(!measuring)
				continue;

			for(uint32_t s = 0; s < blockSize; ++s)
			{
				for(uint32_t c = 0; c < 2; ++c)
				{
					const double x = outBufs[c][s];
					m.sum += x * x;
					for(uint32_t f = 0; f < 2; ++f)
					{
						const auto k = 2.0 * std::cos(2.0 * pi * freqs[f] / sr);
						auto& s1 = m.s1[c * 2 + f];
						auto& s2 = m.s2[c * 2 + f];
						const auto s0 = x + k * s1 - s2;
						s2 = s1;
						s1 = s0;
					}
				}
			}
			m.n += blockSize;
		}
	};

	// amplitude of a tone relative to a full scale sine
	auto magnitude = [&](const uint32_t _i)
	{
		const auto k = 2.0 * std::cos(2.0 * pi * freqs[_i & 1] / sr);
		const auto p = m.s1[_i] * m.s1[_i] + m.s2[_i] * m.s2[_i] - k * m.s1[_i] * m.s2[_i];
		return 2.0 * std::sqrt(std::max(0.0, p)) / static_cast<double>(m.n);
	};

	struct Tones
	{
		double l440, r440, l660, r660, rms;
		double tone440() const { return std::max(l440, r440); }
		double tone660() const { return std::max(l660, r660); }
	};

	auto measure = [&](const char* _label, const double _seconds)
	{
		m = {};
		measuring = true;
		processSeconds(_seconds);
		measuring = false;
		const Tones t{magnitude(0), magnitude(2), magnitude(1), magnitude(3), std::sqrt(m.sum / static_cast<double>(m.n * 2))};
		printf("%-34s rms %.4f  440 Hz L %.4f R %.4f  660 Hz L %.4f R %.4f\n", _label,
			t.rms, t.l440, t.r440, t.l660, t.r660);
		fflush(stdout);
		return t;
	};

	auto sndp = [&](const uint16_t _idx, const uint8_t _val)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x20, 0x00,
			static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
		midiIn.push_back(e);
		processSeconds(0.05);
	};

	auto noteMeasure = [&](const char* _label)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.a = 0x90; e.b = 60; e.c = 110;
		midiIn.push_back(e);
		processSeconds(0.2);
		const auto res = measure(_label, 0.5);
		e.a = 0x80; e.c = 0;
		midiIn.push_back(e);
		processSeconds(0.8);
		return res;
	};

	printf("settling...\n");
	processSeconds(2.0);
	// sync the State mirror like the plugin does at boot
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x00, 0x20, 0x00, 0xf7};
		midiIn.push_back(e);
	}
	processSeconds(1.0);

	// the external input as the only source, both filters open
	sndp(61, 0);	// O1Level
	sndp(63, 0);	// O2Level
	sndp(65, 0);	// O3Level
	sndp(71, 0);	// RingModLevel
	sndp(67, 127);	// NoiseLevel
	sndp(68, 64);	// NoiseBalance
	sndp(78, 127);	// F1Cutoff
	sndp(98, 127);	// F2Cutoff
	sndp(121, 127);	// AmpVolume
	processSeconds(0.5);

	int failures = 0;
	auto expect = [&](const bool _ok, const char* _what)
	{
		printf("  %s %s\n", _ok ? "[PASS]" : "[FAIL]", _what);
		if(!_ok)
			++failures;
	};
	constexpr double audible = 0.01;
	constexpr double silent = 0.002;

	inputOn = true;
	processSeconds(0.5);
	const auto idle = measure("input, no note", 1.0);
	expect(idle.tone440() < silent && idle.tone660() < silent, "the input is silent without a note");
	auto glbp = [&](const uint8_t _idx, const uint8_t _val)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x24, 0x00, _idx, _val, 0xf7};
		midiIn.push_back(e);
		processSeconds(0.05);
	};

	// Global Mix In sends the input through the FX DSP without a note (spec 2.4.5: 71 Send, 72 Level). The
	// instruments send their FX to the main output, Aux and the sub outputs do not reach it. The FX DSP
	// handles the input like its right-first output pairs, so the left input comes out on the right.
	glbp(72, 127);
	constexpr const char* sends[] = {"Off", "Aux", "FX1", "FX2", "FX3", "FX4", "Main", "Sub1", "Sub2"};
	for(uint8_t send = 0; send < 9; ++send)
	{
		glbp(71, send);
		processSeconds(0.3);
		char label[64];
		snprintf(label, sizeof(label), "Mix In to %s, no note", sends[send]);
		const auto t = measure(label, 0.5);
		const bool toMain = send >= 2 && send <= 6;
		if(toMain)
			expect(t.r440 > audible && t.l660 > audible && t.l440 < audible && t.r660 < audible, "left input on the right output, right input on the left one");
		else
			expect(t.tone440() < silent && t.tone660() < silent, "nothing on the main output");
	}
	glbp(71, 0);
	processSeconds(0.3);

	struct Mode { uint8_t value; const char* name; bool left; bool right; };
	constexpr Mode modes[] = {{3, "Ext L+R", true, true}, {1, "Ext Left", true, false}, {2, "Ext Right", false, true}};

	for(const auto& mode : modes)
	{
		sndp(75, mode.value);	// NoiseModeF1
		sndp(76, mode.value);	// NoiseModeF2
		processSeconds(0.3);

		for(int n = 0; n < 4; ++n)
		{
			char label[64];
			snprintf(label, sizeof(label), "%s note %d", mode.name, n);
			const auto r = noteMeasure(label);
			expect((r.tone440() > audible) == mode.left && (r.tone660() > audible) == mode.right, mode.left && mode.right ? "both tones" : mode.left ? "440 Hz only" : "660 Hz only");
		}
	}

	inputOn = false;
	sndp(75, 3);
	sndp(76, 3);
	const auto quiet = noteMeasure("Ext L+R, input silent, note");
	expect(quiet.tone440() < silent && quiet.tone660() < silent, "a note plays nothing while the input is silent");

	// The vocoder in FX1 analyses the external input and filters the noise of the sound with it: a note is only
	// heard while the input plays
	sndp(75, 0);	// NoiseModeF1: Noise
	sndp(76, 0);	// NoiseModeF2: Noise
	sndp(128, 7);	// FX1Type: Vocoder
	sndp(129, 127);	// FX1Mix
	sndp(130, 25);	// Fx1VocoderBands
	sndp(131, 0);	// Fx1VocoderAnalysisSignal: External
	processSeconds(0.5);
	const auto vocoderQuiet = noteMeasure("Vocoder, input silent, note");
	inputOn = true;
	processSeconds(0.5);
	const auto vocoderOn = noteMeasure("Vocoder, input playing, note");
	expect(vocoderOn.rms > audible && vocoderOn.rms > vocoderQuiet.rms * 4, "the vocoder follows the external input");

	printf("input test: %d failure(s)\n", failures);
	fflush(stdout);
	return failures ? 1 : 0;
}

// Clocked LFO test: a square LFO 1 on the amplifier, clocked at 1/16, has to take one sixteenth note per cycle, both at
// the internal tempo and following MIDI clock. The voice DSPs advance a clocked LFO on every toggle of host flag 0, which
// the MC flips 48 times per quarter note, and the MC patches each voice's LFO code in DSP memory when a note starts.
static int runLfoTest()
{
	synthLib::DeviceCreateParams params;
	params.customData = qCustomData();	// Q
	// on the heap, main's frame already holds the devices of the other tests
	const auto device = std::make_unique<mqLib::Device>(params);
	if(!device->isValid())
		return -2;

	constexpr uint32_t blockSize = 64;
	constexpr double sr = 44100.0;
	std::vector<std::vector<float>> inBufs, outBufs;
	synthLib::TAudioInputs ins{};
	synthLib::TAudioOutputs outs{};
	inBufs.resize(std::size(ins), std::vector<float>(blockSize, 0.f));
	outBufs.resize(std::size(outs), std::vector<float>(blockSize, 0.f));
	for(size_t i = 0; i < std::size(ins); ++i)
		ins[i] = inBufs[i].data();
	for(size_t i = 0; i < std::size(outs); ++i)
		outs[i] = outBufs[i].data();

	std::vector<synthLib::SMidiEvent> midiIn, midiOut;
	auto& deviceBase = static_cast<synthLib::Device&>(*device);

	uint64_t pos = 0;
	double clockBpm = 0.0;
	double nextClock = 0.0;
	std::vector<double> rms;	// per window of 200 samples, about 4.5 ms
	double sum = 0.0;
	uint32_t sumCount = 0;
	bool recording = false;

	auto processSeconds = [&](const double _s)
	{
		const auto blocks = static_cast<uint32_t>(_s * sr / blockSize);
		for(uint32_t i = 0; i < blocks; ++i)
		{
			while(clockBpm > 0.0 && nextClock < static_cast<double>(pos + blockSize))
			{
				synthLib::SMidiEvent e(synthLib::MidiEventSource::Host, synthLib::M_TIMINGCLOCK);
				e.offset = static_cast<uint32_t>(std::max(0.0, nextClock - static_cast<double>(pos)));
				midiIn.push_back(e);
				nextClock += sr * 60.0 / clockBpm / 24.0;
			}
			deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
			midiIn.clear();
			midiOut.clear();
			pos += blockSize;

			if(!recording)
				continue;

			for(uint32_t s = 0; s < blockSize; ++s)
			{
				const double x = outBufs[0][s] + outBufs[1][s];
				sum += x * x;
				if(++sumCount < 200)
					continue;
				rms.push_back(std::sqrt(sum / sumCount));
				sum = 0.0;
				sumCount = 0;
			}
		}
	};

	auto sysex = [&](synthLib::SysexBuffer _data)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
		e.sysex = std::move(_data);
		midiIn.push_back(e);
		processSeconds(0.05);
	};
	auto sndp = [&](const uint16_t _idx, const uint8_t _val)
	{
		sysex({0xf0, 0x3e, 0x0f, 0x7f, 0x20, 0x00, static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7});
	};

	// mean time between two rising edges of the amplitude, through the middle with some hysteresis
	auto lfoPeriod = [&]()
	{
		auto sorted = rms;
		std::sort(sorted.begin(), sorted.end());
		const auto lo = sorted[sorted.size() / 20];
		const auto hi = sorted[sorted.size() * 19 / 20];
		std::vector<size_t> edges;
		bool high = true;
		for(size_t i = 0; i < rms.size(); ++i)
		{
			if(!high && rms[i] > lo + (hi - lo) * 0.6)
			{
				high = true;
				edges.push_back(i);
			}
			else if(high && rms[i] < lo + (hi - lo) * 0.4)
			{
				high = false;
			}
		}
		if(edges.size() < 3)
			return 0.0;
		return static_cast<double>(edges.back() - edges.front()) * 200.0 / static_cast<double>(edges.size() - 1) / sr;
	};

	int failures = 0;

	auto measure = [&](const char* _label, const double _bpm)
	{
		midiIn.push_back(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x90, 69, 110));
		processSeconds(0.5);
		rms.clear();
		recording = true;
		processSeconds(8.0);
		recording = false;
		midiIn.push_back(synthLib::SMidiEvent(synthLib::MidiEventSource::Host, 0x80, 69, 0));
		processSeconds(0.5);

		const auto period = lfoPeriod();
		const auto expected = 15.0 / _bpm;
		const bool ok = std::fabs(period / expected - 1.0) < 0.005;
		printf("  %s %-24s LFO period %.4f s, expected %.4f s\n", ok ? "[PASS]" : "[FAIL]", _label, period, expected);
		fflush(stdout);
		if(!ok)
			++failures;
	};

	printf("settling...\n");
	processSeconds(2.0);
	sysex({0xf0, 0x3e, 0x0f, 0x7f, 0x00, 0x20, 0x00, 0xf7});	// sync the State mirror like the plugin does at boot
	processSeconds(1.0);

	sndp(78, 127);	// F1Cutoff
	sndp(98, 127);	// F2Cutoff
	sndp(121, 127);	// AmpVolume
	sndp(123, 1);	// AmpModSource: LFO 1
	sndp(124, 127);	// AmpModAmount: +63
	sndp(160, 2);	// Lfo1Shape: Square
	sndp(164, 1);	// Lfo1Clocked
	sndp(161, 114);	// Lfo1Speed: 1/16
	sndp(327, 55);	// Tempo: 120
	processSeconds(0.5);

	measure("internal tempo 120", 120.0);

	sysex({0xf0, 0x3e, 0x0f, 0x7f, 0x24, 0x00, 31, 2, 0xf7});	// Clock: Auto, as the controller sends it
	clockBpm = 150.0;
	nextClock = static_cast<double>(pos);
	processSeconds(2.0);
	measure("MIDI clock 150", 150.0);

	printf("lfo test: %d failure(s)\n", failures);
	fflush(stdout);
	return failures ? 1 : 0;
}

static int run(int _argc, char* _argv[])
{
#ifdef _MSC_VER
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
	_CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif

	bool runUnitTests = false;
	bool deviceTest = false;
	bool deviceTestMq = false;
	bool filterTest = false;
	bool panTest = false;
	bool seqTest = false;
	bool flashTest = false;
	bool inputTest = false;
	bool lfoTest = false;

	for(int i = 1; i < _argc; ++i)
	{
		const std::string arg(_argv[i]);
		if(arg == "--unit-tests")
			runUnitTests = true;
		if(arg == "--device-test")
			deviceTest = true;
		if(arg == "--mq")
			deviceTestMq = true;
		if(arg == "--filter-test")
			filterTest = true;
		if(arg == "--pan-test")
			panTest = true;
		if(arg == "--seq-test")
			seqTest = true;
		if(arg == "--flash-test")
			flashTest = true;
		if(arg == "--input-test")
			inputTest = true;
		if(arg == "--lfo-test")
			lfoTest = true;
		if(arg == "--ve")
			g_qVoiceExpansion = true;
	}

	std::cout << "Waldorf Q Performance Test (factory demo playback)" << std::endl;

	if(runUnitTests)
	{
		std::cout << "Running unit tests..." << std::endl;
		try
		{
			dsp56k::JitUnittests tests;
		}
		catch(std::string& _err)
		{
			std::cout << "Unit Test failed: " << _err << std::endl;
			return -1;
		}
		std::cout << "Unit tests passed" << std::endl;
	}

	// route mqLib LOG() to stdout so we can observe the boot timing (handshake vs Port F)
	Logging::setLogFunc([](const std::string& _s){ std::cout << "[LOG] " << _s << std::endl; });

	// Device-level test: construct mqLib::Device for the Q. Unlike the MicroQ-only demo
	// path below, the Device ctor runs the boot loop AND State::createInitState() - the
	// exact path the plugin takes (and where the 3-DSP chain previously deadlocked).
	// If the ctor returns, createInitState completed and the hand-off is sound.
	if(deviceTest && !filterTest)
	{
		std::cout << "Device test: constructing mqLib::Device (" << (deviceTestMq ? "microQ" : "Q")
			<< ") -> boot + createInitState..." << std::endl;

		// watchdog: if the ctor hangs, report it (otherwise the process just blocks)
		std::atomic<bool> done{false};
		std::thread watchdog([&done]
		{
			for(int s = 0; s < 60 && !done.load(); ++s)
				std::this_thread::sleep_for(std::chrono::seconds(1));
			if(!done.load())
				std::cout << "WATCHDOG: Device ctor (createInitState) still running after 60s -> HANG" << std::endl;
		});

		synthLib::DeviceCreateParams params;
		params.customData = deviceTestMq ? 0 : qCustomData();	// bit 1 = Waldorf Q, 0 = microQ
		std::unique_ptr<mqLib::Device> device;
		try
		{
			device = std::make_unique<mqLib::Device>(params);
		}
		catch(...)
		{
			// a joinable thread that goes out of scope terminates the program before the error is reported
			done.store(true);
			watchdog.join();
			throw;
		}

		done.store(true);
		watchdog.join();

		std::cout << "Device created. isValid=" << device->isValid()
			<< " -> boot + createInitState COMPLETED (no deadlock)" << std::endl;
		return device->isValid() ? 0 : -3;
	}

	// Flash store verification (EMU-83): QROM::populateDefaultPatches fills banks A/B/C
	// with 300 records carrying the OS ROM's init sound, crossing a 64KB sector boundary.
	// An empty slot and a populated slot both DISPLAY as the init sound, so the proof is
	// the in-situ overwrite: replace a record's payload with a real factory single and
	// check the firmware serves that. Tested at the region start, at the first record
	// after the sector boundary, and at the last record.
	if(flashTest)
	{
		mqLib::MicroQ mq(mqLib::BootMode::Default, {}, {}, mqLib::DeviceModel::Q, g_qVoiceExpansion);
		if(!mq.isValid())
		{
			std::cout << "Failed to find Q ROM files" << std::endl;
			return -2;
		}
		dsp56k::ThreadTools::setCurrentThreadName("main");

		// ---- factory singles to overwrite with ----
		synthLib::SysexBufferList msgs;
		for(const char* f : {"bank.mid", "os3_bankc.mid", "q_2000.mid"})
		{
			synthLib::MidiToSysex::extractSysexFromFile(msgs, f);
			if(!msgs.empty()) { printf("using %s\n", f); break; }
		}
		std::vector<synthLib::SysexBuffer> singles;
		for(auto& m : msgs)
			if(m.size() == 393 && m[4] == 0x10)
				singles.push_back(m);
		printf("%u single dumps available\n", static_cast<uint32_t>(singles.size()));
		if(singles.size() < 16) { printf("!! need at least 16\n"); return -1; }

		auto pack7 = [](const uint8_t* _src, const size_t _count)
		{
			std::vector<uint8_t> out;
			uint32_t acc = 0; int bits = 0;
			for(size_t i = 0; i < _count; ++i)
			{
				acc = (acc << 7) | (_src[i] & 0x7f); bits += 7;
				while(bits >= 8) { bits -= 8; out.push_back(static_cast<uint8_t>(acc >> bits)); }
			}
			if(bits) out.push_back(static_cast<uint8_t>(acc << (8 - bits)));
			return out;
		};

		// ---- record layout, mirroring QROM::populateDefaultPatches ----
		auto& flash = mq.getHardware()->getUC().getRomRuntimeData();
		constexpr uint32_t regionOffset = 0x40000;
		constexpr uint32_t sectorSize = 0x10000;
		const uint32_t recLen = 6 + static_cast<uint32_t>(pack7(singles[0].data() + 7, 384).size());
		const uint32_t perSector = sectorSize / recLen;
		// slot -> flash offset, mirroring QROM::populateDefaultPatches:
		// A prog p -> home sector record p; B prog p -> home record 100+p while it fits,
		// else journal sector; C prog p -> fourth sector record p
		const uint32_t bInHome = perSector - 100;
		auto offsetA = [&](const uint32_t _p) { return regionOffset + 2 * sectorSize + _p * recLen; };
		auto offsetB = [&](const uint32_t _p) { return _p < bInHome ? regionOffset + 2 * sectorSize + (100 + _p) * recLen : regionOffset + (_p - bInHome) * recLen; };
		auto offsetC = [&](const uint32_t _p) { return regionOffset + 3 * sectorSize + _p * recLen; };
		auto recordOffset = [&](const uint32_t _index)
		{
			// index 0..99 = A, 100..199 = B, 200..299 = C (probe addressing)
			if (_index < 100) return offsetA(_index);
			if (_index < 200) return offsetB(_index - 100);
			return offsetC(_index - 200);
		};
		printf("recLen %u, %u records per sector, boundary record index %u\n", recLen, perSector, perSector);

		// sanity: the populated store is really there
		auto hdr = [&](const uint32_t _index)
		{
			char buf[16];
			snprintf(buf, sizeof(buf), "%02x %02x %02x %02x", flash[recordOffset(_index)], flash[recordOffset(_index)+1], flash[recordOffset(_index)+2], flash[recordOffset(_index)+3]);
			return std::string(buf);
		};
		printf("A001 header: %s   B100 (journal) header: %s\n", hdr(0).c_str(), hdr(199).c_str());
		printf("record %u header (first after boundary, at 0x%x): %02x %02x %02x %02x\n",
			perSector, recordOffset(perSector),
			flash[recordOffset(perSector)], flash[recordOffset(perSector)+1], flash[recordOffset(perSector)+2], flash[recordOffset(perSector)+3]);

		// ---- boot ----
		auto* qpic = mq.getHardware()->getQPic();
		constexpr uint32_t blockSize = 64;
		uint64_t samplePos = 0;
		auto ts = [&]() { return static_cast<double>(samplePos) / 44100.0; };
		auto run = [&](const double _s)
		{
			const auto blocks = static_cast<uint32_t>(_s * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i) { mq.process(blockSize, 0); samplePos += blockSize; }
		};
		auto lcdLine = [&](const int _offset)
		{
			const auto& lcd = qpic->getLcdContent();
			std::string r;
			for(int i = 0; i < 20; ++i) { const char c = lcd[_offset + i]; r += (c >= 32 && c < 127) ? c : ' '; }
			return r;
		};
		while(ts() < 120.0 && !(mq.isBootCompleted() && lcdLine(0).find("Sound:") != std::string::npos))
			{ mq.process(blockSize, 0); samplePos += blockSize; }
		printf("booted at %.2fs, LCD: |%s|%s|\n", ts(), lcdLine(0).c_str(), lcdLine(20).c_str());
		printf("post-boot: A001 %s  B100 %s  C100 %s\n", hdr(0).c_str(), hdr(199).c_str(), hdr(299).c_str());
		run(2.0);

		// enable bank+program reception (virgin global boots with it off, see EMU-83)
		{
			synthLib::SMidiEvent e;
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x24, 0x00, 21, 2, 0xf7};
			mq.sendMidiEvent(e);
			run(1.0);
		}
		auto selectProgram = [&](const uint8_t _bankLsb, const uint8_t _prog)
		{
			synthLib::SMidiEvent cc0; cc0.a = 0xb0; cc0.b = 0;  cc0.c = 0;         mq.sendMidiEvent(cc0);
			synthLib::SMidiEvent cc32; cc32.a = 0xb0; cc32.b = 32; cc32.c = _bankLsb; mq.sendMidiEvent(cc32);
			synthLib::SMidiEvent pc; pc.a = 0xc0; pc.b = _prog; pc.c = 0;          mq.sendMidiEvent(pc);
			run(2.0);
		};

		// ---- verify the populated slots serve records (via overwrite discriminator) ----
		struct Probe { const char* what; uint32_t recIndex; uint8_t bankLsb; uint8_t prog; uint32_t single; };
		const Probe probes[] =
		{
			{ "A001 (home sector start)",   0,   0x40, 0,  10 },
			{ "A051 (mid bank A)",          50,  0x40, 50, 13 },
			{ "B051 (mid bank B, home)",    150, 0x41, 50, 14 },
			{ "B100 (overflow, journal)",   199, 0x41, 99, 11 },
			{ "C051 (mid bank C)",          250, 0x42, 50, 15 },
			{ "C100 (last record)",         299, 0x42, 99, 12 },
		};

		int failures = 0;
		for(const auto& probe : probes)
		{
			// before: populated slot shows the init sound
			selectProgram(probe.bankLsb, probe.prog);
			const auto before = lcdLine(20);

			// overwrite the record payload in place
			const auto packed = pack7(singles[probe.single].data() + 7, 384);
			memcpy(flash.data() + recordOffset(probe.recIndex) + 6, packed.data(), packed.size());

			// select a different program and back, so the edit buffer is reloaded from flash
			selectProgram(0x40, 30);
			selectProgram(probe.bankLsb, probe.prog);

			const auto after = lcdLine(20);
			const auto expected = std::string(reinterpret_cast<const char*>(singles[probe.single].data() + 7 + 364), 16);
			const bool ok = after.find(expected.substr(0, 10)) != std::string::npos;
			if(!ok)
				++failures;
			printf("%s: before |%s| after |%s| expected %s -> %s\n",
				probe.what, before.c_str(), after.c_str(), expected.c_str(), ok ? "OK" : "FAIL");
		}

		printf(failures ? "FLASH TEST FAILED (%d)\n" : "FLASH TEST PASSED\n", failures);
		return failures ? -4 : 0;
	}

	// Step sequencer test: sends PATP pattern edits (what the editor's step sequencer
	// page emits), reads the pattern back via PATR and runs the sequencer via the
	// front panel Start/Stop to verify it audibly plays the programmed steps.
	if(seqTest)
	{
		synthLib::DeviceCreateParams params;
		params.customData = qCustomData();	// Q
		mqLib::Device device(params);
		if(!device.isValid())
			return -2;

		constexpr uint32_t blockSize = 64;
		std::vector<std::vector<float>> inBufs, outBufs;
		synthLib::TAudioInputs ins{};
		synthLib::TAudioOutputs outs{};
		inBufs.resize(std::size(ins), std::vector<float>(blockSize, 0.f));
		outBufs.resize(std::size(outs), std::vector<float>(blockSize, 0.f));
		for(size_t i = 0; i < std::size(ins); ++i)
			ins[i] = inBufs[i].data();
		for(size_t i = 0; i < std::size(outs); ++i)
			outs[i] = outBufs[i].data();

		std::vector<synthLib::SMidiEvent> midiIn, midiOut;
		auto& deviceBase = static_cast<synthLib::Device&>(device);

		double acc = 0;
		uint64_t accN = 0;
		bool measure = false;
		std::vector<uint8_t> patDump;

		auto processSeconds = [&](const double _s)
		{
			const auto blocks = static_cast<uint32_t>(_s * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear();
				for(const auto& e : midiOut)
				{
					if(e.sysex.size() > 8 && e.sysex[4] == 0x13)
						patDump.assign(e.sysex.begin(), e.sysex.end());
				}
				midiOut.clear();
				if(measure)
				{
					for(uint32_t s = 0; s < blockSize; ++s)
					{
						acc += static_cast<double>(outBufs[0][s]) * outBufs[0][s];
						acc += static_cast<double>(outBufs[1][s]) * outBufs[1][s];
					}
					accN += blockSize * 2;
				}
			}
		};

		auto patp = [&](const uint16_t _idx, const uint8_t _val)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x23, 0x00,
				static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
			midiIn.push_back(e);
		};

		printf("settling...\n");
		fflush(stdout);
		processSeconds(2.0);

		// pattern length 8, steps 1-4 = C2 / C3 / D#3 / G3
		patp(1, 7);
		patp(32, 48); patp(25, 120);
		patp(48, 60); patp(41, 110);
		patp(64, 63); patp(57, 110);
		patp(80, 67); patp(73, 110);
		processSeconds(0.5);

		// which location byte does the firmware accept for pattern parameter changes?
		// try a distinctive PatLength per candidate and read back after each
		auto patpLL = [&](const uint8_t _ll, const uint16_t _idx, const uint8_t _val)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x23, _ll,
				static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
			midiIn.push_back(e);
		};
		const uint8_t candidates[] = { 0x00, 0x20, 0x30, 0x40, 0x7f };
		for(size_t c = 0; c < std::size(candidates); ++c)
		{
			patDump.clear();
			patpLL(candidates[c], 1, static_cast<uint8_t>(2 + c));	// PatLength = 3..7 steps
			processSeconds(0.4);
			synthLib::SMidiEvent r(synthLib::MidiEventSource::Editor);
			r.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x03, 0x20, 0x00, 0xf7};
			midiIn.push_back(r);
			processSeconds(1.5);
			printf("LL=%02x: PatLength readback = %u (sent %u)\n",
				candidates[c], patDump.empty() ? 999 : patDump[7 + 1], 2 + static_cast<uint32_t>(c));
			fflush(stdout);
		}

		// read the pattern edit buffer back
		synthLib::SMidiEvent rq(synthLib::MidiEventSource::Editor);
		rq.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x03, 0x20, 0x00, 0xf7};
		midiIn.push_back(rq);
		processSeconds(2.0);
		if(patDump.empty())
			printf("!! no PATD response received\n");
		else
			printf("PATD received, %u bytes: len=%u step1note1=%u step1vel=%u step2note1=%u\n",
				static_cast<uint32_t>(patDump.size()),
				patDump[7 + 1], patDump[7 + 32], patDump[7 + 25], patDump[7 + 48]);
		fflush(stdout);

		// PATP is ignored - can we write the pattern via a full PATD dump instead?
		if(!patDump.empty())
		{
			auto dump = patDump;
			dump[3] = 0x7f;		// omni device id
			dump[7 + 1] = 7;	// length 8
			dump[7 + 32] = 48; dump[7 + 25] = 120;
			dump[7 + 48] = 60; dump[7 + 41] = 110;
			dump[7 + 64] = 63; dump[7 + 57] = 110;
			dump[7 + 80] = 67; dump[7 + 73] = 110;
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex.assign(dump.begin(), dump.end());
			midiIn.push_back(e);
			processSeconds(1.0);

			patDump.clear();
			synthLib::SMidiEvent r(synthLib::MidiEventSource::Editor);
			r.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x03, 0x20, 0x00, 0xf7};
			midiIn.push_back(r);
			processSeconds(1.5);
			if(!patDump.empty())
				printf("after PATD write: len=%u step1note1=%u step1vel=%u step2note1=%u\n",
					patDump[7 + 1], patDump[7 + 32], patDump[7 + 25], patDump[7 + 48]);
			fflush(stdout);
		}

		// run the sequencer via the front panel Start/Stop
		auto* qpic = device.getMicroQ().getHardware()->getQPic();
		auto pressStartStop = [&]
		{
			qpic->pressButton(mqLib::QKeyboardButton::StartStop);
			processSeconds(0.5);
			qpic->releaseButton(mqLib::QKeyboardButton::StartStop);
		};
		pressStartStop();
		acc = 0;
		accN = 0;
		measure = true;
		processSeconds(4.0);
		measure = false;
		const auto rms = std::sqrt(acc / static_cast<double>(accN));
		printf("sequencer running rms: %.6f -> %s\n", rms, rms > 1e-4 ? "AUDIBLE" : "SILENT");
		fflush(stdout);
		pressStartStop();
		return 0;
	}

	if(inputTest)
		return runInputTest();

	if(lfoTest)
		return runLfoTest();

	// Device-level pan/FX edit test: sends SNDP parameter edits like the editor does,
	// then plays sequential notes (which alternate between the two voice DSPs) and
	// measures per-note L/R output levels. Repro for "SNDP edits only reach part of
	// the hardware": with both filter pans hard left, alternating notes coming out
	// left/right means one voice DSP still uses stale parameters; after a full dump
	// resend both notes must be left.
	if(panTest)
	{
		synthLib::DeviceCreateParams params;
		params.customData = qCustomData();	// Q
		mqLib::Device device(params);
		if(!device.isValid())
			return -2;

		constexpr uint32_t blockSize = 64;
		std::vector<std::vector<float>> inBufs, outBufs;
		synthLib::TAudioInputs ins{};
		synthLib::TAudioOutputs outs{};
		inBufs.resize(std::size(ins), std::vector<float>(blockSize, 0.f));
		outBufs.resize(std::size(outs), std::vector<float>(blockSize, 0.f));
		for(size_t i = 0; i < std::size(ins); ++i)
			ins[i] = inBufs[i].data();
		for(size_t i = 0; i < std::size(outs); ++i)
			outs[i] = outBufs[i].data();

		std::vector<synthLib::SMidiEvent> midiIn, midiOut;
		auto& deviceBase = static_cast<synthLib::Device&>(device);

		double accL = 0, accR = 0;
		uint64_t accN = 0;
		bool measure = false;

		synthLib::AsyncWriter wavOut("qPanTest.wav", 44100, false);
		std::vector<uint32_t> wavBuf(blockSize * 2);
		uint64_t wavPos = 0;

		auto toTWord = [](const float _f) -> uint32_t
		{
			const auto v = static_cast<int32_t>(std::max(-1.f, std::min(1.f, _f)) * 8388607.f);
			return static_cast<uint32_t>(v) & 0x00ffffff;
		};

		auto processSeconds = [&](const double _s)
		{
			const auto blocks = static_cast<uint32_t>(_s * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear();
				midiOut.clear();
				for(uint32_t s = 0; s < blockSize; ++s)
				{
					wavBuf[(s << 1)    ] = toTWord(outBufs[0][s]);
					wavBuf[(s << 1) + 1] = toTWord(outBufs[1][s]);
				}
				wavOut.append([&wavBuf](std::vector<uint32_t>& _out){ _out.insert(_out.end(), wavBuf.begin(), wavBuf.end()); });
				wavPos += blockSize;
				if(measure)
				{
					for(uint32_t s = 0; s < blockSize; ++s)
					{
						accL += static_cast<double>(outBufs[0][s]) * outBufs[0][s];
						accR += static_cast<double>(outBufs[1][s]) * outBufs[1][s];
					}
					accN += blockSize;
				}
			}
		};
		auto wavTime = [&]{ printf("wav t=%.3f\n", static_cast<double>(wavPos) / 44100.0); };

		auto sndp = [&](const uint16_t _idx, const uint8_t _val)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x20, 0x00,
				static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
			midiIn.push_back(e);
		};
		auto note = [&](const int _n)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = 0x90; e.b = 60; e.c = 110;
			midiIn.push_back(e);
			processSeconds(0.15);	// skip attack
			accL = accR = 0; accN = 0;
			measure = true;
			processSeconds(0.35);
			measure = false;
			e.a = 0x80; e.c = 0;
			midiIn.push_back(e);
			processSeconds(0.6);	// release + settle
			const auto l = std::sqrt(accL / static_cast<double>(accN));
			const auto r = std::sqrt(accR / static_cast<double>(accN));
			printf("note %d: L %.5f  R %.5f  -> %s\n", _n, l, r,
				l > r * 4 ? "LEFT" : (r > l * 4 ? "RIGHT" : "center/mixed"));
		};

		printf("settling...\n");
		processSeconds(2.0);

		// sync the State mirror like the plugin does at boot
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x00, 0x20, 0x00, 0xf7};
			midiIn.push_back(e);
		}
		processSeconds(1.0);

		printf("=== SNDP: both filter pans hard left (93=0, 113=0)\n");
		sndp(93, 0);
		sndp(113, 0);
		processSeconds(1.0);

		for(int n = 0; n < 4; ++n)
			note(n);

		printf("=== full dump resend (filter type change triggers the dump path)\n");
		sndp(77, 1);
		processSeconds(2.5);

		for(int n = 0; n < 4; ++n)
			note(n);

		// FX edit audibility: bypass vs overdrive at full mix/drive must change the
		// note dramatically IF SNDP FX edits are applied by the FX DSP
		printf("=== FX: FX1 bypass, mix 127\n");
		wavTime();
		sndp(128, 0);
		sndp(129, 127);
		processSeconds(1.0);
		for(int n = 0; n < 2; ++n)
			note(n);

		printf("=== FX: FX1 overdrive (type 4), full drive\n");
		wavTime();
		sndp(128, 4);
		for(uint16_t i = 129; i <= 136; ++i)
			sndp(i, 120);
		processSeconds(1.0);
		for(int n = 0; n < 2; ++n)
			note(n);

		// samples the four FX unit input buffers on DSP A (pointers at X:$c..$f,
		// used by the frame loop as jsr-target inputs) while a note plays. Tells
		// whether the FX units receive any input audio at all.
		auto probeA = [&](const char* _label)
		{
			auto& amem = device.getMicroQ().getHardware()->getDSP(0).memory();
			auto rdx = [&](const dsp56k::TWord _a) { return amem.get(dsp56k::MemArea_X, _a); };
			auto rdy = [&](const dsp56k::TWord _a) { return amem.get(dsp56k::MemArea_Y, _a); };
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = 0x90; e.b = 60; e.c = 120;
			midiIn.push_back(e);
			uint32_t peak[4] = {};
			const auto blocks = static_cast<uint32_t>(0.5 * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear(); midiOut.clear();
				for(uint32_t u = 0; u < 4; ++u)
				{
					const auto base = rdx(0xc + u);
					for(uint32_t s = 0; s < 32; ++s)
					{
						const auto v = rdx(base + s);
						const auto av = (v & 0x800000) ? (0x1000000 - v) : v;
						if(av > peak[u])
							peak[u] = av;
					}
				}
			}
			e.a = 0x80; e.c = 0;
			midiIn.push_back(e);
			processSeconds(0.8);
			printf("%s: unit input peaks %06x %06x %06x %06x (ptrs X:$c..$f = %06x %06x %06x %06x, audioFns Y:$7=%06x Y:$f=%06x)\n",
				_label, peak[0], peak[1], peak[2], peak[3], rdx(0xc), rdx(0xd), rdx(0xe), rdx(0xf), rdy(7), rdy(0xf));
		};

		// chorus specifically: measure L/R correlation drop (center pan, wide chorus)
		printf("=== FX: chorus check\n");
		sndp(93, 64);	// pans back to center
		sndp(113, 64);
		sndp(128, 0);	// bypass
		sndp(129, 127);
		processSeconds(1.0);
		auto corrNote = [&](const char* _label)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = 0x90; e.b = 60; e.c = 110;
			midiIn.push_back(e);
			processSeconds(0.2);
			// collect L/R for correlation
			std::vector<float> l, r;
			const auto blocks = static_cast<uint32_t>(0.6 * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear(); midiOut.clear();
				for(uint32_t s = 0; s < blockSize; ++s)
				{
					l.push_back(outBufs[0][s]);
					r.push_back(outBufs[1][s]);
					wavBuf[(s << 1)] = toTWord(outBufs[0][s]);
					wavBuf[(s << 1) + 1] = toTWord(outBufs[1][s]);
				}
				wavOut.append([&wavBuf](std::vector<uint32_t>& _out){ _out.insert(_out.end(), wavBuf.begin(), wavBuf.end()); });
				wavPos += blockSize;
			}
			e.a = 0x80; e.c = 0;
			midiIn.push_back(e);
			processSeconds(0.6);
			double sl = 0, sr = 0, sll = 0, srr = 0, slr = 0;
			const auto n = static_cast<double>(l.size());
			for(size_t i = 0; i < l.size(); ++i)
			{
				sl += l[i]; sr += r[i];
				sll += static_cast<double>(l[i]) * l[i];
				srr += static_cast<double>(r[i]) * r[i];
				slr += static_cast<double>(l[i]) * r[i];
			}
			const auto cov = slr / n - (sl / n) * (sr / n);
			const auto vl = sll / n - (sl / n) * (sl / n);
			const auto vr = srr / n - (sr / n) * (sr / n);
			const auto corr = cov / std::sqrt(std::max(vl * vr, 1e-20));
			printf("%s: L/R correlation %.3f (rmsL %.4f rmsR %.4f)\n", _label, corr, std::sqrt(vl), std::sqrt(vr));
		};
		corrNote("bypass ");
		sndp(128, 1);	// chorus
		sndp(130, 100);	// speed
		sndp(131, 127);	// depth
		processSeconds(1.0);
		corrNote("chorus via edit    ");
		probeA("post-chorus-edit  ");

		// mode toggle via the front panel, like the user does
		auto* qpic = device.getMicroQ().getHardware()->getQPic();
		qpic->pressButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(0.3);
		qpic->releaseButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(2.0);
		qpic->pressButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(0.3);
		qpic->releaseButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(3.0);
		corrNote("chorus after toggle");
		probeA("post-chorus-toggle");
		// FX2 delay tail test - patch independent echo detection
		auto tailNote = [&](const char* _label)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.a = 0x90; e.b = 60; e.c = 120;
			midiIn.push_back(e);
			processSeconds(0.3);
			e.a = 0x80; e.c = 0;
			midiIn.push_back(e);
			double rms[5] = {};
			for(int seg = 0; seg < 5; ++seg)
			{
				accL = accR = 0; accN = 0;
				measure = true;
				processSeconds(0.3);
				measure = false;
				rms[seg] = std::sqrt((accL + accR) / static_cast<double>(accN * 2));
				processSeconds(0.3);
			}
			printf("%s tail rms: %.5f %.5f %.5f %.5f %.5f\n", _label, rms[0], rms[1], rms[2], rms[3], rms[4]);
		};
		printf("=== FX2 delay tail test\n");
		sndp(144, 0);
		processSeconds(0.5);
		tailNote("fx2 bypass");
		sndp(144, 7);
		sndp(145, 127);
		sndp(146, 100);
		sndp(147, 110);
		processSeconds(0.8);
		tailNote("fx2 delay ");
		probeA("post-delay-edit ");

		// same config applied via the user's working gesture: multi and back. The edit
		// buffer keeps the SNDP values, the firmware reconfigures the FX DSP on the mode
		// change. If echoes appear here but not above, the single-edit path is broken at
		// device level and the offline environment is a valid repro.
		printf("=== FX2 delay tail after mode toggle\n");
		qpic->pressButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(0.3);
		qpic->releaseButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(2.0);
		qpic->pressButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(0.3);
		qpic->releaseButton(mqLib::QKeyboardButton::Multimode);
		processSeconds(3.0);
		tailNote("fx2 delay toggled");
		probeA("post-delay-toggle");

		// full single dump re-send: this is what the plugin does around a UI mode
		// toggle. The SNDP edits above are already in the edit buffer/mirror, so
		// request the dump and send it straight back. If the echoes appear here,
		// dumps apply the FX config while single parameter edits do not.
		printf("=== FX2 delay tail after full dump re-send\n");
		{
			synthLib::SMidiEvent rq(synthLib::MidiEventSource::Editor);
			rq.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x00, 0x20, 0x00, 0xf7};
			midiIn.push_back(rq);
			std::vector<uint8_t> singleDump;
			for(uint32_t i = 0; i < 2000 && singleDump.empty(); ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear();
				for(const auto& e : midiOut)
				{
					if(e.sysex.size() > 8 && e.sysex[4] == 0x10)
						singleDump.assign(e.sysex.begin(), e.sysex.end());
				}
				midiOut.clear();
			}
			if(singleDump.empty())
				printf("!! no single dump received\n");
			else
			{
				printf("received single dump, %u bytes, fx2 bytes: %02x %02x %02x %02x, resending\n",
					static_cast<uint32_t>(singleDump.size()),
					singleDump[7 + 144], singleDump[7 + 145], singleDump[7 + 146], singleDump[7 + 147]);
				synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
				e.sysex.assign(singleDump.begin(), singleDump.end());
				midiIn.push_back(e);
				processSeconds(1.5);
				tailNote("fx2 delay dumped ");
			}
		}

		return 0;
	}

	// Device-level filter-type test: constructs mqLib::Device (the full plugin stack
	// below JUCE: State mirror + firmware) and sends SNDP filter type changes the way
	// the editor does. Verifies that the State rewrite (SNDP -> CC#68/#79, see
	// State::forwardFilterTypeChangeAsCC) makes the FIRMWARE apply absolute values, by
	// reading the firmware's edit buffer in UC RAM after each change.
	if(filterTest && deviceTest)
	{
		synthLib::DeviceCreateParams params;
		params.customData = qCustomData();	// Q
		mqLib::Device device(params);
		if(!device.isValid())
			return -2;

		auto& mq = device.getMicroQ();
		const auto& mem = mq.getHardware()->getUC().getMemory();
		auto rd32 = [&](const uint32_t _a) -> uint32_t { return (static_cast<uint32_t>(mem[_a]) << 24) | (static_cast<uint32_t>(mem[_a+1]) << 16) | (static_cast<uint32_t>(mem[_a+2]) << 8) | mem[_a+3]; };
		auto editBufByte = [&](const uint32_t _idx) -> uint8_t
		{
			const auto ptr = rd32(0x1321c);
			return ptr < 0x40000 ? mem[ptr + _idx] : 0xff;
		};

		constexpr uint32_t blockSize = 64;
		std::vector<std::vector<float>> inBufs, outBufs;
		synthLib::TAudioInputs ins{};
		synthLib::TAudioOutputs outs{};
		inBufs.resize(std::size(ins), std::vector<float>(blockSize, 0.f));
		outBufs.resize(std::size(outs), std::vector<float>(blockSize, 0.f));
		for(size_t i = 0; i < std::size(ins); ++i)
			ins[i] = inBufs[i].data();
		for(size_t i = 0; i < std::size(outs); ++i)
			outs[i] = outBufs[i].data();

		std::vector<synthLib::SMidiEvent> midiIn, midiOut;

		auto& deviceBase = static_cast<synthLib::Device&>(device);

		auto processSeconds = [&](const double _s)
		{
			const auto blocks = static_cast<uint32_t>(_s * 44100.0 / blockSize);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				deviceBase.process(ins, outs, blockSize, midiIn, midiOut);
				midiIn.clear();
				midiOut.clear();
			}
		};

		auto sndp = [&](const uint16_t _idx, const uint8_t _val)
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x20, 0x00,
				static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
			midiIn.push_back(e);
		};

		printf("device ready, settling...\n");
		processSeconds(2.0);

		// sync the State mirror like the plugin's controller does at boot: request the
		// edit buffer single so the mirror holds a valid dump to resend later
		{
			synthLib::SMidiEvent e(synthLib::MidiEventSource::Editor);
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x00, 0x20, 0x00, 0xf7};
			midiIn.push_back(e);
		}
		processSeconds(1.0);

		bool allOk = true;
		auto testType = [&](const uint16_t _idx, const uint8_t _type)
		{
			sndp(_idx, _type);
			processSeconds(1.0);
			auto got = editBufByte(_idx);
			if(got != _type)
			{
				// the firmware may still be applying the dump, give it more time
				processSeconds(1.0);
				got = editBufByte(_idx);
			}
			printf("SNDP F%uType=%2u -> firmware edit buffer byte %u = %2u  %s\n",
				_idx == 77 ? 1 : 2, _type, _idx, got, got == _type ? "OK" : "MISMATCH");
			if(got != _type)
				allOk = false;
		};
		for(const uint8_t type : {3, 11, 1, 9, 0})
			testType(77, type);
		for(const uint8_t type : {10, 2})
			testType(97, type);

		printf(allOk ? "ALL OK\n" : "FAILURES\n");
		return allOk ? 0 : -3;
	}

	// Filter-type test: boots the Q, sends SNDP filter type changes like the editor
	// does and verifies against the firmware's own edit buffer in UC RAM (per-part
	// sound pointer table at $1321C), then records one note per filter setting to
	// qFilterTest.wav so the audible filter character can be checked.
	if(filterTest)
	{
		mqLib::MicroQ mq(mqLib::BootMode::Default, {}, {}, mqLib::DeviceModel::Q, g_qVoiceExpansion);
		if(!mq.isValid())
			return -2;

		dsp56k::ThreadTools::setCurrentThreadName("main");

		auto* hw = mq.getHardware();
		auto* qpic = hw->getQPic();
		const auto& mem = hw->getUC().getMemory();

		auto rd32 = [&](const uint32_t _a) -> uint32_t { return (static_cast<uint32_t>(mem[_a]) << 24) | (static_cast<uint32_t>(mem[_a+1]) << 16) | (static_cast<uint32_t>(mem[_a+2]) << 8) | mem[_a+3]; };

		synthLib::AsyncWriter writer("qFilterTest.wav", 44100, false);
		constexpr uint32_t blockSize = 64;
		std::vector<dsp56k::TWord> stereoBuf(blockSize * 2);
		uint64_t samplePos = 0;
		auto ts = [&]() -> double { return static_cast<double>(samplePos) / 44100.0; };

		auto lcdLine = [&](const int _offset)
		{
			const auto& lcd = qpic->getLcdContent();
			std::string s;
			for(int i = 0; i < 20; ++i)
			{
				const char c = lcd[_offset + i];
				s += (c >= 32 && c < 127) ? c : ' ';
			}
			return s;
		};

		auto sndp = [&](const uint16_t _idx, const uint8_t _val)
		{
			synthLib::SMidiEvent e;
			e.sysex = {0xf0, 0x3e, 0x0f, 0x7f, 0x20, 0x00,
				static_cast<uint8_t>((_idx >> 7) & 0x7f), static_cast<uint8_t>(_idx & 0x7f), _val, 0xf7};
			mq.sendMidiEvent(e);
		};
		auto noteOn = [&](const uint8_t _n){ synthLib::SMidiEvent e; e.a=0x90; e.b=_n; e.c=110; mq.sendMidiEvent(e); };
		auto noteOff = [&](const uint8_t _n){ synthLib::SMidiEvent e; e.a=0x80; e.b=_n; e.c=0; mq.sendMidiEvent(e); };

		auto editBufByte = [&](const uint32_t _idx) -> uint8_t
		{
			const auto ptr = rd32(0x1321c);	// part 0 sound edit buffer
			if(ptr < 0x40000)
				return mem[ptr + _idx];
			return 0xff;
		};

		struct Ev { double t; std::function<void()> f; };
		std::vector<Ev> script;
		double t0 = -1.0;

		std::vector<uint8_t> bufSnapshot;
		auto snapshot = [&]
		{
			std::vector<uint8_t> b(280);
			const auto ptr = rd32(0x1321c);
			for(uint32_t i = 0; i < b.size(); ++i)
				b[i] = mem[ptr + i];
			return b;
		};
		auto diffPrint = [&](const char* _what)
		{
			const auto now = snapshot();
			printf("%9.4f diff after %s (ptr=%08x):", ts(), _what, rd32(0x1321c));
			for(uint32_t i = 0; i < now.size(); ++i)
			{
				if(i < bufSnapshot.size() && now[i] != bufSnapshot[i])
					printf(" [%u] %u->%u", i, bufSnapshot[i], now[i]);
			}
			printf("\n");
			bufSnapshot = now;
		};

		{
			double t = 0.5;
			script.push_back({t, [&]{ bufSnapshot = snapshot(); printf("%9.4f initial [70..110]:", ts()); for(int i=70;i<=110;++i) printf(" %u", bufSnapshot[i]); printf("\n"); }});
			t += 0.3;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 78=25 (F1Cutoff)\n", ts()); sndp(78, 25); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 78=25"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 77=3 (F1Type=24dB BP)\n", ts()); sndp(77, 3); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 77=3"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 77=11 (F1Type=PPG)\n", ts()); sndp(77, 11); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 77=11"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 80=99 (F1Resonance)\n", ts()); sndp(80, 99); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 80=99"); }});
			t += 1.0;
			// FX range (128-159): FX1Type, FX1Mix, FX2Type, FX2Mix
			script.push_back({t, [&]{ printf("%9.4f send SNDP 128=1 (FX1Type=Chorus)\n", ts()); sndp(128, 1); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 128=1"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 128=3 (FX1Type=Phaser)\n", ts()); sndp(128, 3); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 128=3"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 129=99 (FX1Mix)\n", ts()); sndp(129, 99); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 129=99"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 129=20 (FX1Mix down)\n", ts()); sndp(129, 20); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 129=20"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("%9.4f send SNDP 145=88 (FX2Mix)\n", ts()); sndp(145, 88); }});
			script.push_back({t + 0.4, [&]{ diffPrint("SNDP 145=88"); }});
			t += 1.0;
			// CC#68 = Filter 1 Type, CC#79 = Filter 2 Type - absolute?
			auto cc = [&](const uint8_t _cc, const uint8_t _val)
			{
				synthLib::SMidiEvent e;
				e.a = 0xb0; e.b = _cc; e.c = _val;
				mq.sendMidiEvent(e);
			};
			script.push_back({t, [&, cc]{ printf("%9.4f send CC68=3\n", ts()); cc(68, 3); }});
			script.push_back({t + 0.4, [&]{ diffPrint("CC68=3"); }});
			t += 1.0;
			script.push_back({t, [&, cc]{ printf("%9.4f send CC68=11 (PPG)\n", ts()); cc(68, 11); }});
			script.push_back({t + 0.4, [&]{ diffPrint("CC68=11"); }});
			t += 1.0;
			script.push_back({t, [&, cc]{ printf("%9.4f send CC68=1\n", ts()); cc(68, 1); }});
			script.push_back({t + 0.4, [&]{ diffPrint("CC68=1"); }});
			t += 1.0;
			script.push_back({t, [&, cc]{ printf("%9.4f send CC68=127 (clamp or scale?)\n", ts()); cc(68, 127); }});
			script.push_back({t + 0.4, [&]{ diffPrint("CC68=127"); }});
			t += 1.0;
			script.push_back({t, [&, cc]{ printf("%9.4f send CC79=9 (F2 comb+)\n", ts()); cc(79, 9); }});
			script.push_back({t + 0.4, [&]{ diffPrint("CC79=9"); }});
			t += 1.0;
			script.push_back({t, [&]{ printf("=== done\n"); }});
		}

		size_t scriptPos = 0;
		std::cout << "Device booting..." << std::endl;

		while(true)
		{
			if(t0 < 0)
			{
				if(mq.isBootCompleted() && lcdLine(0).find("Sound:") != std::string::npos)
					t0 = ts() + 2.0;
			}
			else
			{
				while(scriptPos < script.size() && ts() >= t0 + script[scriptPos].t)
				{
					script[scriptPos].f();
					++scriptPos;
				}
				if(scriptPos >= script.size())
					break;
			}

			mq.process(blockSize, 0);
			auto& outs = mq.getAudioOutputs();
			for(size_t i = 0; i < blockSize; ++i)
			{
				stereoBuf[(i << 1)    ] = outs[0][i];
				stereoBuf[(i << 1) + 1] = outs[1][i];
			}
			writer.append([&stereoBuf](std::vector<dsp56k::TWord>& _wavOut)
			{
				_wavOut.insert(_wavOut.end(), stereoBuf.begin(), stereoBuf.end());
			});
			samplePos += blockSize;
		}

		std::cout << "filter test finished, audio in qFilterTest.wav" << std::endl;
		return 0;
	}

	std::cout << "Creating Waldorf Q device..." << std::endl;
	mqLib::MicroQ mq(mqLib::BootMode::Default, {}, {}, mqLib::DeviceModel::Q, g_qVoiceExpansion);

	if(!mq.isValid())
	{
		std::cout << "Failed to find Q ROM files. Put boot-102.mid.bin and qos_302.mid.bin next to this program" << std::endl;
		return -2;
	}

	dsp56k::ThreadTools::setCurrentThreadName("main");

	synthLib::AsyncWriter writer("qOutput.wav", 44100, false);

	constexpr uint32_t blockSize = 64;
	std::vector<dsp56k::TWord> stereoBuf(blockSize * 2);

	auto* qpic = mq.getHardware()->getQPic();

	auto lcdLine = [&](int _offset)
	{
		const auto& lcd = qpic->getLcdContent();
		std::string s;
		for(int i = 0; i < 20; ++i)
		{
			const char c = lcd[_offset + i];
			s += (c >= 32 && c < 127) ? c : ' ';
		}
		return s;
	};

	// Demo playback is driven by a small state machine that waits for boot, enters
	// the demo via Multimode+Peek, starts it with Start/Stop, then records.
	enum class Phase { Boot, Settle, Hold, Release, Start, Play };
	Phase phase = Phase::Boot;
	int timer = 0;

	std::array<char, 40> lastLcd{};
	int lcdPrintTimer = -1;
	bool recording = false;
	uint64_t recSamples = 0;

	std::cout << "Device booting..." << std::endl;

	while(true)
	{
		// Log the LCD once it settles after a change (avoids spamming every frame
		// of the scrolling demo-title marquee). Mirrors mqPerformanceTest.
		{
			const auto& lcd = qpic->getLcdContent();
			if(lcd != lastLcd)
			{
				lastLcd = lcd;
				lcdPrintTimer = 5000 / blockSize;
			}
			else if(lcdPrintTimer > 0 && --lcdPrintTimer == 0)
				std::cout << "LCD: |" << lcdLine(0) << "|" << lcdLine(20) << "|" << std::endl;
		}

		switch(phase)
		{
		case Phase::Boot:
			if(mq.isBootCompleted())
			{
				std::cout << "Boot completed" << std::endl;
				phase = Phase::Settle;
			}
			break;
		case Phase::Settle:
			// Wait for the idle Play screen ("Inst:n  Sound:Annn").
			if(lcdLine(0).find("Sound:") != std::string::npos)
			{
				std::cout << "Entering demo: holding Multimode + Peek" << std::endl;
				qpic->pressButton(mqLib::QKeyboardButton::Multimode);
				qpic->pressButton(mqLib::QKeyboardButton::Peek);
				timer = 44100 / blockSize;		// hold ~1s
				phase = Phase::Hold;
			}
			break;
		case Phase::Hold:
			if(--timer <= 0)
			{
				qpic->releaseButton(mqLib::QKeyboardButton::Multimode);
				qpic->releaseButton(mqLib::QKeyboardButton::Peek);
				timer = 44100 / blockSize / 2;	// settle ~0.5s
				phase = Phase::Release;
			}
			break;
		case Phase::Release:
			if(--timer <= 0)
			{
				std::cout << "Pressing Start/Stop to play all demo songs" << std::endl;
				qpic->pressButton(mqLib::QKeyboardButton::StartStop);
				timer = 44100 / blockSize / 4;	// hold ~0.25s
				phase = Phase::Start;
			}
			break;
		case Phase::Start:
			if(--timer <= 0)
			{
				qpic->releaseButton(mqLib::QKeyboardButton::StartStop);
				recording = true;
				std::cout << "Recording demo playback to qOutput.wav" << std::endl;
				phase = Phase::Play;
			}
			break;
		case Phase::Play:
			break;
		}

		mq.process(blockSize, 0);

		if(recording)
		{
			auto& outs = mq.getAudioOutputs();

			for(size_t i = 0; i < blockSize; ++i)
			{
				stereoBuf[(i << 1)    ] = outs[0][i];
				stereoBuf[(i << 1) + 1] = outs[1][i];
			}

			writer.append([&stereoBuf](std::vector<dsp56k::TWord>& _wavOut)
			{
				_wavOut.insert(_wavOut.end(), stereoBuf.begin(), stereoBuf.end());
			});

			recSamples += blockSize;

			if(recSamples % (44100 * 10) < blockSize)
				std::cout << "Demo: " << recSamples / 44100 << "s" << std::endl;

			if(recSamples > 120 * 44100)
			{
				std::cout << "Reached recording limit." << std::endl;
				break;
			}
		}
	}

	std::cout << "Total demo samples: " << recSamples << std::endl;
	return 0;
}

int main(int _argc, char* _argv[])
{
	// a device that cannot boot, for example because of unusable ROM files, says why instead of terminating
	try
	{
		return run(_argc, _argv);
	}
	catch(const synthLib::DeviceException& e)
	{
		std::cout << "Device initialization failed: " << e.what() << std::endl;
		return -2;
	}
}
