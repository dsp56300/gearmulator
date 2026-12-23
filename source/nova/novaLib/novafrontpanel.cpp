#include "novafrontpanel.h"

namespace nova
{
	namespace
	{
		// Nova II (4-octave keyboard) has a different 128-key matrix. Remap the keys the editor sends; any other key
		// presses nothing, as its rack code would be an unrelated key here.
		uint8_t mapKeyCodeNova2(const uint8_t _logicalKeyCode)
		{
			// The oscillator row - Solo, Menu, the six sources - is the rack's first key group and the Nova II's ninth,
			// in the same order.
			if(_logicalKeyCode <= KeySourceNoise)
				return static_cast<uint8_t>(64 + (_logicalKeyCode - KeySolo));

			// The Nova II panel has 6 part buttons at 24 to 29, so the last two of the rack have nothing to press.
			if(_logicalKeyCode >= KeyPart1 && _logicalKeyCode < KeyPart1 + 6)
				return static_cast<uint8_t>(24 + (_logicalKeyCode - KeyPart1));

			switch(_logicalKeyCode)
			{
			case KeyProgram:		return 101;
			case KeyPerformance:	return 102;
			case KeyGlobal:			return 110;
			// Find is what the editor's Demo button uses: held with Global it enters demo mode, and it stops a running
			// demo. The Nova II panel has a Demo key of its own for that.
			case KeyFind:			return 109;
			default:				return g_noKeyCode;
			}
		}

		// Supernova II keyboard (5 octaves), a matrix of its own, although many of its upper keys sit where the Nova II
		// has them. Only the keys below are known, by what pressing them shows on the display and by their LEDs. Every
		// other logical key presses nothing, the rack codes are unrelated keys here.
		uint8_t mapKeyCodeSn2Kbd(const uint8_t _logicalKeyCode)
		{
			// the part buttons are the key group 8-15
			if(_logicalKeyCode >= KeyPart1 && _logicalKeyCode <= KeyPart8)
				return static_cast<uint8_t>(8 + (_logicalKeyCode - KeyPart1));
			// 65, the Nova II's oscillator menu, is another key here
			if(_logicalKeyCode >= KeySourceOsc1 && _logicalKeyCode <= KeySourceNoise)
				return static_cast<uint8_t>(66 + (_logicalKeyCode - KeySourceOsc1));

			switch(_logicalKeyCode)
			{
			case KeySolo:			return 64;
			case KeyProgram:		return 101;
			case KeyPerformance:	return 102;
			case KeyFind:			return 109;
			case KeyGlobal:			return 110;
			default:				return g_noKeyCode;
			}
		}
	}

	uint8_t mapKeyCode(const DeviceType _deviceType, const uint8_t _logicalKeyCode)
	{
		switch (_deviceType)
		{
		case DeviceType::Nova2:		return mapKeyCodeNova2(_logicalKeyCode);
		case DeviceType::Sn2Kbd:	return mapKeyCodeSn2Kbd(_logicalKeyCode);
		default:					return _logicalKeyCode;	// SN2 rack: identity
		}
	}

	FrontPanel::FrontPanel(const DeviceType _deviceType)
	{
		m_keyStates.fill(0xff);
		m_potValues.fill(0);

		// Seed the pots that must not read zero at boot - at the ADC index of THIS device. The master volume
		// is pot 0 on the SN2 rack but pot 3 on the Nova II, so a Nova II given the SN2 index boots with its
		// volume knob at zero and stays completely silent.
		if(_deviceType == DeviceType::Nova2)
		{
			m_potValues[3] = 0x7fff;	// master volume
		}
		else
		{
			m_potValues[0] = 0x7fff;	// master volume
			m_potValues[12] = 33088;	// vocoder balance
		}
	}

	uint8_t FrontPanel::read8(const uint32_t _address)
	{
		switch (_address)
		{
		case Padr:
			if(m_keyGroup >= KeyGroupFirst && m_keyGroup <= KeyGroupLast)
				return m_keyStates[m_keyGroup - KeyGroupFirst];
			break;
		case Pbdr:
			// Port B is all outputs: a read returns the data register, which the LED routines' BCLR/BSET rely on
			return m_pbdr;
		case P7dr:
			return g_useExpansion ? 0x00 : 0x80;
		default:
			break;
		}
		// just do not press any button for now
		return static_cast<int8_t>(0xff);
	}

	void FrontPanel::write8(const uint32_t _address, const uint8_t _value)
	{
		switch (_address)
		{
		case Padr:
			m_padr = _value;
			break;
		case Pbdr:
			// The LEDs share the key groups. The firmware writes a group's LEDs to port A, selects the group on port B
			// (0xc0 + group) and latches it with a low pulse on port B bit 7 - so the group is the low bits when bit 7
			// rises again. Other port B traffic that pulses bit 7 carries no valid group.
			if(!(m_pbdr & 0x80) && (_value & 0x80))
			{
				const auto group = static_cast<uint8_t>(_value & 0x3f);
				if(group < m_leds.size())
				{
					const auto changed = static_cast<uint8_t>(m_leds[group] ^ m_padr);
					m_leds[group] = m_padr;
					for(uint8_t bit = 0; bit < 8; ++bit)
					{
						if((changed & (1 << bit)) && m_onLedChanged)
							m_onLedChanged(static_cast<uint8_t>(group * 8 + bit), m_padr & (1 << bit));
					}
				}
			}
			m_pbdr = _value;
			if(_value >= KeyGroupFirst && _value <= KeyGroupLast)
				m_keyGroup = _value;
			break;
		case P6dr:
			m_p6dr = _value;
//			updatePotAddress();
			break;
		case P8dr:
			m_p8dr = _value;
			updatePotAddress();
		default:;
		}
	}

	bool FrontPanel::isPressed(const KeyCode _code) const
	{
		const auto group = static_cast<uint32_t>(_code) >> 3;
		const auto bit = _code & 0x7;

		if(group >= m_keyStates.size())
			return false;

		return (m_keyStates[group] & (1<<bit)) == 0;
	}

	void FrontPanel::setPressed(KeyCode _code, bool _pressed)
	{
		const auto group = static_cast<uint32_t>(_code) >> 3;
		const auto bit = _code & 0x7;

		// A key this panel does not have (mapKeyCode -> g_noKeyCode), or an out-of-range code from the
		// editor's button sysex - either way there is no matrix cell to touch.
		if(group >= m_keyStates.size())
			return;

		auto& g = m_keyStates[group];

		if(_pressed)
			g &= ~(1<<bit);
		else
			g |= (1<<bit);
	}

	void FrontPanel::updatePotAddress()
	{
		m_potAddr = ((m_p8dr & 1) << 3) | (m_p6dr & 7);
	}

	int FrontPanel::analogInput(const unsigned _channel) const
	{
		// the pot values have 16 bits, the converter the upper 10
		return _channel < 4 ? m_potValues[m_potAddr * 4 + _channel] >> 6 : 0;
	}
}
