#include "qrom.h"

#include <cstring>
#include <cstdio>
#include <cstdlib>

#include "baseLib/filesystem.h"
#include "wLib/wRom.h"
#include "mc68k/logging.h"

namespace mqLib
{
	static constexpr uint8_t g_bootRomType = 0x08;
	static constexpr uint8_t g_osRomType = 0x09;

	static uint16_t readBE16(const uint8_t* _data)
	{
		return (static_cast<uint16_t>(_data[0]) << 8) | _data[1];
	}

	QROM::QROM(const std::string& _bootFile, const std::string& _osFile)
	{
		std::vector<uint8_t> bootData;
		std::vector<uint8_t> osData;

		// Try loading boot file as raw binary first
		if (!baseLib::filesystem::readFile(bootData, _bootFile))
		{
			// Try loading as MIDI
			if (!wLib::ROM::loadFromMidi(bootData, _bootFile))
				return;
		}

		// If the raw file is much larger than expected, it might be a MIDI file that needs parsing
		if (bootData.size() > g_bootRegionSize && !isValidBootRom(bootData))
		{
			std::vector<uint8_t> parsed;
			if (wLib::ROM::loadFromMidi(parsed, _bootFile) && isValidBootRom(parsed))
				bootData = std::move(parsed);
		}

		// Try loading OS file as raw binary first
		if (!baseLib::filesystem::readFile(osData, _osFile))
		{
			if (!wLib::ROM::loadFromMidi(osData, _osFile))
				return;
		}

		if (osData.size() > g_osRegionSize && !isValidOsRom(osData))
		{
			std::vector<uint8_t> parsed;
			if (wLib::ROM::loadFromMidi(parsed, _osFile) && isValidOsRom(parsed))
				osData = std::move(parsed);
		}

		if (!combineRoms(bootData, osData))
			return;

		m_filename = "Q:" + _bootFile + "+" + _osFile;
		MCLOG("Q ROM loaded: boot=" << _bootFile << " os=" << _osFile << " initialPC=" << MCHEXN(m_initialPC, 5));
	}

	QROM::QROM(const std::string& _flashFile)
	{
		std::vector<uint8_t> flashData;
		if (baseLib::filesystem::readFile(flashData, _flashFile))
			*this = QROM(std::move(flashData), "Q:" + _flashFile);
	}

	QROM::QROM(std::vector<uint8_t> _flashData, const std::string& _name)
	{
		if (_flashData.size() != g_romSize)
		{
			MCLOG("Q flash image wrong size: " << _flashData.size() << " (expected " << g_romSize << ")");
			return;
		}

		// Validate boot region
		if (!isValidBootRom(std::vector<uint8_t>(_flashData.begin(), _flashData.begin() + g_bootRegionSize)))
		{
			MCLOG("Q flash boot region validation failed");
			return;
		}

		// A microQ flash image has the same size and the same boot header, only a Q has the header of its OS here
		if (!isValidOsRom(std::vector<uint8_t>(_flashData.begin() + g_osRegionOffset, _flashData.begin() + g_osRegionOffset + g_osRegionSize)))
		{
			MCLOG("Q flash OS region validation failed");
			return;
		}

		m_combinedData = std::move(_flashData);
		m_initialPC = 0x80000 + readBE16(&m_combinedData[6]);
		m_filename = _name;
		MCLOG("Q flash image loaded: " << _name << " initialPC=" << MCHEXN(m_initialPC, 5));
	}

	bool QROM::isValidBootRom(const std::vector<uint8_t>& _data)
	{
		if (_data.size() < 12)
			return false;

		// Check for null-terminated version string in first 5 bytes
		bool hasNull = false;
		for (size_t i = 0; i < 5 && i < _data.size(); ++i)
		{
			if (_data[i] == 0)
			{
				hasNull = true;
				break;
			}
		}
		if (!hasNull)
			return false;

		return _data[5] == g_bootRomType;
	}

	bool QROM::isValidOsRom(const std::vector<uint8_t>& _data)
	{
		if (_data.size() < 12)
			return false;

		bool hasNull = false;
		for (size_t i = 0; i < 5 && i < _data.size(); ++i)
		{
			if (_data[i] == 0)
			{
				hasNull = true;
				break;
			}
		}
		if (!hasNull)
			return false;

		return _data[5] == g_osRomType;
	}

	bool QROM::combineRoms(const std::vector<uint8_t>& _bootData, const std::vector<uint8_t>& _osData)
	{
		if (!isValidBootRom(_bootData))
		{
			MCLOG("Q boot ROM validation failed");
			return false;
		}

		if (!isValidOsRom(_osData))
		{
			MCLOG("Q OS ROM validation failed");
			return false;
		}

		// The OS of the Q+ does not fit the OS region of the Q, and it does not start with the boot ROM of a Q: it
		// shows "Sorry: boot vs. 1C21 or higher required", then calls a boot ROM service that only the boot ROM of
		// the Q+ has, and the device hangs.
		if (_osData.size() > g_osRegionSize)
		{
			const std::string version(reinterpret_cast<const char*>(_osData.data()));	// null terminated, see isValidOsRom
			m_error = "The operating system " + version + " is the one of the Waldorf Q+. It needs the boot ROM of a Q+"
				" (version 1C21 or newer) and does not start with the boot ROM of a Q. Please use the Q operating system"
				" 3.02 (qos_302.mid) together with boot-102.mid.";
			MCLOG(m_error);
			return false;
		}

		// Copy ROM data directly — no header stripping.
		// The version string + $FF padding at the start of each ROM is part of
		// the flash image, identical to how the microQ ROM is loaded.
		m_combinedData.resize(g_romSize, 0xff);

		// Extract initial PC from ROM metadata
		m_initialPC = 0x80000 + readBE16(&_bootData[6]);

		const auto bootSize = std::min(static_cast<uint32_t>(_bootData.size()), g_bootRegionSize);
		memcpy(m_combinedData.data() + g_bootRegionOffset, _bootData.data(), bootSize);

		// Boot+OS firmware (whether .bin or .mid) ships with an unprogrammed
		// serial-number field ($FF) at boot ROM offset $10-$14. Offset $12 doubles
		// as the boot serial check at $80394: while it reads $FFFF the firmware
		// takes the slow first-boot path ($83086 — serial entry + flash init) which
		// never completes under emulation, so the device won't boot from firmware
		// alone (only from a complete flash dump). Write a valid BCD serial so $12
		// != $FFFF and the firmware takes the fast valid-ROM path. A full 512KB
		// flash image loaded via the other ctor keeps its real serial; the guard
		// here only fills an otherwise-blank field.
		if (readBE16(&m_combinedData[g_bootRegionOffset + 0x12]) == 0xffff)
		{
			// BCD, 9 digits, 2 per byte, high nibble first ("133742069").
			static constexpr uint8_t g_defaultSerial[] = { 0x13, 0x37, 0x42, 0x06, 0x90 };
			memcpy(m_combinedData.data() + g_bootRegionOffset + 0x10, g_defaultSerial, sizeof(g_defaultSerial));
		}

		const auto osSize = std::min(static_cast<uint32_t>(_osData.size()), g_osRegionSize);
		memcpy(m_combinedData.data() + g_osRegionOffset, _osData.data(), osSize);

		MCLOG("Q ROM combined: boot=" << _bootData.size() << " bytes, os=" << _osData.size()
			<< " bytes, total=" << m_combinedData.size() << " bytes, initialPC=" << MCHEXN(m_initialPC, 5));


		populateDefaultPatches(_osData);

		return true;
	}
	int32_t QROM::findInitSound(const std::vector<uint8_t>& _osData)
	{
		// the name field of the embedded default sound, padded to the full 16 characters
		static constexpr char g_name[] = "Init Sound V1.3 ";
		constexpr uint32_t nameLen = sizeof(g_name) - 1;
		constexpr uint32_t nameOffset = 364;

		for (uint32_t i = nameOffset; i + nameLen <= _osData.size(); ++i)
		{
			if (memcmp(&_osData[i], g_name, nameLen) != 0)
				continue;

			const auto payload = i - nameOffset;

			// a valid single payload is 7 bit clean
			bool valid = true;
			for (uint32_t j = payload; j < payload + 384; ++j)
			{
				if (_osData[j] & 0x80)
				{
					valid = false;
					break;
				}
			}
			if (valid)
				return static_cast<int32_t>(payload);
		}
		return -1;
	}

	void QROM::populateDefaultPatches(const std::vector<uint8_t>& _osData)
	{
		// A Q booted from the two .mid update files has a completely empty patch region: no
		// sound bank records exist, so anything referencing them - most importantly drum
		// maps, which are just tables of bank/number references - resolves to init sounds.
		// Fill banks A, B and C with records carrying the OS ROM's own init sound. The user
		// sees no difference (empty slots already display as the init sound), but every slot
		// now has a directory entry the firmware indexes at boot, which is what allows
		// writing real sounds into the slots directly later (EMU-83).
		const auto initSound = findInitSound(_osData);
		if (initSound < 0)
		{
			MCLOG("Q init sound not found in OS ROM, leaving patch region empty");
			return;
		}

		// pack the 384 byte payload as the dense MSB-first 7 bit stream the store uses
		std::vector<uint8_t> packed;
		packed.reserve(336);
		uint32_t acc = 0;
		int bits = 0;
		for (uint32_t i = 0; i < 384; ++i)
		{
			acc = (acc << 7) | (_osData[static_cast<uint32_t>(initSound) + i] & 0x7f);
			bits += 7;
			while (bits >= 8)
			{
				bits -= 8;
				packed.push_back(static_cast<uint8_t>(acc >> bits));
			}
		}
		if (bits)
			packed.push_back(static_cast<uint8_t>(acc << (8 - bits)));

		const auto recLen = static_cast<uint32_t>(6 + packed.size());
		constexpr uint32_t sectorSize = 0x10000;	// flash erase granularity; records never cross a sector boundary

		// Layout of the store:
		// - type 0x04 = singles banks A+B; bank A is num 0..99, bank B is num with bit 7
		//   set (0x80|program) - NOT num 100..199
		// - the singles home sector is the third one (0xC0000+0x20000 on the CPU bus) and
		//   carries the $C0CE cookie; all other sectors carry $FADE
		// - 200 singles do not fit one 64KB sector; the overflow lives in the first sector,
		//   which the firmware also uses as its update journal
		// - type 0x05 = singles bank C, num 0..99, home in the fourth sector
		// A sector without a cookie is treated as unknown state and the firmware formats
		// the whole store at boot, erasing everything - the cookies are not optional.
		const auto sector = [&](const uint32_t _idx) { return g_patchRegionOffset + _idx * sectorSize; };

		uint32_t wr = 0;
		auto writeRecord = [&](const uint8_t _type, const uint8_t _num)
		{
			if ((wr % sectorSize) + recLen > sectorSize)
				return false;
			m_combinedData[wr++] = 0xfe;
			m_combinedData[wr++] = 0xff;
			m_combinedData[wr++] = _type;
			m_combinedData[wr++] = _num;
			m_combinedData[wr++] = static_cast<uint8_t>(packed.size() >> 8);
			m_combinedData[wr++] = static_cast<uint8_t>(packed.size() & 0xff);
			memcpy(&m_combinedData[wr], packed.data(), packed.size());
			wr += static_cast<uint32_t>(packed.size());
			return true;
		};

		// a closed sector ends with an $F8-marked terminator record whose length claims
		// the rest of the sector (the trailing cookie bytes included), payload all $FF
		auto closeSector = [&]()
		{
			const auto secEnd = (wr / sectorSize + 1) * sectorSize;
			const auto len = secEnd - (wr + 6);
			m_combinedData[wr++] = 0xf8;
			m_combinedData[wr++] = 0xff;
			m_combinedData[wr++] = 0xff;
			m_combinedData[wr++] = 0xff;
			m_combinedData[wr++] = static_cast<uint8_t>(len >> 8);
			m_combinedData[wr++] = static_cast<uint8_t>(len & 0xff);
			wr = secEnd;
		};

		const auto perSector = sectorSize / recLen;

		// singles home sector: all of bank A, then bank B until the sector is full
		wr = sector(2);
		for (uint8_t i = 0; i < 100; ++i)
			writeRecord(0x04, i);
		const auto bInHome = perSector - 100;
		for (uint8_t i = 0; i < static_cast<uint8_t>(bInHome); ++i)
			writeRecord(0x04, static_cast<uint8_t>(0x80 | i));
		closeSector();

		// bank B overflow goes to the journal sector, which stays open (no terminator):
		// the firmware keeps exactly one open sector as its append target, and a terminator
		// claiming a mostly empty sector stalls the boot-time store scan
		wr = sector(0);
		for (auto i = static_cast<uint8_t>(bInHome); i < 100; ++i)
			writeRecord(0x04, static_cast<uint8_t>(0x80 | i));

		// bank C home sector
		wr = sector(3);
		for (uint8_t i = 0; i < 100; ++i)
			writeRecord(0x05, i);
		closeSector();

		// cookies: $C0CE on the singles home sector, $FADE elsewhere
		for (uint32_t sec = 0; sec < 4; ++sec)
		{
			const bool home = sec == 2;
			m_combinedData[sector(sec) + sectorSize - 2] = home ? 0xc0 : 0xfa;
			m_combinedData[sector(sec) + sectorSize - 1] = home ? 0xce : 0xde;
		}

		MCLOG("Q patch region populated with " << 300 << " default sound records, init sound at OS offset " << MCHEX(static_cast<uint32_t>(initSound)) << ", region end " << MCHEX(wr));
	}

}
