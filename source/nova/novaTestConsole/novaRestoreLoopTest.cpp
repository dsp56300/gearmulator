// Headless probe for the intermittent "some programs do not load from a saved state" bug.
//
// The failure only shows up on a cold project load in a host, and a single instance restoring on its own
// never reproduces it - so this loads ALL instances CONCURRENTLY, which is what the host actually does.
// Four SN2 instances mean four H8s and thirty-six DSP worker threads booting and restoring at once; that
// contention is the variable a one-at-a-time test misses.
//
// Each round spawns one thread per state file: fresh nova::Device -> boot -> Device::setState -> settle,
// recording every LCD line seen during the restore window. Round 1 doubles as the reference: an instance
// whose final LCD later deviates from its own round-1 result is flagged. Patch names are NOT assumed to be
// unique or meaningful (an unrenamed patch legitimately reads "Uni*Syn"), so the check is self-relative.
//
// usage: novaRestoreLoopTest <rounds> <state1.bin> [state2.bin ...]

#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "novaLib/novadevice.h"
#include "novaLib/novahardware.h"
#include "novaLib/novamiditypes.h"

#include "synthLib/deviceTypes.h"
#include "synthLib/midiTypes.h"

namespace
{
	// Plugin-state layout: [len=8]["DSP56300"][ver][customLen] then chunks. The "MIDI" chunk sits at offset
	// 20; its data (what Device::setState wants) starts at 32.
	std::vector<uint8_t> loadDeviceState(const std::string& _path)
	{
		std::ifstream f(_path, std::ios::binary);
		if(!f)
		{
			std::cout << "cannot open state file: " << _path << '\n';
			return {};
		}
		const std::vector<uint8_t> full((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		if(full.size() < 32 || full[20] != 'M' || full[21] != 'I' || full[22] != 'D' || full[23] != 'I')
		{
			std::cout << "no MIDI chunk at offset 20: " << _path << '\n';
			return {};
		}
		const uint32_t len = full[28] | (full[29] << 8) | (full[30] << 16) | (static_cast<uint32_t>(full[31]) << 24);
		if(full.size() < 32 + len)
		{
			std::cout << "chunk exceeds file: " << _path << '\n';
			return {};
		}
		return {full.begin() + 32, full.begin() + 32 + len};
	}

	// The firmware reports a rejected packet through the LCD message scroller ("Missing data packet" =
	// error code 6). Match loosely so a scrolled/truncated variant still counts.
	bool isErrorText(const std::string& _s)
	{
		return _s.find("issing") != std::string::npos || _s.find("rror") != std::string::npos;
	}

	struct Result
	{
		std::string finalLcd;
		std::set<std::string> lcdLines;
		bool sawError = false;
	};

	Result restoreOnce(const std::vector<uint8_t>& _state, const uint32_t _blockSize)
	{
		Result r;

		// The Hardware constructor blocks until the firmware has booted, so this is a real cold start.
		const std::unique_ptr<nova::Device> devp(new nova::Device({}));
		nova::Device& dev = *devp;
		if(!dev.isValid())
		{
			r.finalLcd = "<device invalid - ROM not found?>";
			r.sawError = true;
			return r;
		}

		// Host block size matters: Hardware::processAudio splits a host block into chunks of at most
		// g_prefillFrames (96), so a small block never exercises the chunking path a real host hits.
		const uint32_t bs = _blockSize;
		std::vector<float> inBuf[4], outBuf[12];
		synthLib::TAudioInputs in{};
		synthLib::TAudioOutputs out{};
		for(int c = 0; c < 4; ++c) { inBuf[c].assign(bs, 0.f); in[c] = inBuf[c].data(); }
		for(int c = 0; c < 12; ++c) { outBuf[c].assign(bs, 0.f); out[c] = outBuf[c].data(); }

		bool capture = false;

		const auto pump = [&](const double _secs)
		{
			const auto blocks = static_cast<uint32_t>(_secs * nova::g_samplerate / bs);
			for(uint32_t i = 0; i < blocks; ++i)
			{
				std::vector<synthLib::SMidiEvent> mi, mo;
				dev.process(in, out, bs, mi, mo);
				for(const auto& e : mo)
				{
					std::string s;
					if(!nova::getLcdText(e.sysex, s))
						continue;
					r.finalLcd = s;
					if(capture)
						r.lcdLines.insert(s);
				}
			}
		};

		pump(10);					// settle to the idle screen
		capture = true;				// only the restore window is of interest
		dev.setState(_state, synthLib::StateTypeGlobal);
		pump(20);					// deferred restore + mode switch (the feed is one dump at a time)

		for(const auto& l : r.lcdLines)
		{
			if(isErrorText(l))
				r.sawError = true;
		}
		return r;
	}
}

int main(int argc, char** argv)
{
	if(argc < 4)
	{
		std::cout << "usage: novaRestoreLoopTest <rounds> <blockSize> <state1.bin> [state2.bin ...]\n";
		return -1;
	}

	const int rounds = std::atoi(argv[1]);
	const auto blockSize = static_cast<uint32_t>(std::atoi(argv[2]));

	std::vector<std::string> names;
	std::vector<std::vector<uint8_t>> states;
	for(int i = 3; i < argc; ++i)
	{
		auto s = loadDeviceState(argv[i]);
		if(s.empty())
			return -1;
		names.emplace_back(argv[i]);
		states.emplace_back(std::move(s));
	}

	const auto count = states.size();
	std::cout << count << " instances loaded concurrently, " << rounds << " rounds, block size "
	          << blockSize << "\n" << std::flush;

	std::vector<std::string> reference(count);
	int deviations = 0;
	int errors = 0;
	std::map<std::string, int> errorCounts;

	for(int round = 0; round < rounds; ++round)
	{
		std::vector<Result> results(count);
		std::vector<std::thread> threads;
		threads.reserve(count);

		// All instances boot and restore at the same time - the whole point of this probe.
		for(size_t i = 0; i < count; ++i)
			threads.emplace_back([&, i] { results[i] = restoreOnce(states[i], blockSize); });

		for(auto& t : threads)
			t.join();

		std::cout << "--- round " << (round + 1) << '/' << rounds << " ---\n";
		for(size_t i = 0; i < count; ++i)
		{
			const auto& r = results[i];

			if(round == 0)
				reference[i] = r.finalLcd;

			const bool deviated = r.finalLcd != reference[i];
			if(deviated)
				++deviations;
			if(r.sawError)
			{
				++errors;
				for(const auto& l : r.lcdLines)
					if(isErrorText(l))
						++errorCounts[l];
			}

			std::cout << "  inst " << i << ' ' << (r.sawError ? "*** FIRMWARE ERROR *** " : "")
			          << (deviated ? "*** DEVIATES FROM ROUND 1 *** " : "")
			          << "LCD [" << r.finalLcd << "]\n";

			if(deviated)
				std::cout << "        round 1 was [" << reference[i] << "]\n";
			if(r.sawError)
				for(const auto& l : r.lcdLines)
					std::cout << "        LCD: [" << l << "]\n";
		}
		std::cout << std::flush;
	}

	std::cout << "\n=== " << errors << " firmware errors, " << deviations << " deviating restores over "
	          << rounds << " rounds x " << count << " instances ===\n";
	for(const auto& [msg, n] : errorCounts)
		std::cout << "  " << n << "x  \"" << msg << "\"\n";
	std::cout << std::flush;

	return (errors || deviations) ? 2 : 0;
}
