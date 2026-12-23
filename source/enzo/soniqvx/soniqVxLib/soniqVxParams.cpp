#include "soniqVxParams.h"

#include <algorithm>
#include <cstring>

namespace soniqVxLib::params
{
	// =====================================================================
	// Voice parameters (pages 6-28)
	//
	// dumpOffset is the byte offset within an 83-byte voice block.
	// For envelope pages (20-28), the offset is relative to the envelope
	// base: Env1=0, Env2=14, Env3=28. The actual voice byte offset is
	// envelopeBaseOffset(page) + dumpOffset.
	//
	// Sysex ranges verified against SD-1 ROM v4.10 parameter descriptors
	// at $C173CC and the VFX/SD-1 SysEx specification.
	// =====================================================================

	// Voice byte offset 80-81: Mod Mixer (page 6)
	static constexpr ParamDef kVoiceParams[] =
	{
		// ---- Page 6: Mod Mixer ----
		{6, 1, Scope::Voice, AccessType::LoNybble,  80,   0,  15,   0,  15, "Mod Mixer Mod Source #1"},
		{6, 2, Scope::Voice, AccessType::LoNybble,  81,   0,  15,   0,  15, "Mod Mixer Mod Source #2"},
		{6, 3, Scope::Voice, AccessType::HiNybble,  81,   0,  15,   0,  15, "Mod Mixer Scaler"},
		{6, 4, Scope::Voice, AccessType::HiNybble,  81,   0,  15,   0,  15, "Mod Mixer Scaler"},        // alias of slot 3
		{6, 5, Scope::Voice, AccessType::HiNybble,  80,   0,  15,   0,  15, "Mod Mixer Shape"},

		// ---- Pages 7-10: Wave ----
		// Slots 0-2 are common to all wave classes
		{7, 0, Scope::Voice, AccessType::FullByte,  74,   0, 167,   0, 167, "Wave Name"},
		{7, 1, Scope::Voice, AccessType::HiNybble,  75,   0,  15,   0,  15, "Wave Class"},
		{7, 2, Scope::Voice, AccessType::FullByte,  79,   0, 251,   0, 251, "Wave Delay Time"},
		// Page 7: sampled wave classes (strings, brass, bass, breath, tuned perc, perc)
		{7, 3, Scope::Voice, AccessType::FullByte,  77,   0, 127,   0, 127, "Wave Start Index"},
		{7, 4, Scope::Voice, AccessType::FullByte,  76,-127, 127,-127, 127, "Wave Velocity Start Mod"},
		{7, 5, Scope::Voice, AccessType::LoNybble,  75,   0,   1,   0,   1, "Wave Direction"},
		// Page 8: transwave class
		{8, 0, Scope::Voice, AccessType::FullByte,  74,   0, 167,   0, 167, "Wave Name"},               // same as page 7
		{8, 1, Scope::Voice, AccessType::HiNybble,  75,   0,  15,   0,  15, "Wave Class"},
		{8, 2, Scope::Voice, AccessType::FullByte,  79,   0, 251,   0, 251, "Wave Delay Time"},
		{8, 3, Scope::Voice, AccessType::FullByte,  77,   0, 127,   0, 127, "Wave Start Index"},
		{8, 4, Scope::Voice, AccessType::LoNybble,  75,   0,  15,   0,  15, "Wave Mod Source"},
		{8, 5, Scope::Voice, AccessType::FullByte,  76,-127, 127,-127, 127, "Wave Mod Amount"},
		// Page 9: waveform/inharmonic (slots 3-5 undefined)
		{9, 0, Scope::Voice, AccessType::FullByte,  74,   0, 167,   0, 167, "Wave Name"},
		{9, 1, Scope::Voice, AccessType::HiNybble,  75,   0,  15,   0,  15, "Wave Class"},
		{9, 2, Scope::Voice, AccessType::FullByte,  79,   0, 251,   0, 251, "Wave Delay Time"},
		// Page 10: multi-wave class
		{10, 0, Scope::Voice, AccessType::FullByte, 74,   0, 167,   0, 167, "Wave Name"},
		{10, 1, Scope::Voice, AccessType::HiNybble, 75,   0,  15,   0,  15, "Wave Class"},
		{10, 2, Scope::Voice, AccessType::FullByte, 79,   0, 251,   0, 251, "Wave Delay Time"},
		{10, 3, Scope::Voice, AccessType::FullByte, 77,   0, 249,   0, 249, "Loop Wave Start"},
		{10, 4, Scope::Voice, AccessType::FullByte, 76,   1, 243,   1, 243, "Loop Length"},
		{10, 5, Scope::Voice, AccessType::LoNybble, 75,   0,   1,   0,   1, "Loop Direction"},

		// ---- Page 11: Pitch ----
		{11, 0, Scope::Voice, AccessType::Computed,  42,  -4,   4,  -5,   5, "Pitch Octave"},
		{11, 1, Scope::Voice, AccessType::Computed,  42, -12,  12, -12,  12, "Pitch Semitone"},
		{11, 2, Scope::Voice, AccessType::FullByte,  43,-127, 127,-127, 127, "Pitch Fine Tune"},
		{11, 3, Scope::Voice, AccessType::LoNybble,  44,   0,   2,   0,   2, "Pitch Table"},
		{11, 4, Scope::Voice, AccessType::LoNybble,  44,   0,   2,   0,   2, "Pitch Table"},            // alias of slot 3

		// ---- Page 12: Pitch Mod ----
		{12, 1, Scope::Voice, AccessType::LoNybble,  47,   0,  15,   0,  15, "Pitch Mod Source"},
		{12, 2, Scope::Voice, AccessType::FullByte,  48, -99,  99, -99,  99, "Pitch Mod Amount"},
		{12, 3, Scope::Voice, AccessType::HiNybble,  47,   0,   5,   0,   5, "Glide Mode"},
		{12, 4, Scope::Voice, AccessType::FullByte,  45,-127, 127,-127, 127, "Pitch Env1 Mod Amount"},
		{12, 5, Scope::Voice, AccessType::FullByte,  46,-127, 127,-127, 127, "Pitch LFO Mod Amount"},

		// ---- Page 13: Filter 1 ----
		{13, 1, Scope::Voice, AccessType::FullByte,  49,   0, 127,   0, 127, "Filter #1 Cutoff"},
		{13, 2, Scope::Voice, AccessType::FullByte,  50,-127, 127,-127, 127, "Filter #1 Keyboard Tracking"},
		{13, 3, Scope::Voice, AccessType::LoNybble,  52,   0,  15,   0,  15, "Filter #1 Mod Source"},
		{13, 4, Scope::Voice, AccessType::FullByte,  53,-127, 127,-127, 127, "Filter #1 Mod Amount"},
		{13, 5, Scope::Voice, AccessType::FullByte,  51,-127, 127,-127, 127, "Filter #1 Env2 Mod Amount"},

		// ---- Page 14: Filter 2 ----
		{14, 0, Scope::Voice, AccessType::HiNybble,  52,   0,   3,   0,   3, "Filter Mode"},             // both filters; the firmware ignores page 13 slot 0
		{14, 1, Scope::Voice, AccessType::FullByte,  54,   0, 127,   0, 127, "Filter #2 Cutoff"},
		{14, 2, Scope::Voice, AccessType::FullByte,  55,-127, 127,-127, 127, "Filter #2 Keyboard Tracking"},
		{14, 3, Scope::Voice, AccessType::LoNybble,  57,   0,  15,   0,  15, "Filter #2 Mod Source"},
		{14, 4, Scope::Voice, AccessType::FullByte,  58,-127, 127,-127, 127, "Filter #2 Mod Amount"},
		{14, 5, Scope::Voice, AccessType::FullByte,  56,-127, 127,-127, 127, "Filter #2 Env2 Mod Amount"},

		// ---- Page 15: Output ----
		{15, 0, Scope::Voice, AccessType::Low7,      62,   0, 127,   0, 127, "Volume"},
		{15, 1, Scope::Voice, AccessType::LoNybble,  63,   0,  15,   0,  15, "Volume Mod Source"},
		{15, 2, Scope::Voice, AccessType::FullByte,  64,-127, 127,-127, 127, "Volume Mod Amount"},
		{15, 3, Scope::Voice, AccessType::FullByte,  59,-128, 127,-128, 127, "Keyboard Scaling"},        // -128=ZONE
		{15, 4, Scope::Voice, AccessType::FullByte,   60,  21, 108,  21, 108, "Key Range Low"},
		{15, 5, Scope::Voice, AccessType::FullByte,   61,  21, 108,  21, 108, "Key Range High"},

		// ---- Page 16: Output Pan ----
		{16, 1, Scope::Voice, AccessType::LoNybble,  67,   0,   2,   0,   2, "Output Destination"},     // 0=Dry 1=FX1 2=FX2; firmware rejects 3 (no AUX)
		{16, 2, Scope::Voice, AccessType::LoNybble,  67,   0,   2,   0,   2, "Output Destination"},     // alias of slot 1
		{16, 3, Scope::Voice, AccessType::FullByte,  65,   0, 127,   0, 127, "Pan"},
		{16, 4, Scope::Voice, AccessType::HiNybble,  63,   0,  15,   0,  15, "Pan Mod Source"},
		{16, 5, Scope::Voice, AccessType::FullByte,  66,-127, 127,-127, 127, "Pan Mod Amount"},

		// ---- Page 17: Output Gain ----
		{17, 0, Scope::Voice, AccessType::Bit7,      62,   0,   1,   0,   1, "Voice Pre-Gain Switch"},
		{17, 1, Scope::Voice, AccessType::HiNybble,  67,   0,   2,   0,   2, "Voice Priority"},
		{17, 2, Scope::Voice, AccessType::HiNybble,  67,   0,   2,   0,   2, "Voice Priority"},         // alias of slot 1
		{17, 4, Scope::Voice, AccessType::FullByte,  82,-127, 127,-127, 127, "Velocity Threshold"},
		{17, 5, Scope::Voice, AccessType::FullByte,  82,-127, 127,-127, 127, "Velocity Threshold"},     // alias of slot 4

		// ---- Page 18: LFO Rate ----
		{18, 0, Scope::Voice, AccessType::FullByte,  72,   0,  99,   0,  99, "LFO Rate"},
		{18, 1, Scope::Voice, AccessType::LoNybble,  70,   0,  15,   0,  15, "LFO Rate Mod Source"},
		{18, 2, Scope::Voice, AccessType::FullByte,  71,-127, 127,-127, 127, "LFO Rate Mod Amount"},
		{18, 3, Scope::Voice, AccessType::FullByte,  69,   0, 127,   0, 127, "LFO Depth"},
		{18, 4, Scope::Voice, AccessType::LoNybble,  68,   0,  15,   0,  15, "LFO Depth Mod Source"},
		{18, 5, Scope::Voice, AccessType::FullByte,  73,   0,  99,   0,  99, "LFO Delay"},

		// ---- Page 19: LFO Shape ----
		{19, 0, Scope::Voice, AccessType::HiNybble,  68,   0,   6,   0,   6, "LFO Waveshape"},
		{19, 1, Scope::Voice, AccessType::HiNybble,  68,   0,   6,   0,   6, "LFO Waveshape"},          // alias of slot 0
		{19, 2, Scope::Voice, AccessType::HiNybble,  70,   0,   1,   0,   1, "LFO Restart"},
		{19, 3, Scope::Voice, AccessType::FullByte,  78,   0, 127,   0, 127, "Noise Source Rate"},
		{19, 4, Scope::Voice, AccessType::FullByte,  78,   0, 127,   0, 127, "Noise Source Rate"},       // alias of slot 3
		{19, 5, Scope::Voice, AccessType::FullByte,  78,   0, 127,   0, 127, "Noise Source Rate"},       // alias of slot 3

		// ---- Pages 20-22: Envelope 1 (offsets relative to env base 0) ----
		// Page 20: Env1 Levels
		{20, 1, Scope::Voice, AccessType::FullByte,   0,   0, 127,   0, 127, "Env1 Initial Level"},
		{20, 2, Scope::Voice, AccessType::FullByte,   2,   0, 127,   0, 127, "Env1 Peak Level"},
		{20, 3, Scope::Voice, AccessType::FullByte,   4,   0, 127,   0, 127, "Env1 Breakpoint 1"},
		{20, 4, Scope::Voice, AccessType::FullByte,   6,   0, 127,   0, 127, "Env1 Breakpoint 2"},
		{20, 5, Scope::Voice, AccessType::FullByte,   8,   0, 127,   0, 127, "Env1 Sustain Level"},
		// Page 21: Env1 Times
		{21, 1, Scope::Voice, AccessType::FullByte,   1,   0,  99,   0,  99, "Env1 Attack Time"},
		{21, 2, Scope::Voice, AccessType::FullByte,   3,   0,  99,   0,  99, "Env1 Decay 1 Time"},
		{21, 3, Scope::Voice, AccessType::FullByte,   5,   0,  99,   0,  99, "Env1 Decay 2 Time"},
		{21, 4, Scope::Voice, AccessType::FullByte,   7,   0,  99,   0,  99, "Env1 Decay 3 Time"},
		{21, 5, Scope::Voice, AccessType::FullByte,   9,   0,  99,   0,  99, "Env1 Release Time"},  // the byte is -100..99, see withoutPerformanceRelease
		// Page 22: Env1 Tracking/Mode
		{22, 0, Scope::Voice, AccessType::FullByte,  12,-127, 127,-127, 127, "Env1 Keyboard Tracking"},
		{22, 1, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env1 Velocity Curve"},
		{22, 2, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env1 Velocity Curve"},    // alias of slot 1
		{22, 3, Scope::Voice, AccessType::HiNybble,  13,   0,   2,   0,   2, "Env1 Mode"},
		{22, 4, Scope::Voice, AccessType::FullByte,  10,   0, 127,   0, 127, "Env1 Level Velocity Sens"},
		{22, 5, Scope::Voice, AccessType::FullByte,  11,   0, 127,   0, 127, "Env1 Attack Velocity Sens"},

		// ---- Pages 23-25: Envelope 2 (offsets relative to env base 14) ----
		{23, 1, Scope::Voice, AccessType::FullByte,   0,   0, 127,   0, 127, "Env2 Initial Level"},
		{23, 2, Scope::Voice, AccessType::FullByte,   2,   0, 127,   0, 127, "Env2 Peak Level"},
		{23, 3, Scope::Voice, AccessType::FullByte,   4,   0, 127,   0, 127, "Env2 Breakpoint 1"},
		{23, 4, Scope::Voice, AccessType::FullByte,   6,   0, 127,   0, 127, "Env2 Breakpoint 2"},
		{23, 5, Scope::Voice, AccessType::FullByte,   8,   0, 127,   0, 127, "Env2 Sustain Level"},
		{24, 1, Scope::Voice, AccessType::FullByte,   1,   0,  99,   0,  99, "Env2 Attack Time"},
		{24, 2, Scope::Voice, AccessType::FullByte,   3,   0,  99,   0,  99, "Env2 Decay 1 Time"},
		{24, 3, Scope::Voice, AccessType::FullByte,   5,   0,  99,   0,  99, "Env2 Decay 2 Time"},
		{24, 4, Scope::Voice, AccessType::FullByte,   7,   0,  99,   0,  99, "Env2 Decay 3 Time"},
		{24, 5, Scope::Voice, AccessType::FullByte,   9,   0,  99,   0,  99, "Env2 Release Time"},
		{25, 0, Scope::Voice, AccessType::FullByte,  12,-127, 127,-127, 127, "Env2 Keyboard Tracking"},
		{25, 1, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env2 Velocity Curve"},
		{25, 2, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env2 Velocity Curve"},
		{25, 3, Scope::Voice, AccessType::HiNybble,  13,   0,   2,   0,   2, "Env2 Mode"},
		{25, 4, Scope::Voice, AccessType::FullByte,  10,   0, 127,   0, 127, "Env2 Level Velocity Sens"},
		{25, 5, Scope::Voice, AccessType::FullByte,  11,   0, 127,   0, 127, "Env2 Attack Velocity Sens"},

		// ---- Pages 26-28: Envelope 3 (offsets relative to env base 28) ----
		{26, 1, Scope::Voice, AccessType::FullByte,   0,   0, 127,   0, 127, "Env3 Initial Level"},
		{26, 2, Scope::Voice, AccessType::FullByte,   2,   0, 127,   0, 127, "Env3 Peak Level"},
		{26, 3, Scope::Voice, AccessType::FullByte,   4,   0, 127,   0, 127, "Env3 Breakpoint 1"},
		{26, 4, Scope::Voice, AccessType::FullByte,   6,   0, 127,   0, 127, "Env3 Breakpoint 2"},
		{26, 5, Scope::Voice, AccessType::FullByte,   8,   0, 127,   0, 127, "Env3 Sustain Level"},
		{27, 1, Scope::Voice, AccessType::FullByte,   1,   0,  99,   0,  99, "Env3 Attack Time"},
		{27, 2, Scope::Voice, AccessType::FullByte,   3,   0,  99,   0,  99, "Env3 Decay 1 Time"},
		{27, 3, Scope::Voice, AccessType::FullByte,   5,   0,  99,   0,  99, "Env3 Decay 2 Time"},
		{27, 4, Scope::Voice, AccessType::FullByte,   7,   0,  99,   0,  99, "Env3 Decay 3 Time"},
		{27, 5, Scope::Voice, AccessType::FullByte,   9,   0,  99,   0,  99, "Env3 Release Time"},
		{28, 0, Scope::Voice, AccessType::FullByte,  12,-127, 127,-127, 127, "Env3 Keyboard Tracking"},
		{28, 1, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env3 Velocity Curve"},
		{28, 2, Scope::Voice, AccessType::LoNybble,  13,   0,   9,   0,   9, "Env3 Velocity Curve"},
		{28, 3, Scope::Voice, AccessType::HiNybble,  13,   0,   2,   0,   2, "Env3 Mode"},
		{28, 4, Scope::Voice, AccessType::FullByte,  10,   0, 127,   0, 127, "Env3 Level Velocity Sens"},
		{28, 5, Scope::Voice, AccessType::FullByte,  11,   0, 127,   0, 127, "Env3 Attack Velocity Sens"},
	};

	// =====================================================================
	// Program global parameters (page 5)
	// dumpOffset is absolute byte offset in the 530-byte dump
	// =====================================================================
	static constexpr ParamDef kProgramGlobalParams[] =
	{
		{5, 0, Scope::ProgramGlobal, AccessType::LoNybble, 513,   0,   2,   0,   2, "Pitch Table Enable"},
		{5, 1, Scope::ProgramGlobal, AccessType::LoNybble, 513,   0,   2,   0,   2, "Pitch Table Enable"},   // alias of slot 0
		{5, 2, Scope::ProgramGlobal, AccessType::LoNybble, 515,   0,  13,   0,  13, "Program Bend Range"},   // 0-12 semitones, 13=global; firmware clamps >13
		{5, 3, Scope::ProgramGlobal, AccessType::HiNybble, 515,   0,   3,   0,   3, "Delay Multiplier"},
		{5, 4, Scope::ProgramGlobal, AccessType::FullByte, 516,   0,  99,   0,  99, "Restrike Delay Time"},
		{5, 5, Scope::ProgramGlobal, AccessType::FullByte, 514,   0,  99,   0,  99, "Glide Time"},
	};

	// =====================================================================
	// System parameters (pages 0-4) — NOT in program dump
	// dumpOffset = -1 for all, these are system-wide settings
	// =====================================================================
	static constexpr ParamDef kSystemParams[] =
	{
		// Page 0: Master 1
		{0, 0, Scope::System, AccessType::FullByte, -1, -128, 127, -128, 127, "Master Tune"},
		{0, 1, Scope::System, AccessType::FullByte, -1,    0,  15,    0,  15, "Touch"},
		{0, 2, Scope::System, AccessType::FullByte, -1,    0,  12,    0,  12, "System Bend Range"},
		{0, 4, Scope::System, AccessType::FullByte, -1,    0,   4,    0,   4, "FS1 Auxiliary Config"},
		{0, 5, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "FS2 Config"},
		// Page 1: Master 2
		{1, 1, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "Slider Mode"},
		{1, 2, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "CV Pedal Config"},
		{1, 5, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "System Pitch Table"},
		// Page 2: Master 3
		{2, 0, Scope::System, AccessType::FullByte, -1,    0, 127,    0, 127, "Max Keyboard Velocity"},
		{2, 1, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Track Naming"},
		{2, 3, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "Keyboard Naming"},
		// Page 3: MIDI Control 1
		{3, 0, Scope::System, AccessType::FullByte, -1,    0,  15,    0,  15, "MIDI Base Channel"},
		{3, 1, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI All Notes Off"},
		{3, 2, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Send Channel"},
		{3, 3, Scope::System, AccessType::FullByte, -1,    0,   4,    0,   4, "MIDI Mode"},
		{3, 4, Scope::System, AccessType::FullByte, -1,    0,   2,    0,   2, "MIDI Transpose"},
		{3, 5, Scope::System, AccessType::FullByte, -1,    0,  95,    0,  95, "MIDI External Controller"},
		// Page 4: MIDI Control 2
		{4, 0, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Loop Switch"},
		{4, 1, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Controllers Enable"},
		{4, 2, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Song Select Enable"},
		{4, 3, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI Send Start/Stop"},
		{4, 4, Scope::System, AccessType::FullByte, -1,    0,   1,    0,   1, "MIDI SysEx Enable"},
		{4, 5, Scope::System, AccessType::FullByte, -1,    0,   2,    0,   2, "MIDI Program Change"},
	};

	// =====================================================================
	// Effect parameter sets (pages 29-31)
	//
	// effectByteIdx is the index into the effect block:
	//   0-7 → dump bytes 519-526 (EffectParam1-8)
	//   8   → dump byte 527 (FX1 Mix)
	//   9   → dump byte 528 (FX2 Mix)
	//   10  → dump byte 529 (Effect Select)
	//
	// Use Parameter Change addresses, not extra soft keys that focus the same field.
	// FX1 Mix (page 29 slot 4) and FX2 Mix (page 29 slot 5) are also common.
	// =====================================================================

	static constexpr EffectParamSet kEffectParamSets[] =
	{
		// PS 0: Hall Reverb (FX types 0, 1, 6, 7)
		{0, "Hall Reverb", 9, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time"},
			{30, 5, AccessType::Low7,       3,   0, 127,   0, 127, "Early Reflection"},
			{31, 2, AccessType::HiNybble,   4,   0,   1,   0,   1, "FX2 Mode"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 1: Dynamic Reverb (FX types 2, 19)
		{1, "Dynamic Reverb", 11, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 1, AccessType::FullByte,   5,-128, 127,-128, 127, "Decay Mod Amount"},
			{30, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time"},
			{30, 3, AccessType::LoNybble,   4,   0,  11,   0,  11, "Decay Mod Source"},
			{30, 5, AccessType::Low7,       3,   0, 127,   0, 127, "Early Reflection"},
			{31, 2, AccessType::HiNybble,   4,   0,   1,   0,   1, "FX2 Mode"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 2: Multi-Voice Chorus (FX types 3, 20)
		{2, "Multi-Voice Chorus", 9, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Chorus Rate"},
			{30, 1, AccessType::Low7,       3,   0, 127,   0, 127, "Chorus Depth"},
			{30, 2, AccessType::FullByte,   7,   0, 100,   0, 100, "Chorus Delay Time"},
			{30, 3, AccessType::FullByte,   1,-128, 127,-128, 127, "Chorus Feedback"},
			{31, 2, AccessType::HiNybble,   4,   0,   1,   0,   1, "FX2 Mode"},
		}}},

		// PS 3: Chorus and Reverb (FX types 4, 8)
		{3, "Chorus and Reverb", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Chorus Rate"},
			{30, 1, AccessType::Low7,       3,   0, 127,   0, 127, "Chorus Depth"},
			{30, 2, AccessType::FullByte,   7,   0, 250,   0, 250, "Chorus Delay Time"},
			{30, 3, AccessType::FullByte,   5,-128, 127,-128, 127, "Chorus Rate Mod Amount"},
			{30, 4, AccessType::FullByte,   6,-128, 127,-128, 127, "Chorus Depth Mod Amount"},
			{30, 5, AccessType::Low7,       1,   0, 127,   0, 127, "Chorus Mix"},
			{31, 1, AccessType::HiNybble,   4,   0,   1,   0,   1, "LFO Waveshape"},
			{31, 2, AccessType::LoNybble,   4,   0,  11,   0,  11, "Chorus Mod Source"},
			{31, 5, AccessType::Bit7,       2,   0,   1,   0,   1, "Reverb HF Cut"},
		}}},

		// PS 4: Flanger and Reverb (FX types 5, 9)
		{4, "Flanger and Reverb", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Flanger Rate"},
			{30, 1, AccessType::Low7,       3,   0, 127,   0, 127, "Flanger Minimum"},
			{30, 2, AccessType::FullByte,   7,   0, 127,   0, 127, "Flanger Maximum"},
			{30, 3, AccessType::LoNybble,   4,   0,  11,   0,  11, "Flanger Rate Mod Source"},
			{30, 4, AccessType::FullByte,   6,-128, 127,-128, 127, "Flanger Min Mod Amount"},
			{30, 5, AccessType::FullByte,   5,-128, 127,-128, 127, "Flanger Max Mod Amount"},
			{31, 0, AccessType::HiNybble,   4,   0,  15,   0,  15, "Flanger Mix Level"},
			{31, 2, AccessType::FullByte,   1,-128, 127,-128, 127, "Flanger Feedback"},
			{31, 5, AccessType::Bit7,       2,   0,   1,   0,   1, "Reverb HF Cut"},
		}}},

		// PS 5: Delay and Reverb (FX types 10, 11)
		{5, "Delay and Reverb", 12, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::FullByte,   5,   0, 250,   0, 250, "Delay Time"},
			{30, 1, AccessType::FullByte,   6,-128, 127,-128, 127, "Delay Regeneration"},
			{30, 3, AccessType::FullByte,   3,-128, 127,-128, 127, "Delay Time Mod Amount"},
			{30, 4, AccessType::FullByte,   7,-128, 127,-128, 127, "Delay Regen Mod Amount"},
			{30, 5, AccessType::Low7,       2,   0, 127,   0, 127, "Delay Mix"},
			{31, 2, AccessType::LoNybble,   4,   0,  11,   0,  11, "Delay Mod Source"},
			{31, 5, AccessType::Bit7,       2,   0,   1,   0,   1, "Reverb HF Cut"},
		}}},

		// PS 6: Flanger, Delay, and Reverb (FX types 12, 13, 21)
		{6, "Flanger/Delay/Reverb", 13, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Flanger Rate"},
			{30, 1, AccessType::Low7,       3,   0, 127,   0, 127, "Flanger Minimum"},
			{30, 2, AccessType::FullByte,   7,   0, 127,   0, 127, "Flanger Maximum"},
			{30, 3, AccessType::FullByte,   1,-128, 127,-128, 127, "Flanger Feedback"},
			{31, 0, AccessType::FullByte,   5,   0, 200,   0, 200, "Delay Time"},
			{31, 1, AccessType::FullByte,   6,-128, 127,-128, 127, "Delay Regeneration"},
			{31, 2, AccessType::FullByte,   4,   0, 127,   0, 127, "Delay Mix"},
			{31, 5, AccessType::Bit7,       2,   0,   1,   0,   1, "Reverb HF Cut"},
		}}},

		// PS 7: Rotary Speaker Simulator (FX type 14)
		{7, "Rotary Speaker", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   7,   0, 250,   0, 250, "Delay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::FullByte,   5,   0,  99,   0,  99, "Rotor Speed Low"},
			{30, 1, AccessType::FullByte,   6,   0,  99,   0,  99, "Rotor Speed High"},
			{30, 2, AccessType::Bit7,       2,   0,   1,   0,   1, "Lo-Rotor Switch"},
			{30, 4, AccessType::LoNybble,   4,   0,  11,   0,  11, "Rotor Speed Mod Source"},
			{30, 5, AccessType::HiNybble,   4,   0,   2,   0,   2, "Motor Mode"},
			{31, 0, AccessType::FullByte,   0,   0, 100,   0, 100, "Feedback Lag"},
			{31, 2, AccessType::FullByte,   3,-128, 127,-128, 127, "Delay Repeats"},
			{31, 3, AccessType::FullByte,   1,-128, 127,-128, 127, "Feedback Lag Amount"},
			{31, 5, AccessType::Low7,       2,   0, 127,   0, 127, "Stereo Width"},
		}}},

		// PS 8: Hall and Room Reverb (FX types 15, 16)
		{8, "Hall and Room Reverb", 12, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 1, AccessType::Low7,       7,   0, 127,   0, 127, "Diffusion"},
			{30, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time"},
			{30, 4, AccessType::Low7,       3,   0, 127,   0, 127, "Early Reflection Level"},
			{30, 5, AccessType::FullByte,   6,   0, 200,   0, 200, "Early Reflection Time"},
			{31, 3, AccessType::FullByte,   5,-128, 127,-128, 127, "Low Frequency Decay"},
			{31, 2, AccessType::HiNybble,   4,   0,   1,   0,   1, "FX2 Mode"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 9: Gated and Room Reverb (FX type 17)
		{9, "Gated and Room Reverb", 12, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::FullByte,   3,   0, 200,   0, 200, "Gate Time"},
			{30, 1, AccessType::Low7,       4,   0, 100,   0, 100, "Slope"},
			{30, 2, AccessType::Low7,       6,   0, 127,   0, 127, "Threshold"},
			{30, 4, AccessType::FullByte,   7,   0, 200,   0, 200, "Pre-delay Time"},
			{30, 5, AccessType::FullByte,   5,   0, 200,   0, 200, "Release Time"},
			{31, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time 2"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 10: Rotary Speaker with Distortion (FX type 18)
		{10, "Rotary Speaker + Distortion", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   7,   0, 250,   0, 250, "Delay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::FullByte,   5,   0,  99,   0,  99, "Rotor Speed Low"},
			{30, 1, AccessType::FullByte,   6,   0,  99,   0,  99, "Rotor Speed High"},
			{30, 2, AccessType::HiNybble,   2,   0,  15,   0,  15, "Overdrive"},
			{30, 4, AccessType::LoNybble,   4,   0,  11,   0,  11, "Rotor Speed Mod Source"},
			{30, 5, AccessType::HiNybble,   4,   0,   2,   0,   2, "Motor Mode"},
			{31, 0, AccessType::FullByte,   0,   0, 100,   0, 100, "Feedback Lag"},
			{31, 2, AccessType::FullByte,   3,-128, 127,-128, 127, "Delay Repeats"},
			{31, 3, AccessType::FullByte,   1,-128, 127,-128, 127, "Feedback Lag Amount"},
			{31, 5, AccessType::LoNybble,   2,   0,  15,   0,  15, "Low Rotor Volume"},
		}}},

		// PS 11: Phaser and Reverb (FX type 23)
		{11, "Phaser and Reverb", 12, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::Low7,       0,   0, 127,   0, 127, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Phaser Rate"},
			{30, 1, AccessType::Low7,       5,   0, 127,   0, 127, "Phaser Depth"},
			{30, 2, AccessType::Low7,       7,   0, 127,   0, 127, "Phaser Center Frequency"},
			{30, 5, AccessType::FullByte,   6,-128, 127,-128, 127, "Feedback Amount"},
			{31, 2, AccessType::Low7,       4,   0, 127,   0, 127, "Reverb Detune Amount"},
			{31, 4, AccessType::Low7,       3,   0, 127,   0, 127, "HF Bandwidth"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 12: Filter, Distortion, Chorus and Reverb (FX type 24)
		{12, "Filter/Dist/Chorus/Reverb", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::Low7,       0,   0, 127,   0, 127, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 1, AccessType::HiNybble,   4,   0,  15,   0,  15, "LPF Resonance"},
			{30, 2, AccessType::Low7,       6,   0, 127,   0, 127, "Distortion Amount"},
			{30, 3, AccessType::FullByte,   2,   0, 127,   0, 127, "LPF Cutoff Frequency"},
			{30, 4, AccessType::LoNybble,   4,   0,  11,   0,  11, "Filter Cutoff Mod Source"},
			{30, 5, AccessType::FullByte,   7,-128, 127,-128, 127, "Filter Cutoff Mod Amount"},
			{31, 0, AccessType::HiNybble,   5,   0,  15,   0,  15, "Chorus Rate"},
			{31, 2, AccessType::Low7,       1,   0, 127,   0, 127, "Dist/Chorus Mix Ratio"},
			{31, 3, AccessType::Low7,       3,   0, 127,   0, 127, "Chorus Depth"},
			{31, 5, AccessType::LoNybble,   5,   0,  15,   0,  15, "Reverb HF Bandwidth"},
		}}},

		// PS 13: Detuned Hall Reverb (FX type 25)
		{13, "Detuned Hall Reverb", 11, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 1, AccessType::Low7,       7,   0, 127,   0, 127, "Diffusion"},
			{30, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time"},
			{31, 1, AccessType::FullByte,   5,-128, 127,-128, 127, "Low Frequency Decay"},
			{31, 2, AccessType::Low7,       4,   0, 127,   0, 127, "Reverb Detune Amount"},
			{31, 4, AccessType::Low7,       3,   0, 127,   0, 127, "HF Bandwidth"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
		}}},

		// PS 14: Plate Reverb (FX type 26)
		{14, "Plate Reverb", 9, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::Low7,       0,   0, 127,   0, 127, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 1, AccessType::Low7,       7,   0, 127,   0, 127, "Diffusion"},
			{30, 2, AccessType::FullByte,   2,   0, 250,   0, 250, "Pre-delay Time"},
			{31, 5, AccessType::FullByte,   1,   0,  99,   0,  99, "HF Damping"},
			{31, 4, AccessType::Low7,       3,   0, 127,   0, 127, "HF Bandwidth"},
		}}},

		// PS 15: DIST+CHORUS+REVB addresses overdrive instead of waveshape.
		{15, "Distortion/Chorus/Reverb", 14, {{
			{29, 0, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 1, AccessType::FullByte,  10,   0,  26,   0,  26, "Effect Type"},
			{29, 2, AccessType::FullByte,   0,   0,  99,   0,  99, "Decay Time"},
			{29, 4, AccessType::FullByte,   8,   0, 127,   0, 127, "FX1 Mix"},
			{29, 5, AccessType::FullByte,   9,   0, 127,   0, 127, "FX2 Mix"},
			{30, 0, AccessType::Low7,       2,   0,  99,   0,  99, "Chorus Rate"},
			{30, 1, AccessType::Low7,       3,   0, 127,   0, 127, "Chorus Depth"},
			{30, 2, AccessType::FullByte,   7,   0, 250,   0, 250, "Chorus Delay Time"},
			{30, 3, AccessType::FullByte,   5,-128, 127,-128, 127, "Chorus Rate Mod Amount"},
			{30, 4, AccessType::FullByte,   6,-128, 127,-128, 127, "Chorus Depth Mod Amount"},
			{30, 5, AccessType::Low7,       1,   0, 127,   0, 127, "Chorus Mix"},
			{31, 2, AccessType::LoNybble,   4,   0,  11,   0,  11, "Chorus Mod Source"},
			{31, 3, AccessType::HiNybble,   4,   0,  15,   0,  15, "Overdrive Level"},
			{31, 5, AccessType::Bit7,       2,   0,   1,   0,   1, "Reverb HF Cut"},
		}}},
	};

	// =====================================================================
	// Effect type → parameter set mapping + default values
	// Extracted from SD-1 ROM v4.10 at $C10F7A (16 bytes per entry)
	// =====================================================================
	static constexpr EffectTypeInfo kEffectTypeInfos[] =
	{
		{ 0,  0, "LARGE.HALL.REVRB",   {{ 80,  40, 100,  13,   0,   0,   0,   0,  64,  32}}},
		{ 1,  0, "ROOM.REVERB.1",      {{ 40,  50,  75,  77,   0,   0,   0,   0,  64,  32}}},
		{ 2,  1, "DYNAMIC.REVERB",     {{ 55,  15,  50,  64,   2, 127,   0,   0,  64,  32}}},
		{ 3,  2, "8-VOICE.CHORUS.1",   {{  0,  26,  20,  26,   0,  50,   0,  20,  96,  64}}},
		{ 4,  3, "CHORUS+REVERB.1",    {{ 60,  64,  18,  26,   5,   0,   0,  20,  32,  32}}},
		{ 5,  4, "FLANGER+REVERB.1",   {{ 50, 160,  20,  30, 133,   0,   0,  40,  32,  32}}},
		{ 6,  0, "SMALL.HALL.REVRB",   {{ 60,  35,  70,  35,   0,   0,   0,   0,  64,  32}}},
		{ 7,  0, "ROOM.REVERB.2",      {{ 30,  20, 140, 103,   0,   0,   0,   0,  64,  32}}},
		{ 8,  3, "CHORUS+REVERB.2",    {{ 60,  64,  30,   5,   5,   0,   0,  20,  32,  32}}},
		{ 9,  4, "FLANGER+REVERB.2",   {{ 50, 160,  35,  80, 128,   0, 218,  80,  64,  32}}},
		{10,  5, "DELAY+REVERB.1",     {{ 50,  40,  32,   0,   2, 100,   0, 127,  32,  32}}},
		{11,  5, "DELAY+REVERB.2",     {{ 50,  40,  32,   0,   5, 250,  26,   0,  32,  32}}},
		{12,  6, "FLANGE+DLY+REV.1",   {{ 50, 192,  30,  40,  64, 100,   0,  60,  32,  32}}},
		{13,  6, "FLANGE+DLY+REV.2",   {{ 50, 160,  50,  50,  13, 200,  64, 100,  32,  32}}},
		{14,  7, "ROTO-SPKR+DELAY",    {{ 20,   0, 255,  19,   5,  15,  90, 120,   7,  39}}},
		{15,  8, "CONCERT.REVERB",     {{ 55,  40,  50,  13,   0,   0,  30,  75,  64,  32}}},
		{16,  8, "WARM.CHAMBER",       {{ 20,  40,   0,  25,   0,  15,  30,  90,  64,  32}}},
		{17,  9, "GATED+ROOM.VERBS",   {{ 50,  40,   0,  25,  90,  25,   4,   0,  64,  32}}},
		{18, 10, "DIRTY-ROTO+DELAY",   {{ 20, 240, 102,  25,  42,  10,  90, 120,   5,  39}}},
		{19,  1, "DYNAMIC.HALL",       {{ 10,  15,  50,  64,   2,  58,   0,   0,  64,  32}}},
		{20,  2, "8-VOICE.CHORUS.2",   {{  0, 160,  10,  32,   0,  50,   0, 100,  64,  64}}},
		{21,  6, "DLY+FLANGE+REV.3",   {{ 50, 154, 178,  60,  32, 100,  64,  80,  32,  32}}},
		{22, 15, "DIST+CHORUS+REVB",   {{ 60,  64,  18,  26, 197,   0,   0,  20,  32,  32}}},
		{23, 11, "PHASER+REVERB",      {{ 60,   5,  20, 127,  20,  48, 192,  36,  32,  32}}},
		{24, 12, "LPF+DIST+CHO+REV",  {{ 75,  64,  10,   7, 146,  63,  48,  48,  32,  32}}},
		{25, 13, "WARM.HALL.REVERB",   {{ 48,  12,  10, 115,  20,  12,   0,  75,  32,  32}}},
		{26, 14, "PLATE.REVERB",       {{ 72,   0,   0, 127,  20,   0,   0,  75,  32,  32}}},
	};

	// =====================================================================
	// Table accessors
	// =====================================================================

	const ParamDef* getVoiceParams(size_t& count)
	{
		count = sizeof(kVoiceParams) / sizeof(kVoiceParams[0]);
		return kVoiceParams;
	}

	const ParamDef* getProgramGlobalParams(size_t& count)
	{
		count = sizeof(kProgramGlobalParams) / sizeof(kProgramGlobalParams[0]);
		return kProgramGlobalParams;
	}

	const ParamDef* getSystemParams(size_t& count)
	{
		count = sizeof(kSystemParams) / sizeof(kSystemParams[0]);
		return kSystemParams;
	}

	const EffectParamSet* getEffectParamSets(size_t& count)
	{
		count = sizeof(kEffectParamSets) / sizeof(kEffectParamSets[0]);
		return kEffectParamSets;
	}

	const EffectTypeInfo* getEffectTypeInfos(size_t& count)
	{
		count = sizeof(kEffectTypeInfos) / sizeof(kEffectTypeInfos[0]);
		return kEffectTypeInfos;
	}

	// =====================================================================
	// Lookup helpers
	// =====================================================================

	const ParamDef* findParam(uint8_t page, uint8_t slot)
	{
		// Search voice params first
		for (const auto& p : kVoiceParams)
		{
			if (p.page == page && p.slot == slot)
				return &p;
		}
		// Then program global
		for (const auto& p : kProgramGlobalParams)
		{
			if (p.page == page && p.slot == slot)
				return &p;
		}
		// Then system
		for (const auto& p : kSystemParams)
		{
			if (p.page == page && p.slot == slot)
				return &p;
		}
		return nullptr;
	}

	const EffectTypeInfo* findEffectTypeInfo(uint8_t effectType)
	{
		if (effectType >= sizeof(kEffectTypeInfos) / sizeof(kEffectTypeInfos[0]))
			return nullptr;
		return &kEffectTypeInfos[effectType];
	}

	const EffectParamSet* findEffectParamSet(uint8_t effectType)
	{
		const auto* info = findEffectTypeInfo(effectType);
		if (!info)
			return nullptr;

		for (const auto& ps : kEffectParamSets)
		{
			if (ps.paramSetId == info->paramSetId)
				return &ps;
		}
		return nullptr;
	}

	bool isReleaseTime(const uint8_t page, const uint8_t slot)
	{
		return slot == 5 && (page == 21 || page == 24 || page == 27);
	}

	int16_t withoutPerformanceRelease(const uint8_t page, const uint8_t slot, const int16_t value)
	{
		if (!isReleaseTime(page, slot) || value >= 0)
			return value;
		return static_cast<int16_t>(value + 100);
	}

	bool isLoadOnly(uint8_t page, uint8_t slot, int16_t value)
	{
		// The panel stores up to ±71 semitones, but the octave command stops at ±4.
		if (page == 11 && slot == 0) return value < -4 || value > 4;
		if (page == 11 && (slot == 3 || slot == 4)) return true; // Pitch Table (byte 44)
		if (page == 15 && (slot == 4 || slot == 5)) return true; // Volume-Fade key zone low/high (bytes 60/61) Firmware bug??
		return false;
	}

	const EffectParamDef* findEffectParam(uint8_t effectType, uint8_t page, uint8_t slot)
	{
		const auto* ps = findEffectParamSet(effectType);
		if (!ps)
			return nullptr;

		for (uint8_t i = 0; i < ps->paramCount; ++i)
		{
			if (ps->params[i].page == page && ps->params[i].slot == slot)
				return &ps->params[i];
		}
		return nullptr;
	}

	bool selectsSplitFx2(uint8_t effectType, uint8_t page, uint8_t slot, int16_t value)
	{
		if (page != 31 || slot != 2 || value != 1)
			return false;
		const auto* field = findEffectParam(effectType, page, slot);
		return field && field->access == AccessType::HiNybble && field->effectByteIdx == 4;
	}

	// =====================================================================
	// Byte-level read/write helpers
	// =====================================================================

	namespace
	{
		int16_t readByte(const uint8_t* dump, int offset, AccessType access, bool isSigned = false)
		{
			const uint8_t raw = dump[offset];
			switch (access)
			{
			case AccessType::FullByte:
				// Signed params store a two's-complement byte (verified against the
				// SD-1 firmware: a param-change value of -64 = 0xFFC0 lands as byte
				// 0xC0). Sign-extend so the UI value matches the firmware.
				return isSigned ? static_cast<int16_t>(static_cast<int8_t>(raw)) : raw;
			case AccessType::LoNybble:
				return raw & 0x0F;
			case AccessType::HiNybble:
				return (raw >> 4) & 0x0F;
			case AccessType::Bit7:
				return (raw >> 7) & 0x01;
			case AccessType::Low7:
				return raw & 0x7F;
			case AccessType::Word:
				return static_cast<int16_t>((dump[offset] << 8) | dump[offset + 1]);
			default:
				return raw;
			}
		}

		void writeByte(uint8_t* dump, int offset, AccessType access, int16_t value)
		{
			switch (access)
			{
			case AccessType::FullByte:
				dump[offset] = static_cast<uint8_t>(value & 0xFF);
				break;
			case AccessType::LoNybble:
				dump[offset] = static_cast<uint8_t>((dump[offset] & 0xF0) | (value & 0x0F));
				break;
			case AccessType::HiNybble:
				dump[offset] = static_cast<uint8_t>((dump[offset] & 0x0F) | ((value & 0x0F) << 4));
				break;
			case AccessType::Bit7:
				dump[offset] = static_cast<uint8_t>((dump[offset] & 0x7F) | ((value & 0x01) << 7));
				break;
			case AccessType::Low7:
				dump[offset] = static_cast<uint8_t>((dump[offset] & 0x80) | (value & 0x7F));
				break;
			case AccessType::Word:
				dump[offset] = static_cast<uint8_t>((value >> 8) & 0xFF);
				dump[offset + 1] = static_cast<uint8_t>(value & 0xFF);
				break;
			default:
				dump[offset] = static_cast<uint8_t>(value & 0xFF);
				break;
			}
		}

		// Compute absolute dump byte for a voice parameter
		int voiceDumpOffset(const ParamDef& p, uint8_t voiceIndex)
		{
			if (voiceIndex >= kVoiceCount)
				return -1;

			int voiceBase = voiceIndex * static_cast<int>(kVoiceSize);
			int byteOffset = p.dumpOffset;

			// Envelope pages: descriptor offset is relative to envelope base
			if (p.page >= 20 && p.page <= 28)
				byteOffset += envelopeBaseOffset(p.page);

			return voiceBase + byteOffset;
		}
	}

	// =====================================================================
	// Public read/write functions
	// =====================================================================

	int getDumpByteOffset(uint8_t page, uint8_t slot, uint8_t voiceIndex, uint8_t effectType)
	{
		// Effect pages
		if (page >= 29 && page <= 31)
		{
			const auto* ep = findEffectParam(effectType, page, slot);
			if (!ep || ep->effectByteIdx < 0)
				return -1;
			return 519 + ep->effectByteIdx;
		}

		// Non-effect pages
		const auto* p = findParam(page, slot);
		if (!p)
			return -1;

		switch (p->scope)
		{
		case Scope::System:
			return -1;  // not in program dump
		case Scope::ProgramGlobal:
			return p->dumpOffset;  // already absolute
		case Scope::Voice:
			return voiceDumpOffset(*p, voiceIndex);
		default:
			return -1;
		}
	}

	int16_t readFromDump(const uint8_t* dump, uint8_t page, uint8_t slot,
	                     uint8_t voiceIndex, uint8_t effectType)
	{
		// Effect pages
		if (page >= 29 && page <= 31)
		{
			const auto* ep = findEffectParam(effectType, page, slot);
			if (!ep)
				return 0;
			const int absOffset = 519 + ep->effectByteIdx;
			return readByte(dump, absOffset, ep->access, ep->displayMin < 0);
		}

		const auto* p = findParam(page, slot);
		if (!p || p->scope == Scope::System)
			return 0;

		// Special case: Pitch Octave/Semitone (page 11 slots 0,1).
		// Byte 42 ("PitchRootKey") is a SIGNED transpose = octave*12 + semitone
		// (verified against the SD-1 firmware: octave 0->byte 5, 1->17, -1->-7).
		if (p->access == AccessType::Computed && p->page == 11)
		{
			const int absOff = voiceIndex * static_cast<int>(kVoiceSize) + 42;
			const int rootKey = static_cast<int8_t>(dump[absOff]);
			const int octave = rootKey / 12;
			if (slot == 0) // octave
				return static_cast<int16_t>(std::clamp(octave, -5, 5));
			return static_cast<int16_t>(rootKey - octave * 12); // signed remainder, as on the panel
		}

		int absOff;
		if (p->scope == Scope::ProgramGlobal)
			absOff = p->dumpOffset;
		else
			absOff = voiceDumpOffset(*p, voiceIndex);

		if (absOff < 0)
			return 0;

		// the release byte is signed even though its range here is not
		const bool isSigned = p->displayMin < 0 || isReleaseTime(page, slot);
		return withoutPerformanceRelease(page, slot, readByte(dump, absOff, p->access, isSigned));
	}

	bool writeToDump(uint8_t* dump, uint8_t page, uint8_t slot, int16_t value,
	                 uint8_t voiceIndex, uint8_t effectType)
	{
		// Effect pages
		if (page >= 29 && page <= 31)
		{
			const auto* ep = findEffectParam(effectType, page, slot);
			if (!ep || value < ep->sysexMin || value > ep->sysexMax)
				return false;
			const int absOffset = 519 + ep->effectByteIdx;
			writeByte(dump, absOffset, ep->access, value);
			return true;
		}

		const auto* p = findParam(page, slot);
		if (!p || p->scope == Scope::System)
			return false;

		// Special case: Pitch Octave/Semitone — recompose the signed transpose
		// byte 42 = octave*12 + semitone (see readFromDump).
		if (p->access == AccessType::Computed && p->page == 11)
		{
			const int absOff = voiceIndex * static_cast<int>(kVoiceSize) + 42;
			const int rootKey = static_cast<int8_t>(dump[absOff]);
			const int octave = rootKey / 12;
			const int semitone = rootKey - octave * 12;
			const int newRoot = (slot == 0) ? value * 12 + semitone   // set octave
			                                : octave * 12 + value;     // set semitone
			dump[absOff] = static_cast<uint8_t>(std::clamp(newRoot, -71, 71));
			return true;
		}

		int absOff;
		if (p->scope == Scope::ProgramGlobal)
			absOff = p->dumpOffset;
		else
			absOff = voiceDumpOffset(*p, voiceIndex);

		if (absOff < 0)
			return false;

		writeByte(dump, absOff, p->access, value);
		return true;
	}

	bool writeToProgram(uint8_t* dump, const uint8_t page, const uint8_t slot, const int16_t value, const uint8_t voiceIndex)
	{
		// A wave from a different class also changes the class and resets the
		// class-specific controls. Within a class the firmware preserves them.
		if (page >= 7 && page <= 10 && slot <= 1)
		{
			if (voiceIndex >= kVoiceCount || value < 0 || value >= (slot ? 16 : waveClassStart.back()))
				return false;
			auto* wave = dump + voiceIndex * kVoiceSize + 74;
			const auto cls = slot ? value : std::upper_bound(waveClassStart.begin(), waveClassStart.end(), value) - waveClassStart.begin() - 1;
			if ((wave[1] >> 4) != cls)
			{
				wave[0] = static_cast<uint8_t>(waveClassStart[cls]);
				wave[1] = static_cast<uint8_t>(cls << 4);
				wave[2] = cls == static_cast<int>(WaveClass::MultiWave) ? 4 : 0;
				wave[3] = 0;
			}
			if (slot == 0)
				wave[0] = static_cast<uint8_t>(value);
			return true;
		}

		// Selecting an algorithm replaces all eight parameters and both sends.
		// Loading a program dump, in contrast, keeps the patch's own values.
		if (page == 29 && slot <= 1)
		{
			if (value < 0 || value >= static_cast<int>(EffectType::Count))
				return false;
			auto* type = dump + static_cast<size_t>(ProgramGlobalParam::EffectSelect);
			const auto& preset = kEffectTypeInfos[value];
			std::copy(preset.defaults.begin(), preset.defaults.end(), type - preset.defaults.size());
			*type = preset.effectType;
			return true;
		}

		if (page >= 29 && page <= 31)
			return writeToDump(dump, page, slot, value, 0, dump[static_cast<size_t>(ProgramGlobalParam::EffectSelect)]);

		if (page == static_cast<uint8_t>(ParamPage::SelectVoice))
		{
			if (slot >= kVoiceCount)
				return false;
			auto& voices = dump[static_cast<size_t>(ProgramGlobalParam::PressureAndPatch1)];
			const auto bit = static_cast<uint8_t>(1 << slot);
			voices = static_cast<uint8_t>(value > 0 ? voices | bit : voices & ~bit);
			return true;
		}

		return writeToDump(dump, page, slot, value, voiceIndex);
	}
}
