#pragma once

#include "mqtypes.h"
#include "wLib/wRom.h"

namespace mqLib
{
	class ROM final : public wLib::ROM
	{
	public:
		static constexpr uint32_t g_romSize = 524288;

		ROM() = default;
		explicit ROM(const std::string& _filename, DeviceModel _model = DeviceModel::mQ);
		explicit ROM(const std::vector<uint8_t>& _data, const std::string& _name, DeviceModel _model = DeviceModel::mQ);

		static constexpr uint32_t size() { return g_romSize; }

		uint32_t getSize() const override { return g_romSize; }

		uint32_t getInitialPC() const { return m_initialPC; }

	private:
		void verifyRom(DeviceModel _model);

		uint32_t m_initialPC = 0;
	};
}
