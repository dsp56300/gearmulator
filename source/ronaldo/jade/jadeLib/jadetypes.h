#pragma once

#include <cstdint>

namespace jadeLib
{
	static constexpr uint32_t g_channelCountOut = 2;	// main stereo out
	static constexpr float    g_sampleRate = 44100.0f;

	// CSP1 SynthBus lanes that carry the audio input in the FX plugin (Jade::setAudioInputEnabled). Lanes 4..23 are
	// mixed from IRAM 0xe6 + lane, lanes 0..3 one sample later; these are EP voices 18 and 19 (lane = voice + 4).
	static constexpr uint32_t g_inputLaneL = 22;
	static constexpr uint32_t g_inputLaneR = 23;

	// A unit plays 24 voices. The firmware's Stack setting lets up to 8 units that get the same MIDI share the notes
	// between them, see Device and fw::StackAddr
	static constexpr uint32_t g_voicesPerUnit = 24;
	static constexpr uint32_t g_stackMaxUnits = 8;

	// What a device is created with, as DeviceCreateParams::customData. The plugin and the device, which may run on
	// a DSPBridge server, have to agree on the layout
	struct DeviceConfig
	{
		// An empty slot. Any index past the list of cards the device finds leaves the slot empty, too
		static constexpr uint32_t NoCard = 0xfff;

		// The hardware has one SR-JV slot and one PCM card slot. The fitted cards are indices into the lists
		// RomLoader::findExpansionFiles gives, name-sorted, one list per kind
		uint32_t srjvCard = NoCard;
		uint32_t pcmCard = NoCard;

		// Units of the stack, 1 is a single unit with Stack off
		uint32_t stackUnits = 1;

		// The FX plugin: stereo input through the effects, no notes
		bool audioInput = false;

		// SR-JV board in bits 0..11, PCM card in bits 12..23, stack units - 1 in bits 24..26, audio input in bit 31
		constexpr uint32_t pack() const
		{
			const auto card = [](const uint32_t _index) { return _index < NoCard ? _index : NoCard; };
			const auto units = stackUnits < 1 ? 1 : stackUnits > g_stackMaxUnits ? g_stackMaxUnits : stackUnits;
			return card(srjvCard) | (card(pcmCard) << 12) | ((units - 1) << 24) | (audioInput ? 0x80000000u : 0u);
		}

		static constexpr DeviceConfig unpack(const uint32_t _customData)
		{
			DeviceConfig c;
			c.srjvCard = _customData & 0xfff;
			c.pcmCard = (_customData >> 12) & 0xfff;
			c.stackUnits = ((_customData >> 24) & 7) + 1;
			c.audioInput = (_customData & 0x80000000u) != 0;
			return c;
		}
	};

	// Audio input level: 1.0 is a full-scale voice (TVF out 18 bit << 5), the headroom the mix is built for. The dry
	// path then comes out 3.43 dB lower, measured with the patch EQ flat and Dry/A : B at 50 or below, where group A
	// plays at full level. The FX device makes that up at its output, so dry passes there at unity.
	static constexpr float g_inputScale = 4194304.0f;
	static constexpr float g_inputMakeupGain = 1.48364f;
	static constexpr uint32_t g_inputLatency = 2;	// SynthBus lane to DAC, samples

	// The FX plugin's Input knob, a plugin-only parameter (FxInputGain) the device applies before g_inputScale:
	// -24 to +24 dB in 0.5 dB steps, step 48 is 0 dB. It travels as SysexRemoteControl::CommandType::InputGain
	// and is saved in the device state, so it belongs to the plugin instance, not to the patch.
	static constexpr uint8_t g_inputGainSteps = 96;
	static constexpr uint8_t g_inputGainUnity = 48;
	static constexpr float   g_inputGainStepDb = 0.5f;

	// =========================================================================
	// Front-panel buttons. The value doubles as the SysexRemoteControl button
	// index (UI → device), so keep it stable. Ordered by scan-matrix column.
	// =========================================================================
	enum class Button : uint8_t
	{
		Perform, Patch, Rhythm,							// mode
		Undo, System, Effects, Utility,					// menu / edit
		F1, F2, F3, F4, F5, F6, Exit,					// soft keys (below LCD) + Exit
		Int, Card, PresetA, PresetB,					// memory bank
		ToneSwitchA, ToneSwitchB, ToneSwitchC, ToneSwitchD,	// tone on/off (A-D)
		ToneSelectA, ToneSelectB, ToneSelectC, ToneSelectD,	// tone edit-select (A-D)
		Dec, Inc,										// value −/＋
		CursorUp, CursorDown, CursorLeft, CursorRight,	// cursor
		Preview,										// volume-knob push switch
		Count
	};

	// Scan-matrix position of each button: {row = sense line / panel_state byte
	// (0-4), col = scan-drive bit (0-7)} — the argument order of the ISP's
	// panelSetBit(row, col). Order MUST match enum Button.
	struct PanelKey { uint8_t row; uint8_t col; };
	static constexpr PanelKey g_buttonMatrix[] =
	{
		{0,0}, {0,1}, {0,2},					// Perform, Patch, Rhythm
		{1,0}, {1,1}, {1,2}, {2,4},				// Undo, System, Effects, Utility
		{2,5}, {2,6}, {2,7}, {1,4}, {1,5}, {1,6}, {1,7},	// F1, F2, F3, F4, F5, F6, Exit
		{2,0}, {2,1}, {2,2}, {2,3},				// Int, Card, PresetA, PresetB
		{3,0}, {3,1}, {3,2}, {3,3},				// ToneSwitch A-D
		{4,0}, {4,1}, {4,2}, {4,3},				// ToneSelect A-D
		{3,4}, {3,5},							// Dec, Inc
		{4,5}, {4,6}, {4,7}, {4,4},				// CursorUp, Down, Left, Right
		{0,4},									// Preview (SL0/SD4 = the VOLUME knob's push switch)
	};
	static_assert(sizeof(g_buttonMatrix) / sizeof(g_buttonMatrix[0]) ==
		static_cast<unsigned>(Button::Count), "g_buttonMatrix must cover every Button");

	// =========================================================================
	// Front-panel LEDs. The firmware writes the desired lamp states to battery
	// SRAM at 0xFF80..0xFF84 (one byte per group, bit = the lamp); the ISP
	// multiplexes them onto the physical LEDs. Reading those bytes gives the
	// lit state. Value doubles as the SysexRemoteControl LED index.
	// =========================================================================
	static constexpr uint16_t g_ledSramBase = 0xFF80;

	enum class Led : uint8_t
	{
		Perform, Patch, Rhythm,
		System, Effects, Undo,
		Int, Card, PresetA, PresetB,
		Part1, Part2, Part3, Part4, Part5, Part6, Part7, Part8,
		Count
	};

	// {byte, bit} into SRAM 0xFF80 + byte. Order MUST match enum Led.
	struct LedPos { uint8_t byte; uint8_t bit; };
	static constexpr LedPos g_ledMatrix[] =
	{
		{0,0}, {0,1}, {0,2},					// Perform, Patch, Rhythm
		{1,1}, {1,2}, {1,0},					// System, Effects, Undo
												// (SLS1: bit0 UNDO, bit1 SYSTEM, bit2 EFFECTS, bit3 = MIDI-rx blink, not UNDO)
		{2,0}, {2,1}, {2,2}, {2,3},				// Int, Card, PresetA, PresetB
		{3,0}, {3,1}, {3,2}, {3,3},				// Part 1-4
		{4,0}, {4,1}, {4,2}, {4,3},				// Part 5-8
	};
	static_assert(sizeof(g_ledMatrix) / sizeof(g_ledMatrix[0]) ==
		static_cast<unsigned>(Led::Count), "g_ledMatrix must cover every Led");
}
