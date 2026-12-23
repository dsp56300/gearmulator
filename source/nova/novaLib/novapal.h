#pragma once

#include <cstdint>

#include "common/device.hpp"

namespace nova
{
	class Hardware;

	class Pal final : public emu::Device
	{
	public:
		Pal(Hardware& _hardware, const uint32_t _baseAddr);
		uint8_t read8(uint32_t _addr) override;
		void write8(uint32_t _addr, uint8_t _val) override;

	private:
		void updateDspReset();
		void setDspReset(bool _reset);

		Hardware& m_hardware;
		uint32_t m_baseAddr;

		uint8_t m_dspResetHi = 0;
		uint8_t m_dspResetLo = 0;

		bool m_dspReset = true;
	};
}
