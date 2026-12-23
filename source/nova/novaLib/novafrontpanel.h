#pragma once

#include <cstdint>
#include <array>
#include <functional>

#include "novatypes.h"

#include "common/device.hpp"

namespace nova
{
	// The keys of the front panel as the editor sends them, numbered as in the key matrix of the Supernova II rack: eight
	// keys per group, group * 8 + bit. An LED has the number of its key. Only the keys that are used have a name
	enum KeyCode : uint8_t
	{
		KeySolo				= 0,
		KeyOscMenu			= 1,
		KeySourceOsc1		= 2,	// the sound sources in panel order: three oscillators, two ring modulators, noise
		KeySourceOsc2		= 3,
		KeySourceOsc3		= 4,
		KeySourceRing1x3	= 5,
		KeySourceRing2x3	= 6,
		KeySourceNoise		= 7,

		KeyPerformance		= 24,
		KeyProgram			= 25,
		KeyFind				= 26,
		KeyGlobal			= 32,

		KeyPart1			= 72,	// to 79: part select, and the track select of the demo
		KeyPart8			= 79,

		KeyCodeCount		= 96
	};

	// Returned by mapKeyCode for a logical key the loaded device's panel does not have; FrontPanel ignores it.
	static constexpr uint8_t g_noKeyCode = 0xff;

	// The editor sends front-panel buttons using the rack's layout (KeyCode) as a device-independent "logical"
	// protocol. Map such a logical key code to the physical key-matrix code of the loaded
	// device variant: identity for the SN2 rack, remapped for the two keyboards' different matrices.
	uint8_t mapKeyCode(DeviceType _deviceType, uint8_t _logicalKeyCode);

	// The H8's ports: the key matrix and the LEDs on ports A and B, the pot multiplexer on ports 6 and 8, and port 7,
	// whose bit 7 says whether the expansion board is present. The pots are read by the A/D converter, see analogInput
	class FrontPanel final : public emu::Device
	{
	public:
		enum PortAddr : uint32_t
		{
			P6dr = 0xffffcb,
			P7dr = 0xffffce,
			P8dr = 0xffffcf,
			Padr = 0xffffd3,
			Pbdr = 0xffffd6,
		};

		explicit FrontPanel(DeviceType _deviceType);

		uint8_t read8(uint32_t _address) override;
		void write8(uint32_t _address, uint8_t _value) override;

		// The A/D converter's input AN0-AN7, 10 bits: the pot the multiplexer selects on AN0-AN3
		int analogInput(unsigned _channel) const;

		bool isPressed(KeyCode _code) const;
		void setPressed(KeyCode _code, bool _pressed);

		// Called for each LED the firmware switches. An LED has the number of the key it sits on (group * 8 + bit).
		using LedCallback = std::function<void(uint8_t _led, bool _on)>;
		void setLedCallback(LedCallback _callback) { m_onLedChanged = std::move(_callback); }

	private:
		void updatePotAddress();

		// Size the key matrix for the largest variant (Nova II = 16 groups; SN2 = 12) so a single
		// FrontPanel serves both - the device maps each logical key code into this physical matrix.
		static constexpr uint32_t MaxKeyGroupCount = 16;
		static constexpr uint32_t KeyGroupFirst    = 0xc0;	// port B selects a group with this plus its number
		static constexpr uint32_t KeyGroupLast     = KeyGroupFirst + MaxKeyGroupCount - 1;

		uint8_t m_keyGroup = 0;
		std::array<uint8_t, MaxKeyGroupCount> m_keyStates;
		uint8_t m_padr = 0;
		uint8_t m_pbdr = 0xff;
		std::array<uint8_t, MaxKeyGroupCount> m_leds{};
		LedCallback m_onLedChanged;
		uint8_t m_p6dr = 0;
		uint8_t m_p8dr = 0;
		uint32_t m_potAddr = 0;
		// A pot is addressed as (mux address 0-15) * 4 + (ADC channel 0-3), so the full mux space is 64
		// entries - sizing this by a variant's pot COUNT reads out of bounds for its highest mux addresses.
		std::array<uint16_t, 64> m_potValues;
	};
}
