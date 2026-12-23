#include "qpic.h"

#include "mc68k/mc68k.h"

namespace mqLib
{
	QPic::QPic(mc68k::Mc68k& _uc)
	{
		m_lcdContent.fill(' ');

		_uc.getQSM().setSpiWriteCallback([this, &_uc](const uint16_t _data, const uint8_t _index)
		{
			// Process TX data (commands FROM the MC68k TO the PIC)
			processTxData(_data, _index);

			// Build and write the PIC->UC SPI response once per frame (at word index 0).
			// The OS dispatches on the low byte of RX word[0]: $A9 = version/handshake
			// frame (also the encoder path); $A8 = button GROUP-STATE frame, where
			// word[1].lo = group (0-6), word[2].lo = 8-bit held mask for that group,
			// word[3].lo = front-panel status / master volume. The OS reads button
			// state ONLY from $A8 frames.
			// Lead with version frames so the boot handshake/version still works, then
			// cycle button-state frames across all 7 groups with a periodic version refresh.
			if (_index != 0)
				return;

			constexpr uint32_t receiveRamAddr = static_cast<uint32_t>(mc68k::PeriphAddress::ReceiveRam0);
			const uint32_t fc = m_frameCounter++;

			uint16_t resp[16];
			for (auto& w : resp)
				w = 0x00AE;

			if (fc < 4 || (fc & 7) == 0)
			{
				resp[0] = 0x00A9; resp[1] = 0x0080; resp[2] = 0x0001; resp[3] = 0x0001;
			}
			else
			{
				const uint8_t g = m_groupCycle;
				m_groupCycle = static_cast<uint8_t>((m_groupCycle + 1) % 7);
				resp[0] = 0x00A8;
				resp[1] = g;
				resp[2] = m_buttonGroups[g];
				resp[3] = 0x00FF;	// front-panel status / master volume: report max
				                	// (no physical knob); the UC stores it at $1163.

				// count the report for each held button and apply deferred releases
				// once a press has been visible to the OS in two frames of its group
				for (uint8_t bit = 0; bit < 8; ++bit)
				{
					const auto mask = static_cast<uint8_t>(1u << bit);
					if (!(m_buttonGroups[g] & mask))
						continue;
					if (m_buttonReports[g][bit] < 255)
						++m_buttonReports[g][bit];
					if ((m_buttonReleasePending[g] & mask) && m_buttonReports[g][bit] >= 2)
					{
						m_buttonGroups[g] &= static_cast<uint8_t>(~mask);
						m_buttonReleasePending[g] &= static_cast<uint8_t>(~mask);
					}
				}
			}

			for (uint32_t a = 0; a < 16; ++a)
				_uc.getQSM().write16(static_cast<mc68k::PeriphAddress>(receiveRamAddr + a * 2), resp[a]);
		});
	}

	void QPic::processTxData(const uint16_t _data, const uint8_t _index)
	{
		const auto byte = static_cast<uint8_t>(_data & 0xFF);

		// Q PIC SPI LCD protocol (verified from SPI TX frame analysis):
		//
		// Frame layout (16 words, low byte only):
		//   [0]  = sync ($00 or $40)
		//   [1]  = $AE (pot scan)
		//   [2]  = HD44780 cursor address ($80-$9F=line1, $C0-$DF=line2)
		//   [3]  = $AC (LCD data marker)
		//   [4]-[9] = 6 LCD character bytes
		//   [10] = $AD (LCD end marker)
		//   [11]-[12] = padding
		//   [13] = command ($A9=status, $AB=LED, $AF=contrast)
		//   [14]-[15] = command data

		if (_index == 2)
		{
			// Cursor address at position [2]
			if (byte >= 0x80 && byte < 0xA0)
				m_lcdWritePos = byte - 0x80;
			else if (byte >= 0xC0 && byte < 0xE0)
				m_lcdWritePos = 20 + (byte - 0xC0);
		}
		else if (_index >= 4 && _index <= 9)
		{
			// LCD data at positions [4]-[9]: 6 characters per frame
			if (byte >= 0x20 && byte < 0x80 && m_lcdWritePos < m_lcdContent.size())
			{
				const auto old = m_lcdContent[m_lcdWritePos];
				m_lcdContent[m_lcdWritePos] = static_cast<char>(byte);
				++m_lcdWritePos;
				if (old != static_cast<char>(byte))
					m_cbkLcdDirty();
			}
		}
	}

	std::string QPic::getLcdLine(const int _line) const
	{
		if (_line < 0 || _line > 1)
			return {};
		return std::string(&m_lcdContent[_line * 20], 20);
	}
}
