#pragma once

#include <string>
#include <vector>

#include "rom.h"

#include "synthLib/device.h"
#include "synthLib/romLoader.h"

namespace jadeLib
{
	// A removable expansion image found on disk, not yet loaded. Scanning is
	// name-only so many multi-megabyte boards can sit in the ROM folder without
	// every device (re)boot or browser scan reading them all.
	struct ExpansionFile
	{
		ExpansionRom::Kind kind = ExpansionRom::Kind::SrJv;
		std::string path;
		std::string name;	// filename without path
	};

	class RomLoader : synthLib::RomLoader
	{
	public:
		// Firmware ROMs (512 KiB .bin images).
		static Rom findROM();
		static std::vector<Rom> findROMs();

		// The three internal PCM chips (wa/wb/wc), identified by the MD5 of their
		// raw dump, then de-scrambled into the EP's 6 MiB logical space. Invalid
		// when any of the three is missing (or present but not a known-good dump).
		static WaveRom findWaveRom();

		// What a device is created with beside the firmware (DeviceCreateParams::extraRoms): the raw dumps of the
		// three wave chips and of the _fitted expansions. They travel with the firmware, so that a device on a
		// DSPBridge server, which has none of them on its disk, gets them, too. A chip that is not found is left out
		static std::vector<synthLib::RomFile> getDeviceRoms(const std::vector<ExpansionFile>& _fitted);

		// The device's side: the wave ROM and the expansions from those files, a file is identified by content
		// (wave chips) or by name (expansions)
		static void loadDeviceRoms(const std::vector<synthLib::RomFile>& _files, WaveRom& _waveRom, std::vector<ExpansionRom>& _expansions);

		// Optional removable wave expansions found in the ROM search paths: an
		// SR-JV80 board (filename contains "sr-jv"/"srjv") or a PCM/SO-PCM data
		// card ("pcm-card"/"pcmcard"/"so-pcm"/"sopcm"). Empty when none present —
		// the base unit has no expansion fitted. Sorted by filename so an index
		// into the SR-JV subset identifies the same board everywhere.
		static std::vector<ExpansionFile> findExpansionFiles();

		// Load + de-scramble one expansion. Invalid (empty) if the file went
		// away or turns out to be one of the internal wave chips.
		static ExpansionRom loadExpansion(const ExpansionFile& _file);

		// Patch banks an expansion carries, read from the block headers with
		// seeks instead of loading the multi-megabyte image. Data cards for the
		// PCM slot (SO-PCM1, some SO-JD80) use the very same card format as an
		// SR-JV board, so they can carry patches too; cards holding only waves
		// report zero. JD-800-format banks (model 0x01) are counted separately
		// because nothing decodes them yet.
		struct CardBanks
		{
			uint32_t jv80Patches = 0;
			uint32_t jd990Patches = 0;
			uint32_t jd800Patches = 0;	// present on some SO-JD80 cards, not decodable yet

			uint32_t decodablePatches() const { return jv80Patches + jd990Patches; }
		};
		static CardBanks probeCardBanks(const ExpansionFile& _file);

		// Wave names, index = a tone's wave number of that source, from the
		// multisample directory the wave ROM itself carries: the internal chips
		// for INT, the fitted card for CARD / EXP. The expansion is read with
		// seeks, not loaded. Empty when the image holds no directory.
		static std::vector<std::string> readWaveNames(const WaveRom& _rom);
		static std::vector<std::string> readWaveNames(const ExpansionFile& _file);

		// Does this board carry BOTH a native JD-990 bank and a JV-80 bank (e.g.
		// SR-JV80-04 Vintage Synth, whose two banks are different patch sets)?
		static bool srjvHasDualBanks(const ExpansionFile& _file);
	};
}
