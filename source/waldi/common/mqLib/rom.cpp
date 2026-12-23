#include "rom.h"

#include <cstring>

namespace mqLib
{
	static uint16_t readBE16(const uint8_t* _data)
	{
		return (static_cast<uint16_t>(_data[0]) << 8) | _data[1];
	}

	ROM::ROM(const std::string& _filename, const DeviceModel _model) : wLib::ROM(_filename, g_romSize)
	{
		verifyRom(_model);
	}

	ROM::ROM(const std::vector<uint8_t>& _data, const std::string& _name, const DeviceModel _model) : wLib::ROM(_name, g_romSize, _data)
	{
		verifyRom(_model);
	}

	void ROM::verifyRom(const DeviceModel _model)
	{
		if(getData().size() < 12)
			return;

		auto* d = reinterpret_cast<const char*>(getData().data());

		if (_model == DeviceModel::Q)
		{
			// Q ROM: combined image with version string at offset 0, same
			// layout as microQ. Type byte at offset 5 must be $08 (boot).
			const auto* data = getData().data();
			if (data[5] != 0x08)
			{
				clear();
				return;
			}
			// Initial PC from boot ROM header (offset 6-7, big-endian)
			m_initialPC = 0x80000 + ((data[6] << 8) | data[7]);
		}
		else
		{
			// microQ ROM: OS version is right at the start of the ROM, as zero-terminated ASCII
			if(strstr(d, "2.23") != d)
			{
				clear();
				return;
			}
			m_initialPC = 0x80130;
		}
	}
}
