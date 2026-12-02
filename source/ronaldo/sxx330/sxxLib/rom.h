#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "types.h"
#include "patch.h"

namespace sxxLib
{
	class Rom
	{
	public:
		static constexpr size_t RomSize = 512 * 1024;

		Rom() = default;
		explicit Rom(const std::string& _filename);
		explicit Rom(const std::vector<uint8_t>& _data, const std::string& _name);

		const std::vector<uint8_t>& getData() const { return m_data; }
		const std::string& getName() const { return m_name; }

		bool isValid() const;

		DeviceType getDeviceType() const { return m_deviceType; }

		const std::vector<Patch>& getFactoryPatches() const { return m_factoryPatches; }

	private:
		std::string m_name;
		std::vector<uint8_t> m_data;
		std::vector<Patch> m_factoryPatches;
		DeviceType m_deviceType = DeviceType::Invalid;

		// Identify the firmware from its banner string, see rom.cpp.
		static DeviceType detectDeviceType(const std::vector<uint8_t>& _data);

		// Offset of the firmware's factory patch table, found by its format rather than
		// hardcoded - it moves between firmware revisions. m_data.size() if not found.
		std::size_t findFactoryPatchTable(std::size_t _patchSize) const;

		// Does a well-formed factory patch record start at _offset?
		bool isFactoryPatch(std::size_t _offset, std::size_t _patchSize) const;

		// Read that table until the records run out. _firstPatchNumber is the device's
		// own program number of its first factory preset.
		void parseFactoryPatches(int _firstPatchNumber);
	};
}
