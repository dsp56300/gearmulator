#pragma once

#include <cstdint>
#include <vector>

namespace samplerLib
{
	using Data = std::vector<uint8_t>;

	inline uint16_t le16(const uint8_t* _p)
	{
		return static_cast<uint16_t>(_p[0] | (_p[1] << 8));
	}
	inline uint16_t be16(const uint8_t* _p)
	{
		return static_cast<uint16_t>((_p[0] << 8) | _p[1]);
	}
	inline uint32_t be24(const uint8_t* _p)
	{
		return (static_cast<uint32_t>(_p[0]) << 16) | (static_cast<uint32_t>(_p[1]) << 8) | _p[2];
	}
	inline uint32_t be32(const uint8_t* _p)
	{
		return (static_cast<uint32_t>(_p[0]) << 24) | be24(_p + 1);
	}
}
