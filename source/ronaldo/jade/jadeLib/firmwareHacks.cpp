#include "firmwareHacks.h"

#include "jade.h"

namespace jadeLib::fw
{
	uint8_t currentUiScreen(const std::vector<uint8_t>& _sram)
	{
		return _sram[UiScreenAddr];
	}

	bool isOnPlayScreen(const std::vector<uint8_t>& _sram)
	{
		const auto scr = currentUiScreen(_sram);
		return scr == PatchPlayScreenId || scr == PerformPlayScreenId || scr == RhythmPlayScreenId;
	}

	PlayMode playMode(const std::vector<uint8_t>& _sram)
	{
		const auto v = _sram[UiModeAddr];
		return v <= static_cast<uint8_t>(PlayMode::Rhythm) ? static_cast<PlayMode>(v) : PlayMode::Patch;
	}

	uint32_t midiRxBacklog(Jade& _board)
	{
		const auto word = [&_board](const uint32_t _addr)
		{
			return static_cast<uint32_t>(_board.read8(_addr)) << 8 | _board.read8(_addr + 1);
		};

		const uint32_t rd = word(MidiRxReadPtrAddr);
		const uint32_t wr = word(MidiRxWritePtrAddr);
		if (rd >= MidiRxRingSize || wr >= MidiRxRingSize)
			return 0;	// indices not initialised yet (early boot)
		return (wr + MidiRxRingSize - rd) & (MidiRxRingSize - 1);
	}
}
