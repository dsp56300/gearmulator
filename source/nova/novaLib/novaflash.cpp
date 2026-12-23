#include "novaflash.h"

#include <algorithm>

namespace nova
{
	Flash::Flash(const uint32_t _baseAddr) : m_baseAddr(_baseAddr)
	{
		m_data.fill(0xff);

		for(size_t i=0; i<m_chips.size(); ++i)
			m_chips[i].setBuffer(&m_data[i * g_flashSize]);
	}

	uint8_t Flash::read8(const uint32_t _addr)
	{
		const auto a = _addr - m_baseAddr;
		return m_data[a];
	}

	void Flash::write8(const uint32_t _addr, const uint8_t _val)
	{
		uint32_t a = _addr - m_baseAddr;

		for (auto& chip : m_chips)
		{
			if(a < chip.size())
			{
				chip.write(a, _val);
				return;
			}
			a -= static_cast<uint32_t>(chip.size());
		}
	}

	void Flash::setData(const std::vector<uint8_t>& _data)
	{
		std::copy_n(_data.begin(), std::min(_data.size(), m_data.size()), m_data.begin());
	}
}
