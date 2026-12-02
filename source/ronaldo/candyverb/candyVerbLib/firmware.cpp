#include "firmware.h"

#include "board.h"

namespace candyVerbLib
{
	namespace
	{
		// RAM
		constexpr uint16_t EditAddress = 0xc003, ChannelAddress = 0xc014;
	} // namespace

	sysex::Parameters Firmware::edit() const
	{
		const auto& bus = m_board.machine().bus();
		sysex::Parameters result;
		for (const auto& field : sysex::parameters())
			result.values[size_t(field.id)] = bus.read8(uint16_t(EditAddress + field.ramOffset));
		return result;
	}

	uint8_t Firmware::channel() const { return m_board.machine().bus().read8(ChannelAddress); }
} // namespace candyVerbLib
