#pragma once

#include <cstdint>

// Roland SE-70 MIDI / SysEx constants.
//
// Mirrors the layout of sxxLib/srv330miditypes.h. The SE-70 differs from the
// SRV-330 in three important ways:
//
//   * Model ID is 0x61 (vs 0x59 SRV-330).
//   * Data is encoded as raw 7-bit bytes — there is no per-nibble splitting
//     like the SRV-330 used for its 16-bit parameter values. Multi-byte
//     parameters (Reverb Time, Delay Time, etc.) are simply MSB+LSB pairs of
//     7-bit bytes (14-bit value, 0–16383).
//   * The address space is partitioned by MSB rather than via a bulk /
//     individual split: patches 1..100 sit at MSB 0x00..0x63, the active edit
//     buffer at MSB 0x64, system function at 0x65, program mapping at 0x66.
//     There is no separate "bulk" mirror.

namespace boss
{
namespace ol3s
{
	// ================================================================
	// SysEx framing
	// ================================================================

	enum : uint8_t
	{
		kSysExStart         = 0xF0,
		kSysExEnd           = 0xF7,
		kManufacturerRoland = 0x41,
		kModelId            = 0x61,	// SE-70
		kCmdRequestData1    = 0x11,	// RQ1
		kCmdDataSet1        = 0x12,	// DT1
	};

	enum : uint8_t
	{
		kDeviceIdMin       = 0x00,
		kDeviceIdMax       = 0x0F,
		kDeviceIdBroadcast = 0x7F,	// "all units" — accepted by the firmware
	};

	// 256 data bytes per DT1 segment (Roland one-way transfer limit).
	// Payload only — does not include address, checksum, or F0/F7 framing.
	static constexpr uint32_t kDt1SegmentPayloadMax = 256;

	// Minimum spacing between consecutive DT1 segments.
	static constexpr uint32_t kDt1SegmentDelayMsMin = 20;

	// ================================================================
	// 21-bit addresses (3 × 7-bit bytes, MSB first)
	//
	//   bit 14..20 : Address MSB  (aaH)
	//   bit  7..13 : Address mid  (bbH)
	//   bit  0.. 6 : Address LSB  (ccH)
	//
	// The packed uint32_t value also equals the linear byte offset, so
	// arithmetic on addresses works directly.
	// ================================================================

	static constexpr uint32_t makeAddr(uint8_t _aa, uint8_t _bb, uint8_t _cc)
	{
		return (static_cast<uint32_t>(_aa & 0x7F) << 14)
		     | (static_cast<uint32_t>(_bb & 0x7F) <<  7)
		     |  static_cast<uint32_t>(_cc & 0x7F);
	}

	enum : uint32_t
	{
		// -------- Address area bases --------
		// Internal Patch Memory occupies MSB 0x00..0x63 (100 patches).
		// Each patch is one full MSB block of address space (0x4000 bytes).
		kAddrPatchMemoryBase   = makeAddr(0x00, 0x00, 0x00),	// patch #1
		kAddrTemporaryBuffer   = makeAddr(0x64, 0x00, 0x00),	// active edit buffer
		kAddrSystemFunction    = makeAddr(0x65, 0x00, 0x00),	// utility settings
		kAddrSystemPgmMapping  = makeAddr(0x66, 0x00, 0x00),	// MIDI program → patch map

		// Stride between successive patches (one MSB block).
		kPatchStride           = makeAddr(0x01, 0x00, 0x00),

		// -------- Common patch block offsets --------
		// (every algorithm starts the same way)
		kPatchAlgorithm        = 0x00,	// 1 byte, algorithm code 0x00..0x2C
		kPatchMasterLevel      = 0x01,	// 1 byte, 0..100
		kPatchIndividualOnOff  = 0x02,	// 1..3 wire bytes; bit layout per algorithm
		kPatchNameMaxChars     = 12,	// trailing 12-byte ASCII name

		// -------- Counts --------
		kPatchCount            = 100,
		kAlgorithmCount        = 45,	// 0x00..0x2C inclusive

		// -------- System Function offsets (within kAddrSystemFunction) --------
		kSysFnTunerTypeDisplay = 0x00,	// bits: type (00=guitar, 01=bass, 10=others), display on/off
		kSysFnTunerPitch       = 0x01,	// 0..0x0A → 435..445 Hz
		kSysFnTunerFlat        = 0x02,	// 0:Regular 1:Flat 2:Double flat
		kSysFnTunerLevel       = 0x03,	// 0..100
		kSysFnMetronomeTempo   = 0x04,	// 2 bytes (MSB+LSB), 20..275
		kSysFnMetronomeRhy_1_4 = 0x06,	// 1/4 note level, 0..100
		kSysFnMetronomeRhy_1_8 = 0x07,	// 1/8 note level
		kSysFnMetronomeRhy1_16 = 0x08,	// 1/16 note level
		kSysFnMetronomeRhy1_12 = 0x09,	// 1/12 note level
		kSysFnMetronomeLevel   = 0x0A,	// overall metronome level
		kSysFnEffectControl    = 0x0B,	// 0:Effect Remote 1:Exp Pedal
		kSysFnControl2Select   = 0x0C,	// 0:Number Up 1:Number Down 2:Assignable
		kSysFnControl3Select   = 0x0D,	// (same enum as above)
		kSysFnNumUpDownMax     = 0x0E,	// 2 bytes (MSB+LSB), 0..0x0110
		kSysFnNumUpDownMin     = 0x10,	// 2 bytes
		kSysFnEffectOffMode    = 0x12,	// 0:Direct 1:Mute
		kSysFnLcdContrast      = 0x13,	// 0..15

		// -------- System Program Mapping --------
		// 128 entries, each 2 bytes (MSB+LSB), value 0..0x0110 selects the
		// patch (0..99 internal, higher values address card patches).
		kPgmMapEntries         = 128,
		kPgmMapStride          = 2,

		// -------- Tuner Type bitfield (bits 0..2 of kSysFnTunerTypeDisplay) --------
		kTunerDisplayBit       = 1u << 0,
		kTunerTypeShift        = 1,	// bits 1..2 hold the type
		kTunerTypeMask         = 0x06,
	};

	// ================================================================
	// Algorithm numbers (45 algorithms, code 0x00..0x2C)
	// ================================================================

	enum class Algorithm : uint8_t
	{
		Hall                = 0x00,
		Room1               = 0x01,
		Room2               = 0x02,
		Plate               = 0x03,
		StereoReverb        = 0x04,
		GateReverb          = 0x05,
		Ambience            = 0x06,
		SimpleDelay         = 0x07,
		MonoDelay           = 0x08,
		ModulationDelay     = 0x09,
		StereoDelay         = 0x0A,
		TwentyTapDelay      = 0x0B,
		StereoChorus        = 0x0C,
		BandChorus          = 0x0D,
		WaveChorus          = 0x0E,
		SuperChorus         = 0x0F,
		PitchShift          = 0x10,
		StereoPitchShift    = 0x11,
		StereoPhaser        = 0x12,
		StereoFlanger       = 0x13,
		Vocoder1            = 0x14,
		Vocoder2            = 0x15,
		KeyboardMulti       = 0x16,
		RotaryMulti         = 0x17,
		RhodesMulti         = 0x18,
		GuitarMulti1        = 0x19,
		GuitarMulti2        = 0x1A,
		GuitarMulti3        = 0x1B,
		GuitarMulti4        = 0x1C,
		BassMulti           = 0x1D,
		VocalMulti          = 0x1E,
		GuitarSynth         = 0x1F,
		BassSynth           = 0x20,
		TwoChMixer          = 0x21,
		HumCanceler         = 0x22,
		VocalCanceler       = 0x23,
		Sampler1            = 0x24,
		Sampler2            = 0x25,
		RepeatPlay          = 0x26,
		HallPlusRoom        = 0x27,
		ReverbPlusDelay     = 0x28,
		ReverbPlusChorus    = 0x29,
		ReverbPlusPitchShift= 0x2A,
		ReverbPlusGateReverb= 0x2B,
		DelayPlusChorus     = 0x2C,

		Count               = 0x2D,	// one past the last algorithm
	};

	// ================================================================
	// Assign Source values (single byte stored in Assign N Source slots)
	//
	// Mapping:
	//   0x00         : Off / Not Assigned
	//   0x01         : Control SW 1
	//   0x02         : Control SW 1+2
	//   0x03         : Control SW 2
	//   0x04         : Control SW 3
	//   0x05         : Exp Pedal
	//   0x06         : Channel After Touch
	//   0x07         : Pitch Bend
	//   0x08..0x27   : CC# 0..31 (CC# = code - 0x08)
	//   0x28..0x5F   : CC# 64..119 (CC# = code - 0x28 + 64)
	// CC numbers 32..63 are skipped because they are MIDI LSB partners of CC 0..31.
	// ================================================================

	enum class AssignSource : uint8_t
	{
		Control1     = 0x00,	// front-panel CONTROL 1
		Control1_2   = 0x01,	// with the CONTROL 2 / 3 footswitch jacks
		Control1_3   = 0x02,
		Control2     = 0x03,
		Control3     = 0x04,
		ExpPedal     = 0x05,
		AfterTouch   = 0x06,
		PitchBend    = 0x07,
		Cc0Base      = 0x08,	// + cc(0..31)
		Cc64Base     = 0x28,	// + (cc - 64), valid cc 64..119
	};

	// ================================================================
	// Assign Mode encoding (high nibble = Assign 1/3, low nibble = Assign 2/4)
	// ================================================================

	// The unit names a mode by its source: footswitch-jack sources (Control
	// 1 & 2 .. Control 3) read 0 FS-5L Latch, 1 FS-5U Momentary, 2 FS-5U Latch;
	// Exp Pedal has none; the others read 0 and 1 Momentary, 2 Latch.
	enum class AssignMode : uint8_t
	{
		Momentary = 0,
		Fs5LLatch = 1,
		Fs5ULatch = 2,
	};

	// ================================================================
	// System Function enum values
	// ================================================================

	enum class TunerType : uint8_t
	{
		Guitar = 0,
		Bass   = 1,
		Others = 2,
	};

	enum class TunerFlat : uint8_t
	{
		Regular    = 0,
		Flat       = 1,
		DoubleFlat = 2,
	};

	enum class EffectControl : uint8_t
	{
		EffectRemote = 0,
		ExpPedal     = 1,
	};

	enum class ControlSelect : uint8_t
	{
		NumberUp   = 0,
		NumberDown = 1,
		Assignable = 2,
	};

	enum class EffectOffMode : uint8_t
	{
		Direct = 0,
		Mute   = 1,
	};
} // namespace ol3s
} // namespace boss
