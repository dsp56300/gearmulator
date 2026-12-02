#include "rom.h"

#include "srv330patch.h"

#include "baseLib/filesystem.h"

#include <string_view>

namespace sxxLib
{
	Rom::Rom(const std::string &_filename)
	{
		baseLib::filesystem::readFile(m_data, _filename);
		m_name = baseLib::filesystem::getFilenameWithoutPath(_filename);
		m_deviceType = detectDeviceType(m_data);

		if (isValid())
		{
			// The factory presets are numbered after the device's user programs, so the
			// first preset is program 100 on the SRV-330 and 200 on the other two.
			parseFactoryPatches(static_cast<int>(srv330::userProgramCount(getDeviceType())));
		}
	}

	Rom::Rom(const std::vector<uint8_t> &_data, const std::string &_name)
	{
		m_data = _data;
		m_name = _name;
		m_deviceType = detectDeviceType(m_data);
	}

	bool Rom::isValid() const { return getDeviceType() != DeviceType::Invalid; }

	DeviceType Rom::detectDeviceType(const std::vector<uint8_t>& _data)
	{
		// Every firmware carries a "<model>\0ver <n.nn>" banner, e.g. "SDE-330\0ver 1.05".
		// Match on that instead of probing fixed offsets: the previous check read
		// _data[0x7d187] == 'R' and misidentified SDE-330 v1.05 as an SRV-330, and its
		// fallback returned Sde for anything, so any file at all counted as valid.
		//
		// The NUL + "ver " suffix is what makes this unambiguous: "SDX-330" also occurs
		// in a credits string ("Enjoy SDX-330 !") inside the SDE-330 firmware.
		const std::string_view data(reinterpret_cast<const char*>(_data.data()), _data.size());

		// spelled out byte by byte: a NUL inside a string literal is easy to get wrong
		static constexpr char suffixChars[] = { '\0', 'v', 'e', 'r', ' ' };
		constexpr std::string_view suffix(suffixChars, sizeof suffixChars);

		auto hasBanner = [&](const std::string_view _model)
		{
			for (auto p = data.find(_model); p != std::string_view::npos; p = data.find(_model, p + 1))
			{
				if (data.compare(p + _model.size(), suffix.size(), suffix) == 0)
					return true;
			}
			return false;
		};

		if (hasBanner("SRV-330"))	return DeviceType::Srv;
		if (hasBanner("SDE-330"))	return DeviceType::Sde;
		if (hasBanner("SDX-330"))	return DeviceType::Sdx;

		return DeviceType::Invalid;
	}

	std::size_t Rom::findFactoryPatchTable(const std::size_t _patchSize) const
	{
		// The table's address is firmware-revision specific - the SDE-330 keeps it at
		// 0x40FB0 in v1.0.3 and at 0x411C0 in v1.0.5 and v1.07 - and a hardcoded offset
		// does not fail loudly on the version it was not written for: the plugin hands
		// the firmware garbage patches, which show up as a mangled name on the LCD and
		// a CSP full of nonsense. Find the table by the format instead, which every
		// revision of every model shares: 17 bytes of printable name, a zero, the
		// algorithm number, a zero, then the parameter slots.
		constexpr std::size_t kValidationRun = 8;	// consecutive records that must match

		for (std::size_t offset = 0; offset + _patchSize * kValidationRun <= m_data.size(); ++offset)
		{
			std::size_t i = 0;
			for (; i < kValidationRun; ++i)
			{
				if (!isFactoryPatch(offset + i * _patchSize, _patchSize))
					break;
			}
			if (i == kValidationRun)
				return offset;
		}

		return m_data.size();
	}

	bool Rom::isFactoryPatch(const std::size_t _offset, const std::size_t _patchSize) const
	{
		if (_offset + _patchSize > m_data.size())
			return false;

		const auto* p = m_data.data() + _offset;

		if (p[srv330::kRomNameSize] || p[srv330::kRomHeaderSize - 1])	// both reserved bytes
			return false;
		if (p[srv330::kRomAlgorithmByte] >= static_cast<uint8_t>(srv330::Algorithm::Count))
			return false;
		if (p[0] < 0x20 || p[0] > 0x7e)			// a patch always has a name
			return false;

		for (std::size_t i = 1; i < srv330::kRomNameSize; ++i)
		{
			if (p[i] && (p[i] < 0x20 || p[i] > 0x7e))
				return false;
		}
		return true;
	}

	void Rom::parseFactoryPatches(const int _firstPatchNumber)
	{
		const auto patchSize = srv330::romPatchSize(getDeviceType());
		const auto startPtr = findFactoryPatchTable(patchSize);

		// Stop at the first invalid record. Table lengths vary by device.
		for (std::size_t i = 0; ; i++)
		{
			const auto patchOffset = startPtr + i * patchSize;
			if (!isFactoryPatch(patchOffset, patchSize))
				break;

			Patch p;
			p.m_deviceType = getDeviceType();
			p.m_patchNumber = _firstPatchNumber + static_cast<int>(i);
			p.m_rawData.insert(p.m_rawData.end(), m_data.begin() + patchOffset, m_data.begin() + patchOffset + patchSize);
			p.m_name = std::string(p.m_rawData.begin(), p.m_rawData.begin() + srv330::kRomNameSize);
			m_factoryPatches.push_back(p);
		}
	}
} // namespace sxxLib
