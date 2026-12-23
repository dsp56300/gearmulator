#include "romloader.h"

#include "baseLib/filesystem.h"

namespace mqLib
{
	ROM RomLoader::findROM()
	{
		// an OS update as MIDI first, then a flash image
		auto rom = findFirstValid<ROM>(".mid", 300 * 1024, 400 * 1024);
		if(rom.isValid())
			return rom;
		return findFirstValid<ROM>(".bin", 512 * 1024, 512 * 1024);
	}

	QROM RomLoader::findQROM()
	{
		// Try loading a pre-combined 512KB flash image first
		const auto flashFiles = findFiles(".bin", 512 * 1024, 512 * 1024);
		for (const auto& flashFile : flashFiles)
		{
			QROM rom(flashFile);
			if (rom.isValid())
				return rom;
		}

		// a combination that was refused for a reason the user should read, returned if nothing else works
		QROM refused;

		// Search for Q boot ROM: .bin files around 49KB
		const auto bootBinFiles = findFiles(".bin", 40 * 1024, 65 * 1024);

		// Search for Q OS ROM: .bin files around 196KB
		const auto osBinFiles = findFiles(".bin", 180 * 1024, 210 * 1024);

		// Try all combinations of boot + OS .bin files
		for (const auto& bootFile : bootBinFiles)
		{
			std::vector<uint8_t> bootData;
			if (!baseLib::filesystem::readFile(bootData, bootFile))
				continue;
			if (!QROM::isValidBootRom(bootData))
				continue;

			for (const auto& osFile : osBinFiles)
			{
				std::vector<uint8_t> osData;
				if (!baseLib::filesystem::readFile(osData, osFile))
					continue;
				if (!QROM::isValidOsRom(osData))
					continue;

				QROM rom(bootFile, osFile);
				if (rom.isValid())
					return rom;
				if (refused.getError().empty())
					refused = std::move(rom);
			}
		}

		// Also try .mid files via MIDI parser
		const auto bootMidiFiles = findFiles(".mid", 50 * 1024, 80 * 1024);
		const auto osMidiFiles = findFiles(".mid", 200 * 1024, 300 * 1024);

		for (const auto& bootFile : bootMidiFiles)
		{
			std::vector<uint8_t> bootData;
			if (!wLib::ROM::loadFromMidi(bootData, bootFile))
				continue;
			if (!QROM::isValidBootRom(bootData))
				continue;

			for (const auto& osFile : osMidiFiles)
			{
				std::vector<uint8_t> osData;
				if (!wLib::ROM::loadFromMidi(osData, osFile))
					continue;
				if (!QROM::isValidOsRom(osData))
					continue;

				// Create combined ROM from the parsed MIDI data
				QROM rom(bootFile, osFile);
				if (rom.isValid())
					return rom;
				if (refused.getError().empty())
					refused = std::move(rom);
			}
		}

		return refused;
	}
}
