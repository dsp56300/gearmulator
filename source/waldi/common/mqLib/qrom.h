#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mqLib
{
	// Helper class to load and combine Waldorf Q boot + OS ROM files
	// into a single 512KB image compatible with the ROM class.
	class QROM
	{
	public:
		static constexpr uint32_t g_romSize = 524288;	// 512KB total, same as microQ

		static constexpr uint32_t g_bootRegionOffset = 0x00000;		// offset within the 512KB image
		static constexpr uint32_t g_bootRegionSize   = 0x10000;	// 64KB: $80000-$8FFFF
		static constexpr uint32_t g_osRegionOffset   = 0x10000;	// offset within the 512KB image
		static constexpr uint32_t g_osRegionSize     = 0x30000;	// 192KB: $90000-$BFFFF
		static constexpr uint32_t g_patchRegionOffset= 0x40000;	// offset within the 512KB image
		static constexpr uint32_t g_patchRegionSize  = 0x40000;	// 256KB: $C0000-$FFFFF

		QROM() = default;

		// Construct from two separate ROM files (boot + OS)
		QROM(const std::string& _bootFile, const std::string& _osFile);

		// Construct from a pre-combined 512KB flash image
		explicit QROM(const std::string& _flashFile);

		// Construct from a pre-combined 512KB flash image in memory, taken as-is. A DSP bridge server has
		// no ROM files of its own, it boots from the image the plugin sends.
		QROM(std::vector<uint8_t> _flashData, const std::string& _name);

		bool isValid() const { return !m_combinedData.empty(); }

		uint32_t getInitialPC() const { return m_initialPC; }
		const std::vector<uint8_t>& getData() const { return m_combinedData; }
		const std::string& getFilename() const { return m_filename; }

		// why the ROM files were refused, for the user to read. Empty if they were not
		const std::string& getError() const { return m_error; }

		static bool isValidBootRom(const std::vector<uint8_t>& _data);
		static bool isValidOsRom(const std::vector<uint8_t>& _data);

		// Locate the init single embedded in the OS ROM (raw 384 byte payload, name at
		// offset 364). Returns the payload offset within _osData or -1 if not found.
		static int32_t findInitSound(const std::vector<uint8_t>& _osData);

	private:
		bool combineRoms(const std::vector<uint8_t>& _bootData, const std::vector<uint8_t>& _osData);
		void populateDefaultPatches(const std::vector<uint8_t>& _osData);

		std::vector<uint8_t> m_combinedData;
		std::string m_filename;
		std::string m_error;
		uint32_t m_initialPC = 0;
	};
}
