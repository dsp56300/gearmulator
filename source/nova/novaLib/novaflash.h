#pragma once

#include <vector>

#include "novatypes.h"

#include "common/device.hpp"

#include "hardwareLib/atmelFlash.h"

namespace nova
{
	class Flash final : public emu::Device
	{
	public:
		explicit Flash(uint32_t _baseAddr);

		uint8_t read8(uint32_t _addr) override;

		void write8(uint32_t _addr, uint8_t _val) override;

		void setData(const std::vector<uint8_t>& _data);
		const auto& data() const { return m_data; }

	private:
		const uint32_t m_baseAddr;
		std::array<hwLib::AtmelFlash<g_flashSize>, g_flashCount> m_chips;
		std::array<uint8_t, g_flashSize * g_flashCount> m_data;
	};
}
