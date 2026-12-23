#pragma once

#include <cstdint>
#include <cstddef>

namespace soniqVxLib
{
	// -----------------------------------------------------------------------
	// Ensoniq VFX-SD / SD-1 SysEx protocol constants
	// Reference: VFX-SD Musician's Manual, Appendix A
	// -----------------------------------------------------------------------

	static constexpr uint8_t kManufacturerEnsoniq = 0x0f;
	static constexpr uint8_t kFamilyVfx           = 0x05;

	// The patch select keys as MIDI: the firmware sends CC 70 when they change and takes it in, read by range.
	// These are the values it sends
	static constexpr uint8_t kCcPatchSelect           = 70;
	static constexpr uint8_t kPatchSelectNone         = 0x00;
	static constexpr uint8_t kPatchSelectRight        = 0x20;
	static constexpr uint8_t kPatchSelectLeft         = 0x40;
	static constexpr uint8_t kPatchSelectBoth         = 0x7f;

	// what the firmware makes of a received value: below 0x20 none, then right, left and both
	constexpr uint8_t patchSelectKeys(const uint8_t _value) { return static_cast<uint8_t>(_value >> 5); }

	// The program byte with the voices of a patchSelectKeys() state, bits 0-5: 509 none, 510 right, 511 left,
	// 512 both. A voice status change (page 38) edits the byte of the state that is held
	static constexpr size_t kPatchSelectVoicesOffset = 509;
	static constexpr uint8_t kPatchSelectVoiceMask   = 0x3f;
	constexpr size_t patchSelectVoicesOffset(const uint8_t _keys) { return kPatchSelectVoicesOffset + (_keys & 3); }

	// Model IDs within the VFX family
	enum class ModelId : uint8_t
	{
		VFX      = 0x00,
		VFXsd    = 0x01,
		VFXsdV2  = 0x02,  // VFX-SD Version II
		SD1      = 0x03,

		MaxSupported = SD1,
	};

	// -----------------------------------------------------------------------
	// Message types  (byte [5] in the sysex frame)
	// -----------------------------------------------------------------------
	enum class MessageType : uint8_t
	{
		Command         = 0x00,
		Error           = 0x01,
		OneProgram      = 0x02,
		AllPrograms     = 0x03,
		OnePreset       = 0x04,
		AllPresets       = 0x05,
		// 0x06..0x08 reserved
		SingleSequence  = 0x09,
		AllSequences    = 0x0a,
		TrackParameters = 0x0b,
	};

	// -----------------------------------------------------------------------
	// Command types  (first data byte inside a Command message)
	// -----------------------------------------------------------------------
	enum class CommandType : uint8_t
	{
		VirtualButtons             = 0x00,
		ParameterChange            = 0x01,
		EditChangeStatus           = 0x02,
		EspMicrocodeLoad           = 0x03,  // reserved, not implemented
		PokeByte                   = 0x04,  // demo cartridge only
		SingleProgramDumpRequest   = 0x05,
		SinglePresetDumpRequest    = 0x06,
		TrackParameterDumpRequest  = 0x07,
		DumpEverythingRequest      = 0x08,
		ProgramBankDumpRequest     = 0x09,
		PresetBankDumpRequest      = 0x0a,
		SingleSequenceDump         = 0x0b,
		AllSequenceMemoryDump      = 0x0c,
		SingleSequenceDumpRequest  = 0x0d,
		AllSequenceDumpRequest     = 0x0e,
	};

	// -----------------------------------------------------------------------
	// Error codes returned in Error messages (message type 0x01)
	// -----------------------------------------------------------------------
	enum class ErrorCode : uint8_t
	{
		NAK                   = 0x00,
		InvalidParameterNumber = 0x01,
		InvalidParameterValue  = 0x02,
		InvalidButtonNumber    = 0x03,
		ACK                   = 0x04,
	};

	// -----------------------------------------------------------------------
	// SysEx frame layout
	// -----------------------------------------------------------------------
	static constexpr size_t kFrameHeaderSize = 6;  // F0 0F 05 <model> <channel> <msgtype>
	static constexpr size_t kFrameFooterSize = 1;  // F7
	static constexpr size_t kMinFrameSize    = kFrameHeaderSize + kFrameFooterSize;

	// -----------------------------------------------------------------------
	// Program dump sizes
	//
	// A single program is 530 raw bytes.  With nybble encoding this is
	// 1060 MIDI data bytes.  Plus 6-byte header + F7 = 1067 total.
	// -----------------------------------------------------------------------
	static constexpr size_t kProgramRawBytes          = 530;
	static constexpr size_t kProgramNybbleBytes        = kProgramRawBytes * 2;  // 1060
	static constexpr size_t kSingleProgramSysexSize    = kFrameHeaderSize + kProgramNybbleBytes + kFrameFooterSize;
	static constexpr size_t kProgramCount              = 60;
	static constexpr size_t kAllProgramsSysexSize      = kFrameHeaderSize + (kProgramNybbleBytes * kProgramCount) + kFrameFooterSize;

	// -----------------------------------------------------------------------
	// Preset dump sizes
	//
	// A single preset is 48 raw bytes = 96 nybble bytes.
	// Plus 6-byte header + F7 = 103 total.
	// -----------------------------------------------------------------------
	static constexpr size_t kPresetRawBytes           = 48;
	static constexpr size_t kPresetNybbleBytes         = kPresetRawBytes * 2;  // 96
	static constexpr size_t kSinglePresetSysexSize     = kFrameHeaderSize + kPresetNybbleBytes + kFrameFooterSize;
	static constexpr size_t kPresetCount               = 20;
	static constexpr size_t kAllPresetsSysexSize       = kFrameHeaderSize + (kPresetNybbleBytes * kPresetCount) + kFrameFooterSize;

	// -----------------------------------------------------------------------
	// Track parameters dump sizes
	//
	// 12 tracks × 22 bytes = 264 bytes, plus status/effect = 294 total MIDI data bytes.
	// -----------------------------------------------------------------------
	static constexpr size_t kTrackParametersMidiBytes  = 294;
	static constexpr size_t kTrackParametersSysexSize  = kFrameHeaderSize + kTrackParametersMidiBytes + kFrameFooterSize;

	// -----------------------------------------------------------------------
	// Program parameter block layout (raw bytes, after nybble decoding)
	//
	// 6 voices × 83 bytes = 498 bytes of voice data, then global params.
	// -----------------------------------------------------------------------
	static constexpr size_t kVoiceCount           = 6;
	static constexpr size_t kVoiceSize            = 83;
	static constexpr size_t kVoiceBlockEnd        = kVoiceCount * kVoiceSize;   // 498
	static constexpr size_t kProgramNameOffset    = kVoiceBlockEnd;              // bytes 498..508 (11 chars)
	static constexpr size_t kProgramNameSize      = 11;

	// -----------------------------------------------------------------------
	// Voice parameter byte offsets (within one 83-byte voice block)
	// -----------------------------------------------------------------------
	enum class VoiceParam : uint8_t
	{
		// Envelope 1
		Env1InitialLevel                = 0,
		Env1AttackTime                  = 1,
		Env1PeakLevel                   = 2,
		Env1Decay1Time                  = 3,
		Env1Breakpoint1                 = 4,
		Env1Decay2Time                  = 5,
		Env1Breakpoint2                 = 6,
		Env1Decay3Time                  = 7,
		Env1SustainLevel                = 8,
		Env1ReleaseTime                 = 9,
		Env1LevelVelocitySensitivity    = 10,
		Env1AttackVelocitySensitivity   = 11,
		Env1KeyboardTracking            = 12,
		Env1ModeAndVelocityCurve        = 13,  // hi nybble = mode, lo nybble = velocity curve

		// Envelope 2
		Env2InitialLevel                = 14,
		Env2AttackTime                  = 15,
		Env2PeakLevel                   = 16,
		Env2Decay1Time                  = 17,
		Env2Breakpoint1                 = 18,
		Env2Decay2Time                  = 19,
		Env2Breakpoint2                 = 20,
		Env2Decay3Time                  = 21,
		Env2SustainLevel                = 22,
		Env2ReleaseTime                 = 23,
		Env2LevelVelocitySensitivity    = 24,
		Env2AttackVelocitySensitivity   = 25,
		Env2KeyboardTracking            = 26,
		Env2ModeAndVelocityCurve        = 27,

		// Envelope 3
		Env3InitialLevel                = 28,
		Env3AttackTime                  = 29,
		Env3PeakLevel                   = 30,
		Env3Decay1Time                  = 31,
		Env3Breakpoint1                 = 32,
		Env3Decay2Time                  = 33,
		Env3Breakpoint2                 = 34,
		Env3Decay3Time                  = 35,
		Env3SustainLevel                = 36,
		Env3ReleaseTime                 = 37,
		Env3LevelVelocitySensitivity    = 38,
		Env3AttackVelocitySensitivity   = 39,
		Env3KeyboardTracking            = 40,
		Env3ModeAndVelocityCurve        = 41,

		// Pitch
		PitchRootKey                    = 42,
		PitchFineTune                   = 43,
		PitchTable                      = 44,
		PitchEnv1ModAmount              = 45,
		PitchLfoModAmount               = 46,
		PitchGlideAndModSource          = 47,  // hi nybble = glide, lo nybble = mod source
		PitchModAmount                  = 48,

		// Filter 1
		Filter1Cutoff                   = 49,
		Filter1KeyboardModAmount        = 50,
		Filter1Env2ModAmount            = 51,
		FilterModeAndFilter1ModSource   = 52,  // hi nybble = filter mode, lo nybble = mod source
		Filter1ModAmount                = 53,

		// Filter 2
		Filter2Cutoff                   = 54,
		Filter2KeyboardModAmount        = 55,
		Filter2Env2ModAmount            = 56,
		Filter2ModSource                = 57,
		Filter2ModAmount                = 58,

		// Output / Volume
		VolumeFadeShape                 = 59,
		VolumeFadeKeyZoneLow            = 60,
		VolumeFadeKeyZoneHigh           = 61,
		VolumeAndPreGain                = 62,  // MSB = volume
		PanModSourceAndVolumeModSource  = 63,  // hi nybble = pan mod source, lo nybble = volume mod source
		VolumeModAmount                 = 64,
		Pan                             = 65,
		PanModAmount                    = 66,
		VoicePriorityAndOutputRouting   = 67,  // hi nybble = priority, lo nybble = output routing

		// LFO
		LfoWaveshapeAndModSource        = 68,  // hi nybble = waveshape, lo nybble = mod source
		LfoDepth                        = 69,
		LfoRestartAndSpeedModSource     = 70,  // hi nybble = restart mode, lo nybble = speed mod source
		LfoSpeedModAmount               = 71,
		LfoSpeed                        = 72,
		LfoDelayTime                    = 73,

		// Wave
		Waveform                        = 74,
		WaveClassAndModSource           = 75,  // hi nybble = wave class, lo nybble = mod source
		WaveModAmount                   = 76,
		WaveStartIndex                  = 77,
		NoiseSourceRate                 = 78,
		WaveDelayTime                   = 79,

		// Mixer
		MixerCurveAndModSource1         = 80,  // hi nybble = curve, lo nybble = mod source #1
		MixerScalerAndModSource2        = 81,  // hi nybble = scaler, lo nybble = mod source #2
		VelocityThreshold               = 82,

		Count                           = 83,
	};

	// -----------------------------------------------------------------------
	// Global program parameter byte offsets (raw bytes 498..529)
	// -----------------------------------------------------------------------
	enum class ProgramGlobalParam : uint16_t
	{
		ProgramName         = 498,  // 11 bytes (498..508), starts at kVoiceBlockEnd
		PressureAndPatch1   = 509,  // bits 0-5 = voice enable flags, bits 6-7 = other (pressure/patch)
		PatchSelect2        = 510,  // lo 6 bits
		PatchSelect3        = 511,  // lo 6 bits
		PatchSelect4        = 512,  // lo 6 bits
		PitchTableSwitch    = 513,  // lo nybble
		GlideTime           = 514,
		DelayFactorAndBend  = 515,  // hi nybble = delay factor, lo nybble = bend range
		Restrike            = 516,
		PerformanceTimbre   = 517,
		PerformanceRelease  = 518,
		EffectParam1        = 519,
		EffectParam2        = 520,
		EffectParam3        = 521,
		EffectParam4        = 522,
		EffectParam5        = 523,
		EffectParam6        = 524,
		EffectParam7        = 525,
		EffectParam8        = 526,
		EffectFx1Mix        = 527,
		EffectFx2Mix        = 528,
		EffectSelect        = 529,
	};

	// -----------------------------------------------------------------------
	// Parameter Change page/slot addressing
	// Used in CommandType::ParameterChange messages
	//
	// A parameter change message has: command(01), voice(0-5), page, slot, valueHi, valueLo
	// Voice selects which voice (0-5) for per-voice pages (7-28).
	// For non-per-voice pages (master, effects, etc.) the voice field is
	// ignored by the firmware — convention is to send 0.
	// -----------------------------------------------------------------------

	// Per-voice pages (voice 0-5 selects voice)
	enum class ParamPage : uint8_t
	{
		Master1             = 0,
		Master2             = 1,
		Master3             = 2,
		MidiControl1        = 3,
		MidiControl2        = 4,
		ProgramControl      = 5,
		ModMixer            = 6,
		Wave                = 7,   // also 8, 9, 10 depending on wave class
		WaveTranswave       = 8,
		WaveWaveform        = 9,   // also inharmonic
		WaveMultiWave       = 10,
		Pitch               = 11,
		PitchMod            = 12,
		Filter1             = 13,
		Filter2             = 14,
		Output              = 15,
		OutputPan           = 16,
		OutputGain          = 17,
		LfoRate             = 18,
		LfoShape            = 19,
		Env1Levels          = 20,
		Env1Times           = 21,
		Env1Tracking        = 22,
		Env2Levels          = 23,
		Env2Times           = 24,
		Env2Tracking        = 25,
		Env3Levels          = 26,
		Env3Times           = 27,
		Env3Tracking        = 28,
		Effects1            = 29,
		Effects2            = 30,
		Effects3            = 31,
		// Pages 32..37 reserved
		SelectVoice         = 38,
	};

	// Number of slots per page (soft buttons)
	static constexpr uint8_t kSlotsPerPage = 6;

	// -----------------------------------------------------------------------
	// Effect types (value of page 29, slot 0,1)
	// -----------------------------------------------------------------------
	enum class EffectType : uint8_t
	{
		LargeHallReverb     = 0,
		RoomReverb1         = 1,
		DynamicReverb       = 2,
		EightVoiceChorus1   = 3,
		ChorusReverb1       = 4,
		FlangerReverb1      = 5,
		SmallHallReverb     = 6,
		RoomReverb2         = 7,
		ChorusReverb2       = 8,
		FlangerReverb2      = 9,
		DelayReverb1        = 10,
		DelayReverb2        = 11,
		FlangeDlyRev1       = 12,
		FlangeDlyRev2       = 13,
		RotoSpkrDelay       = 14,
		ConcertReverb       = 15,
		WarmChamber          = 16,
		GatedRoomVerbs      = 17,
		DirtyRotoDelay      = 18,
		DynamicHall         = 19,
		EightVoiceChorus2   = 20,
		DlyFlangeHall       = 21,
		// SD-1 additions (not present on VFX-SD)
		DistChorusRev       = 22,
		PhaserReverb        = 23,
		LpfDistChorusRev    = 24,
		WarmHallReverb      = 25,
		PlateReverb         = 26,

		Count               = 27,
	};

	// -----------------------------------------------------------------------
	// Wave classes
	// -----------------------------------------------------------------------
	enum class WaveClass : uint8_t
	{
		Strings             = 0,
		Brass               = 1,
		Bass                = 2,
		Breath              = 3,
		TunedPercussion     = 4,
		Percussion          = 5,
		Transwave           = 6,
		Waveform            = 7,
		Inharmonic          = 8,
		MultiWave           = 9,
		Drumkit             = 10,
		SampledTranswave    = 11,
		// SD-1 32-voice adds:
		TranswaveSD1        = 12,

		Count,
	};

	// -----------------------------------------------------------------------
	// Output routing
	// -----------------------------------------------------------------------
	enum class OutputRouting : uint8_t
	{
		Dry  = 0,
		FX1  = 1,
		FX2  = 2,
		AUX  = 3,
	};

	// -----------------------------------------------------------------------
	// Voice priority
	// -----------------------------------------------------------------------
	enum class VoicePriority : uint8_t
	{
		Low    = 0,
		Medium = 1,
		High   = 2,
	};

	// -----------------------------------------------------------------------
	// Envelope modes
	// -----------------------------------------------------------------------
	enum class EnvelopeMode : uint8_t
	{
		Normal = 0,
		Finish = 1,
		Repeat = 2,
	};

	// -----------------------------------------------------------------------
	// Glide modes
	// -----------------------------------------------------------------------
	enum class GlideMode : uint8_t
	{
		None    = 0,
		Pedal   = 1,
		Mono    = 2,
		Legato  = 3,
		Trigger = 4,
		Minimod = 5,
	};

	// -----------------------------------------------------------------------
	// LFO waveshapes
	// -----------------------------------------------------------------------
	enum class LfoWaveshape : uint8_t
	{
		Triangle     = 0,
		Sine         = 1,
		SineTri      = 2,
		PositiveSine = 3,
		Sawtooth     = 4,
		Square       = 5,
		Random       = 6,  // sample-and-hold
	};

	// -----------------------------------------------------------------------
	// Filter mode (hi nybble of voice byte 52): the four poles split between the two filters, bit 0 = filter 1 is
	// 3-pole. Set by ParameterChange page 14 slot 0; the firmware ignores page 13 slot 0.
	// -----------------------------------------------------------------------
	enum class FilterMode : uint8_t
	{
		LowPass2HighPass2 = 0,
		LowPass3HighPass1 = 1,
		LowPass2LowPass2  = 2,
		LowPass3LowPass1  = 3,
	};

	// -----------------------------------------------------------------------
	// Modulation sources (0..15)
	// -----------------------------------------------------------------------
	enum class ModSource : uint8_t
	{
		LFO          = 0,
		Env1         = 1,
		Env2         = 2,
		Noise        = 3,
		Mixer        = 4,
		Velocity     = 5,
		Keyboard     = 6,
		Timbre       = 7,
		Pedal        = 8,
		PitchBend    = 9,
		ExtCtrl      = 10,
		PressureVel  = 11,
		WheelPress   = 12,
		ModWheel     = 13,
		Pressure     = 14,
		Off          = 15,
	};

	// -----------------------------------------------------------------------
	// Preset layout constants
	// -----------------------------------------------------------------------
	static constexpr size_t kPresetTrackCount      = 3;
	static constexpr size_t kPresetTrackRawBytes    = 11;  // per track, packed bitfields
	static constexpr size_t kPresetEffectRawBytes   = 11;  // packed effect bitfields
}
