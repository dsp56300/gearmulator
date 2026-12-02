#pragma once

#include <cstdint>

#include "sysex.h"

namespace candyVerbLib
{
	class Board;

	// All that the device knows about the inside of firmware 1.6: where it keeps what the device has to read.
	// Nothing is written: a parameter reaches the firmware as the unit's own SysEx. Nothing else in this library
	// holds a firmware RAM address.
	class Firmware
	{
	public:
		explicit Firmware(const Board& _board) : m_board(_board) {}

		// The parameters of the edit buffer, as the firmware holds them after it normalised what it was sent
		sysex::Parameters edit() const;
		// The basic channel, as the SysEx messages carry it
		uint8_t channel() const;

	private:
		const Board& m_board;
	};
} // namespace candyVerbLib
