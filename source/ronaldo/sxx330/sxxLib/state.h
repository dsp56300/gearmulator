#pragma once

#include <cstddef>
#include <cstdint>

#include "types.h"

namespace sxxLib
{
	class State
	{
	public:
		// Bumped whenever the serialised layout below changes. getState always writes
		// the current version and setState dispatches on it: add or reorder a field,
		// then bump this and teach Device::setState to parse the previous layout.
		static constexpr uint32_t kVersion = 3;

		// Format version, kept first so the parser can read it before anything else.
		// The transient "version 1" InputGain-in-the-middle layout had no version
		// field and is not preserved; the pre-InputGain V0 format (StateV0) and
		// version 2 (StateV2) still load.
		uint32_t version = kVersion;

		// Defaults match the JSON page-1 "default" fields in
		// parameterDescriptions_srv330.json so a fresh plugin instance has the
		// device-side mixer state and the host-side JUCE parameter agreeing
		// before any user interaction.
		float m_WetAmount = 64.0f / 127.0f;	// Balance default 64
		float m_Volume    = 90.0f / 127.0f;	// Volume default 90

		// Input trim applied before the effect DSP and the dry path. Stored as the
		// linear multiplier used in processAudio (NOT normalised 0..1 like the two
		// above): the JSON default 64 maps to unity via value/64, so the knob centre
		// is unity, below centre attenuates (the SRV-330 DSP clips easily on hot
		// inputs), above centre gives up to ~+6 dB of boost for quiet sources.
		float m_InputGain = 1.0f;			// InputGain default 64 → 64/64 = unity

		// V55 RAM 0..0x20000. A restore takes the edit buffer at 0x408 and the user programs after it. The edit
		// buffer includes the edits the firmware had not applied yet when the state was saved
		uint8_t ramState[0x20000] = { 0 };
		DeviceType deviceType = DeviceType::Invalid;

		// Version 3

		// The BYPASS key. It switches the relay without touching the program (unlike the BYPAS parameter, which
		// is part of it), so the program does not bring it back
		uint8_t bypassed = 0;

		// Edits that the firmware applies only live, never from a program load (the SDE-330's Pre Delay, see
		// Device::isLiveOnlyParam), sent again after the restore loaded the program: parameter number, then the
		// value as a little endian int16. liveOnlyCount of them are used
		static constexpr size_t kMaxLiveOnlyEdits = 4;
		uint8_t liveOnlyCount = 0;
		uint8_t liveOnly[kMaxLiveOnlyEdits][3] = {};
	};

	// Version 2: State up to deviceType. Byte-identical to what 2.2.28 and older saved. Do not modify.
	struct StateV2
	{
		uint32_t version;
		float m_WetAmount;
		float m_Volume;
		float m_InputGain;
		uint8_t ramState[0x20000];
		DeviceType deviceType;
	};

	// Legacy SRV-330 project layout from before m_InputGain and the version field
	// were added (format prior to commit 0b90b4387). Byte-identical to the original
	// State so pre-InputGain projects still load: Device::setState recognises it by
	// size and maps its fields across, defaulting m_InputGain to unity. Do not modify.
	struct StateV0
	{
		float m_WetAmount;
		float m_Volume;
		uint8_t ramState[0x20000];
		DeviceType deviceType;
	};

	// Tripwires: version 2 is exactly the legacy StateV0 plus the version field and m_InputGain, and the current
	// State is version 2 plus the version 3 fields. If a field is added/removed one fires - bump State::kVersion and
	// add a parser branch for the old layout in Device::setState.
	static_assert(sizeof(StateV2) == sizeof(StateV0) + sizeof(uint32_t) + sizeof(float),
		"SRV-330 StateV2 layout changed - see comment above");
	static_assert(offsetof(State, deviceType) == offsetof(StateV2, deviceType) &&
		offsetof(State, bypassed) == offsetof(State, deviceType) + sizeof(DeviceType),
		"SRV-330 State layout changed - see comment above");
	// setState tells the layouts apart by their size
	static_assert(sizeof(State) != sizeof(StateV2) && sizeof(State) != sizeof(StateV0) &&
		sizeof(StateV2) != sizeof(StateV0));
}
