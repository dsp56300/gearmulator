#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

#include "dsp56kEmu/audio.h"

#include "jadeLib/jade.h"
#include "jadeLib/jadetypes.h"
#include "jadeLib/romloader.h"

#include "synthLib/wavWriter.h"

// Render the four built-in demo songs to WAV and report realtime performance.
// JadeTestConsole [secondsPerSong] defaults to 60 seconds per song.

using namespace jadeLib;

namespace
{
	constexpr uint32_t samplerate = 44100;
	constexpr size_t   blocksize  = 128;

	// Firmware UI probes
	constexpr uint16_t kScreenId    = 0x7DB3;	// menu/screen id
	constexpr uint16_t kSongIndex   = 0xF9F0;	// current demo song 0..3
	constexpr uint8_t  kScreenSelect  = 0x51;	// ROM Play select screen
	constexpr uint8_t  kScreenPlaying = 0x52;	// ROM Play playing screen
	constexpr int      kSongCount     = 4;
}

int main(int _argc, char* _argv[])
{
	std::cout << "Jade Test Console\n";

	const double secondsPerSong = _argc > 1 ? std::atof(_argv[1]) : 60.0;

	auto rom = RomLoader::findROM();
	if (!rom.isValid())
	{
		std::cerr << "No valid Jade firmware ROM (512 KiB .bin) found.\n";
		return -1;
	}
	const WaveRom waveRom = RomLoader::findWaveRom();
	if (!waveRom.isValid())
		std::cerr << "Wave ROMs (wa/wb/wc) not found — the demo will be silent.\n";

	std::cout << "ROM: " << rom.getName() << ", booting (headless factory reset)...\n";
	Jade board(rom.getData(), waveRom.getData());
	if (!board.isValid())
	{
		std::cerr << "Device did not initialise (invalid firmware?).\n";
		return -1;
	}

	synthLib::AsyncWriter writer("jade_out.wav", samplerate);

	// Render exactly one block, appending stereo to the WAV. Returns the block's
	// summed squared amplitude so callers can track loudness cheaply.
	auto renderBlock = [&]() -> double
	{
		double sumSq = 0.0;
		writer.append([&](std::vector<dsp56k::TWord>& _dst)
		{
			// (no per-block reserve: an exact-size reserve made every block copy the whole backlog)
			for (size_t i = 0; i < blocksize; ++i)
			{
				const auto s = board.renderSample();
				const float l = s.first / 131072.0f, r = s.second / 131072.0f;
				sumSq += double(l) * l + double(r) * r;
				_dst.push_back(dsp56k::sample2dsp(l));
				_dst.push_back(dsp56k::sample2dsp(r));
			}
		});
		return sumSq;
	};

	auto renderSamples = [&](uint64_t _samples)
	{
		for (uint64_t done = 0; done < _samples; done += blocksize)
			renderBlock();
	};
	auto ms = [&](double _seconds){ return uint64_t(_seconds * samplerate); };

	auto press  = [&](Button b, bool down){ board.setButton(static_cast<uint32_t>(b), down); };
	auto tap    = [&](Button b){ press(b, true); renderSamples(ms(0.1)); press(b, false); renderSamples(ms(0.4)); };
	auto screen = [&]{ return board.sram()[kScreenId]; };
	auto song   = [&]{ return int(board.sram()[kSongIndex]); };

	// Boot settle, then enter ROM Play: EXIT+DOWN chord -> F5 until playing.
	renderSamples(ms(1.5));
	press(Button::Exit, true);        renderSamples(ms(0.1));
	press(Button::CursorDown, true);  renderSamples(ms(0.1));
	press(Button::CursorDown, false); renderSamples(ms(0.3));
	press(Button::Exit, false);       renderSamples(ms(0.4));
	for (int k = 0; k < 5 && screen() != kScreenPlaying; ++k)
		tap(Button::F5);
	if (screen() != kScreenPlaying)
	{
		std::cerr << "Failed to start ROM Play (screen 0x" << std::hex << int(screen())
		          << std::dec << ").\n";
		return -1;
	}
	std::cout << "ROM Play started. Rendering " << kSongCount << " demo songs, "
	          << secondsPerSong << " s each, as fast as possible...\n";

	// Select a specific song from the select screen and start it playing.
	auto playSong = [&](int _target)
	{
		for (int guard = 0; screen() == kScreenPlaying && guard < 4; ++guard)
			tap(Button::Exit);					// stop -> select screen (0x51)
		for (int guard = 0; song() != _target && guard < 8; ++guard)
			tap(Button::CursorDown);			// advance the song number
		for (int guard = 0; screen() != kScreenPlaying && guard < 5; ++guard)
			tap(Button::F5);					// start -> playing screen (0x52)
		return screen() == kScreenPlaying && song() == _target;
	};

	const auto tStart = std::chrono::high_resolution_clock::now();
	uint64_t grandSamples = 0;

	for (int s = 0; s < kSongCount; ++s)
	{
		if (!playSong(s))
		{
			std::cerr << "Song " << s << ": could not select/start (screen 0x" << std::hex
			          << int(screen()) << std::dec << ", song " << song() << ").\n";
			continue;
		}

		const auto t0 = std::chrono::high_resolution_clock::now();
		double sumSq = 0.0;
		uint64_t rendered = 0;
		const uint64_t target = ms(secondsPerSong);
		while (rendered < target)
		{
			sumSq += renderBlock();
			rendered += blocksize;
		}
		const double wall = std::chrono::duration<double>(
			std::chrono::high_resolution_clock::now() - t0).count();

		const double rms = std::sqrt(sumSq / (rendered * 2));
		const double rt  = 100.0 * rendered / (wall * samplerate);
		std::cout << "Song " << s << ": " << (rendered / double(samplerate)) << " s"
		          << ", " << static_cast<int>(rt) << "% realtime"
		          << ", rms " << rms << "\n";
		grandSamples += rendered;
	}

	const double totalWall = std::chrono::duration<double>(
		std::chrono::high_resolution_clock::now() - tStart).count();
	std::cout << "Done. Wrote jade_out.wav ("
	          << (grandSamples / double(samplerate)) << " s audio in "
	          << totalWall << " s wall, "
	          << static_cast<int>(100.0 * grandSamples / (totalWall * samplerate))
	          << "% realtime overall).\n";
	return 0;
}
