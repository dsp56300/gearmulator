#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace mc68k
{
	class Mc68k;
}

namespace mqLib
{
	// Emulates the PIC microcontroller used in the Waldorf Q for front panel
	// communication. The PIC talks to the MC68k over QSPI, handling the LCD,
	// LEDs and button input.
	//
	// TX (MC68k -> PIC), 16 words, low byte significant:
	//   [0]=sync [1]=$AE(pot scan) [2]=HD44780 cursor addr [3]=$AC(LCD marker)
	//   [4-9]=6 LCD chars [10]=$AD(LCD end) [13]=cmd($A9/$AB/$AF) [14-15]=data
	//
	// RX (PIC -> MC68k): one 16-word response built per frame (at TX word index 0)
	// and written to the QSM receive RAM. The OS dispatches on the low byte of
	// word[0]:
	//   $A9 = version / handshake frame (needed during boot)
	//   $A8 = button GROUP-STATE frame: word[1]=group (0-6), word[2]=8-bit held
	//         mask for that group, word[3]=front-panel status / master volume.
	// The OS reads button state ONLY from $A8 frames.

	// Waldorf Q KEYBOARD front-panel buttons. Value packs (group<<3)|bit.
	// The OS numbers its buttons with a logical id, (group,bit) == (id>>3 - 1, id&7).
	// Determined empirically by sweeping every (group,bit) and observing the LCD.
	enum class QKeyboardButton : uint8_t
	{
		Multimode = (5 << 3) | 0,	// group 5, bit 0  (OS id $30)
		Peek      = (5 << 3) | 5,	// group 5, bit 5  (OS id $35)
		StartStop = (4 << 3) | 6,	// group 4, bit 6  (OS id $2E, sequencer Start/Stop)
	};

	class QPic
	{
	public:
		using DirtyCallback = std::function<void()>;

		explicit QPic(mc68k::Mc68k& _uc);

		void setLcdDirtyCallback(const DirtyCallback& _cbk) { m_cbkLcdDirty = _cbk ? _cbk : []{}; }
		void setLedsDirtyCallback(const DirtyCallback& _cbk) { m_cbkLedsDirty = _cbk ? _cbk : []{}; }

		// Read LCD content (2 lines x 20 chars = 40 chars)
		const std::array<char, 40>& getLcdContent() const { return m_lcdContent; }
		std::string getLcdLine(int _line) const;

		// Button input: maintain the per-group held-state masks that the PIC reports
		// to the OS in $A8 frames (see QKeyboardButton above). A press is latched
		// until it has been reported in at least two $A8 frames of its group - the
		// groups are only sampled in a round-robin, so a short UI click would
		// otherwise fall between two polls and be lost.
		void pressButton(QKeyboardButton _b)   { setButtonState(_b, true); }
		void releaseButton(QKeyboardButton _b) { setButtonState(_b, false); }
		void setButtonState(QKeyboardButton _b, bool _pressed)
		{
			const auto v = static_cast<uint8_t>(_b);
			const uint8_t group = v >> 3, bit = v & 7;
			const auto mask = static_cast<uint8_t>(1u << bit);
			if (_pressed)
			{
				m_buttonGroups[group] |= mask;
				m_buttonReports[group][bit] = 0;
				m_buttonReleasePending[group] &= static_cast<uint8_t>(~mask);
			}
			else if (m_buttonReports[group][bit] >= 2)
			{
				m_buttonGroups[group] &= static_cast<uint8_t>(~mask);
			}
			else
			{
				m_buttonReleasePending[group] |= mask;
			}
		}

	private:
		void processTxData(uint16_t _data, uint8_t _index);

		// Per-group button held-state masks (groups 0-6) reported in $A8 frames.
		std::array<uint8_t, 7> m_buttonGroups{};
		std::array<std::array<uint8_t, 8>, 7> m_buttonReports{};	// $A8 reports since press
		std::array<uint8_t, 7> m_buttonReleasePending{};			// released before 2 reports
		uint32_t m_frameCounter = 0;	// SPI frames since boot (advanced on word index 0)
		uint8_t m_groupCycle = 0;		// next button group to report

		// LCD state
		std::array<char, 40> m_lcdContent{};
		uint32_t m_lcdWritePos = 0;

		DirtyCallback m_cbkLcdDirty = [] {};
		DirtyCallback m_cbkLedsDirty = [] {};
	};
}
