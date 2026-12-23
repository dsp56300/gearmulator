#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "synthLib/midiTypes.h"

namespace nova
{
	enum class SysexByte : uint8_t
	{
		// Example: f0 00 20 29 01 21 ...
		StartOfSysex = 0xf0,			// byte 0
		ManufacturerIdA = 0x00,			// byte 1
		ManufacturerIdB = 0x20,			// byte 2
		ManufacturerIdC = 0x29,			// byte 3
		NovaFamily = 0x01,				// byte 4
		SynthSn2Rack = 0x24,			// byte 5
		SynthSn2Keyboard5Oct = 0x22,
		SynthNovaKeyboard4Oct = 0x23,
		SynthNova = 0x21,
		SynthSn1 = 0x20,
		DeviceIdOmni = 0x7f,			// byte 6
	};

	// Sysex message type (byte 7)
	enum class SysexMessageType : uint8_t
	{
		ProgramDumpToBuffer          = 0x00,   // Program main dump (286 data bytes)
		ArpPatternDump               = 0x02,
		SingleProgramRequest         = 0x03,
		AllProgramsRequest           = 0x04,
		PerformanceDump              = 0x05,   // Performance main dump (372 data = 20 hdr + 8x44 parts)
		DrumMapDump                  = 0x06,
		SinglePerformanceDump        = 0x07,
		SinglePerformanceRequest     = 0x08,
		AllPerformancesRequest       = 0x09,
		SingleArpPatternDump         = 0x0A,
		SingleArpPatternRequest      = 0x0D,
		AllArpPatternsRequest        = 0x0E,
		GlobalDump                   = 0x0F,   // Global parameters dump (281 bytes)
		GlobalParametersRequest      = 0x10,
		TotalDataRequest             = 0x11,
		BankRequest                  = 0x12,
		GlobalDumpExtended           = 0x15,   // Global extended dump (297 bytes)
		PerformanceArpDump           = 0x1B,   // Arp block of a performance bundle (16 data bytes)
		ProgramDumpExtended          = 0x1E,   // Program extended dump (88 data bytes)
		PerformanceDumpExtended      = 0x20,   // Performance extended dump (464 data bytes)
	};

	// Bank IDs for SysexMessageType::BankRequest (byte 8)
	enum class SysexBank : uint8_t
	{
		PerfBankA        = 0x01,
		PerfBankB        = 0x02,
		PerfBankC        = 0x03,
		PerfBankD        = 0x04,
		ProgBankA        = 0x05,
		ProgBankB        = 0x06,
		ProgBankC        = 0x07,
		ProgBankD        = 0x08,
		ProgBankE        = 0x09,
		ProgBankF        = 0x0A,
		ProgBankG        = 0x0B,
		ProgBankH        = 0x0C,
		// 0x0D unused
		// 0x0E unused
		ArpBankUserU     = 0x0F,
		ArpBankUserV     = 0x10,   // NOTE: overlaps with DrumMapA in bank request context
		ArpBankUserW     = 0x11,   // NOTE: overlaps with DrumMapB in bank request context
		DrumMapA         = 0x10,
		DrumMapB         = 0x11,
		DrumMapC         = 0x12,
		DrumMapD         = 0x13,
		DrumMapE         = 0x14,
		DrumMapF         = 0x15,
		DrumMapG         = 0x16,
		DrumMapH         = 0x17,
	};

	// MIDI Bank Select LSB (CC32) values that select a playing bank (manual OS2.0 p.166). The MSB (CC0) is
	// unused and a Bank Select LSB is always followed immediately by a Program Change. These are NOT the
	// SysexBank dump-request bytes above (e.g. Drum Map a is CC32 18 here, but bank-request byte 0x10).
	enum class BankSelectLsb : uint8_t
	{
		PerfBankA = 1,     // 1-4   Performance banks A-D
		ProgBankA = 5,     // 5-12  Program banks A-H
		DrumMapA  = 18,    // 18-25 Drum Maps a-h
	};

	// Sysex buffer info (byte 8 for program/performance dumps)
	enum class SysexBuffer : uint8_t
	{
		PerfPart1        = 0x00,
		PerfPart2        = 0x01,
		PerfPart3        = 0x02,
		PerfPart4        = 0x03,
		PerfPart5        = 0x04,
		PerfPart6        = 0x05,
		PerfPart7        = 0x06,
		PerfPart8        = 0x07,
		ProgramMode      = 0x08,
		AutoDetect       = 0x09,
	};

	// Sysex structure constants
	// Sysex byte indices
	namespace SysexIndex
	{
		constexpr size_t StartOfSysex          = 0;
		constexpr size_t ManufacturerA         = 1;
		constexpr size_t ManufacturerB         = 2;
		constexpr size_t ManufacturerC         = 3;
		constexpr size_t Family                = 4;
		constexpr size_t Model                 = 5;
		constexpr size_t Channel               = 6;
		constexpr size_t MessageType            = 7;
		constexpr size_t Buffer                = 8;    // for program dumps (first data byte for perf/global)
	}

	namespace Sysex
	{
		constexpr size_t HeaderSize            = 8;    // F0 00 20 29 01 [model] [ch] [msgtype]
		constexpr size_t ProgramMainSysexSize  = 296;  // header(9 with buffer) + 286 data + F7
		constexpr size_t ProgramExtSysexSize   = 98;   // header(9) + 88 data + F7
		constexpr size_t ProgramMainDataSize   = 286;
		constexpr size_t ProgramExtDataSize    = 88;
		constexpr size_t ProgramDataStart      = 9;    // data offset (header + buffer byte)
		constexpr size_t PerfDataStart         = 8;    // no buffer byte
		constexpr size_t GlobalDataStart       = 8;    // no buffer byte (same as performance)
		constexpr size_t PerfHdrSize           = 20;   // performance header (name + flags)
		constexpr size_t PerfPartSize          = 44;   // per-part data size
		constexpr size_t PerfPartCount         = 8;
		constexpr size_t PerfMainSysexSize     = HeaderSize + PerfHdrSize + PerfPartCount * PerfPartSize + 1;	// 381
		constexpr size_t PerfArpSysexSize      = 25;   // header(8) + 16 data + F7
		constexpr size_t PerfExtSysexSize      = 473;  // header(8) + 464 data + F7
		constexpr size_t LcdColumns            = 22;
		constexpr size_t LcdCharCount          = 44;   // 2 x 22 characters

		// Markers inside a serialized State (non-commercial manufacturer ID 0x7D). The front panel - LCD, LEDs and
		// keys - talks in the framework's format instead, see synthLib::fp
		constexpr uint8_t InternalManufacturerId = 0x7d;
		constexpr uint8_t CmdModeState           = 0x03;  // the program/performance mode flag
		constexpr uint8_t CmdDrumMapState        = 0x05;  // the drum map program mode plays
		// Drum map format: F0 7D 05 [map a-h: 0-7] [slot 0-49] [MIDI channel it is selected on] F7

		// Novation sysex header bytes
		constexpr uint8_t ManufacturerA        = 0x00;
		constexpr uint8_t ManufacturerB        = 0x20;
		constexpr uint8_t ManufacturerC        = 0x29;
		constexpr uint8_t NovaFamily           = 0x01;

		inline bool isNovationHeader(const uint8_t* _data, size_t _size)
		{
			return _size >= 5 && _data[0] == 0xf0 &&
				_data[1] == ManufacturerA && _data[2] == ManufacturerB &&
				_data[3] == ManufacturerC && _data[4] == NovaFamily;
		}

		inline bool isValidModel(uint8_t _model)
		{
			return _model == static_cast<uint8_t>(SysexByte::SynthSn2Rack) ||
				_model == static_cast<uint8_t>(SysexByte::SynthSn2Keyboard5Oct) ||
				_model == static_cast<uint8_t>(SysexByte::SynthNova) ||
				_model == static_cast<uint8_t>(SysexByte::SynthNovaKeyboard4Oct) ||
				_model == static_cast<uint8_t>(SysexByte::SynthSn1);
		}

		inline std::vector<uint8_t> buildRequest(SysexMessageType _msgType)
		{
			return {0xf0, ManufacturerA, ManufacturerB, ManufacturerC, NovaFamily,
				static_cast<uint8_t>(SysexByte::SynthSn2Rack), 0x00,
				static_cast<uint8_t>(_msgType), 0xf7};
		}
	}

	// Global dump data offsets (relative to data start at byte 8)
	// Decoded by GlobalDumpAnalyzer automated testing
	namespace GlobalDumpOffset
	{
		constexpr size_t Mode                  = 0;   // 0x00 = Program mode
		constexpr size_t MasterTune            = 2;   // 0x00-0x7F, center=0x40
		constexpr size_t BreathPedalRemap      = 3;
		constexpr size_t ArpTransposeRefNote   = 5;   // default 0x3C (middle C)
		constexpr size_t MidiClock             = 6;   // 0x69=Internal, 0x6A=External
		constexpr size_t MasterVolume          = 7;   // CC97 MasterVolumeLevel, 0x00-0x7F, default 0x7F (max).
		constexpr size_t UserPatternEditSelect = 8;
		constexpr size_t FavouritesEditLoc     = 9;
		constexpr size_t FavouritesProgramNum  = 17;
	}

	// Global extended dump offsets (relative to data start at byte 8). Several hold bit-fields shared by
	// more than one param — see the (mask,shift) noted by each.
	namespace GlobalExtDumpOffset
	{
		constexpr size_t BreathMode            = 2;    // bits 4-5 (mask 0x03, shift 4)
		constexpr size_t PedalSw3              = 12;   // full byte, absolute packed value (base 12)
		constexpr size_t KnobMode              = 14;   // bit 4
		constexpr size_t VelocitySensing       = 14;   // bit 3, INVERTED (Hard=1, Soft=0)
		constexpr size_t TxFlags               = 16;   // bit 0 = FinderDemos, bit 1 = GlobalProgramChangeTx, bit 2 = GlobalControllersTx
		constexpr size_t SysexTxDelay          = 19;
		constexpr size_t TempDisplayDuration   = 20;
		constexpr size_t FavouritesProgramNum  = 33;
	}

	// Performance part offsets (relative to part base).
	// NOTE: some fields are not what their name suggests: Output (3) and SustainMode (4) hold absolute packed-NRPN values (Output base 98 = PartOutputs1And2;
	// SustainMode base 77); VelocityCurve (7) uses only the low nibble; Transpose (5) is a direct byte;
	// Level (11) is NOT ProgramLevelInPerformanceMode (meaning TBD). Used: Output, Transpose, Detune,
	// RangeLow/High, PolyFlags, FxBlock, decoded SustainMode/VelocityCurve.
	namespace PerfPartOffset
	{
		constexpr size_t ProgramNumber         = 0;
		constexpr size_t ProgramBank           = 1;
		constexpr size_t Channel               = 2;
		constexpr size_t Output                = 3;
		constexpr size_t SustainMode           = 4;
		constexpr size_t Transpose             = 5;
		constexpr size_t Detune                = 6;
		constexpr size_t VelocityCurve         = 7;
		constexpr size_t RangeLow              = 8;
		constexpr size_t RangeHigh             = 9;
		constexpr size_t PolyFlags             = 10;
		constexpr size_t Level                 = 11;
		constexpr size_t FxBlock               = 12;   // 32-byte effects block (12-43), same layout as program FX (bytes 254-285)
	}

	// Per-part block layout of the performance extended dump (0x20): 8 x 40 bytes from PerfDataStart, each
	// starting with the 16-byte extended effects block (the program's extended FX, ProgramFxBlock::Ext*).
	namespace PerfPartExtOffset
	{
		constexpr size_t PartSize              = 40;
		constexpr size_t FxBlock               = 0;    // 16-byte extended effects block (0-15)
	}

	// The effects block as it sits in the program dump: 32 bytes in the main dump plus a 16-byte extended
	// half in the 0x1E dump. The performance carries the same two blocks a second time for every part
	// (PerfPartOffset::FxBlock / PerfPartExtOffset::FxBlock). A part draws its effects from exactly one of
	// the two copies - its own, or its program's - selected by the Part-FX flag (PolyFlags bit 6). See the
	// manual (p.122): "In Program Mode, the Program effects buffer is always used".
	namespace ProgramFxBlock
	{
		constexpr uint16_t MainFirst           = 254;
		constexpr uint16_t MainLast            = 285;
		constexpr uint16_t ExtFirst            = 56;
		constexpr uint16_t ExtLast             = 71;
	}

	enum class MidiController : uint8_t
	{
	    BankSelectMSB = 0,
	    ModulationWheel = 1,
	    BreathController = 2,
	    ArpPatternSelect = 3,
	    RingMod2x3MixLevel = 4,
	    PortamentoTime = 5,
	    DataEntry = 6,
	    PartProgramVolume = 7,
	    EffectsConfigMorphAmount = 8,
	    ArpSpeed = 9,
	    Pan = 10,
	    Osc1FineTune = 11,
	    Osc3FineTune = 12,
	    Osc1Soften = 13,
	    Osc2Soften = 14,
	    Osc3Soften = 15,
	    LFO1Speed = 16,
	    LFO1Delay = 17,
	    LFO2Speed = 18,
	    LFO2Delay = 19,
	    Osc1PitchEnv2 = 20,
	    Osc1PitchLFO1 = 21,
	    Osc1PulseWidth = 22,
	    Osc2FineTune = 23,
	    NoiseSoften = 24,
	    Osc2PitchEnv2 = 25,
	    Osc2PitchLFO1 = 26,
	    Osc2PulseWidth = 27,
	    Osc1MixLevel = 28,
	    Osc2MixLevel = 29,
	    NoiseMixLevel = 30,
	    RingMod1x3MixLevel = 31,
	    BankSelectLSB = 32,
	    Osc3MixLevel = 33,
	    FilterTracking = 34,
	    FilterFreqLFO2 = 35,
	    Osc1MixEnv2 = 36,
	    Osc2MixEnv2 = 37,
	    Osc3MixEnv2 = 38,
	    NoiseMixEnv2 = 39,
	    Osc3PitchEnv2 = 40,
	    Osc3PitchLFO1 = 41,
	    Osc3PulseWidth = 42,
	    Osc1WidthEnv2 = 43,
	    Osc2WidthEnv2 = 44,
	    Osc3WidthEnv2 = 45,
	    Osc1WidthLFO1 = 46,
	    Osc2WidthLFO1 = 47,
	    Osc3WidthLFO1 = 48,
	    Osc1Sync = 49,
	    Osc2Sync = 50,
	    Osc3Sync = 51,
	    Osc1SyncEnv2 = 52,
	    Osc2SyncEnv2 = 53,
	    Osc3SyncEnv2 = 54,
	    Osc1SyncLFO1 = 55,
	    Osc2SyncLFO1 = 56,
	    Osc3SyncLFO1 = 57,
	    DistortionModWheelDepth = 58,
	    FilterFreqEnv3 = 59,
	    FilterFreqLFO1 = 60,
	    Osc1SoftenEnv2 = 61,
	    Osc2SoftenEnv2 = 62,
	    Osc3SoftenEnv2 = 63,
	    SustainArpLatch = 64,
	    ArpLatch = 65,
	    Osc1PitchEnv3 = 66,
	    Osc2PitchEnv3 = 67,
	    Osc3PitchEnv3 = 68,
	    Osc1WidthLFO2 = 69,
	    Osc2WidthLFO2 = 70,
	    Osc3WidthLFO2 = 71,
	    FilterResEnv2 = 72,
	    FilterResLFO1 = 73,
	    Env3Delay = 74,
	    Env3Attack = 75,
	    Env3Decay = 76,
	    Env3Sustain = 77,
	    Env3Release = 78,
	    Env3Velocity = 79,
	    LFO1SpeedEnv3 = 80,
	    LFO2SpeedEnv3 = 81,
	    LFO1Offset = 82,
	    LFO2Offset = 83,
	    ReverbModWheelDepth = 84,
	    FilterResEnv3 = 85,
	    FilterResLFO2 = 86,
	    ChorusSpeed = 87,
	    ChorusModDepth = 88,
	    ChorusFeedback = 89,
	    DistortionLevel = 90,
	    ReverbSendLevel = 91,
	    DelaySendLevel = 92,
	    ChorusSendLevel = 93,
	    ChorusModWheelDepth = 94,
	    ReverbDecay = 95,
	    ReverbHFDamp = 96,
	    MasterVolumeLevel = 97,
	    NRPNSelectLSB = 98,
	    NRPNSelectMSB = 99,
	    ReverbTypeEarlyRefLevel = 100,	// Bits 0-2 = Early Ref Level, Bits 3-6 = Reverb Type
	    DelayTime = 101,
	    DelayFeedback = 102,
	    DelayHFDamp = 103,
	    FilterOverdrive = 104,
	    FilterCutoffFreq = 105,
	    FilterResonance = 106,
	    FilterFreqEnv2 = 107,
	    Env1Attack = 108,
	    Env1Decay = 109,
	    Env1Sustain = 110,
	    Env1Release = 111,
	    Env1Velocity = 112,
	    Env2Delay = 113,
	    Env2Attack = 114,
	    Env2Decay = 115,
	    Env2Sustain = 116,
	    Env2Release = 117,
	    Env2Velocity = 118,
	    DelayModWheelDepth = 119,
	    AllSoundOff = 120,
	    ResetControllers = 121,
	    LocalControl = 122,
	    AllNotesOff = 123,
		// 124-127 are also AllNotesOff
		None = 0xff
	};

	enum class NRPN : uint16_t
	{
	    MultiPurposePackedNRPN0                = 0x0000, // LSB: 0, MSB: 0, Description: Multi purpose packed NRPN
	    MultiPurposePackedNRPN1                = 0x0001, // LSB: 1, MSB: 0, Description: Multi purpose packed NRPN
	    Osc1ModKnobLFO2Pitch                   = 0x0002, // LSB: 2, MSB: 0, Description: Osc 1 Mod knob LFO 2 pitch
	    Osc1ModKnobWhPitch                     = 0x0003, // LSB: 3, MSB: 0, Description: Osc 1 Mod knob Wh pitch
	    Osc1ModKnobEnv3Width                   = 0x0004, // LSB: 4, MSB: 0, Description: Osc 1 Mod knob Env 3 width
	    Osc1ModKnobWhWidth                     = 0x0005, // LSB: 5, MSB: 0, Description: Osc 1 Mod knob Wh width
	    Osc1ModKnobEnv3Sync                    = 0x0006, // LSB: 6, MSB: 0, Description: Osc 1 Mod knob Env 3 sync
	    Osc1ModKnobLFO2Sync                    = 0x0007, // LSB: 7, MSB: 0, Description: Osc 1 Mod knob LFO 2 sync
	    Osc1ModKnobWhSync                      = 0x0008, // LSB: 8, MSB: 0, Description: Osc 1 Mod knob Wh sync
	    Osc1ModKnobEnv3Hardness                = 0x0009, // LSB: 9, MSB: 0, Description: Osc 1 Mod knob Env 3 hardness
	    Osc1ModKnobLFO1Hardness                = 0x000A, // LSB: 10, MSB: 0, Description: Osc 1 Mod knob LFO 1 hardness
	    Osc1ModKnobLFO2Hardness                = 0x000B, // LSB: 11, MSB: 0, Description: Osc 1 Mod knob LFO 2 hardness
	    Osc1ModKnobWhHardness                  = 0x000C, // LSB: 12, MSB: 0, Description: Osc 1 Mod knob Wh hardness
	    Osc1ModKnobEnv3Mix                     = 0x000D, // LSB: 13, MSB: 0, Description: Osc 1 Mod knob Env 3 mix
	    Osc1ModKnobLFO1Mix                     = 0x000E, // LSB: 14, MSB: 0, Description: Osc 1 Mod knob LFO 1 mix
	    Osc1ModKnobLFO2Mix                     = 0x000F, // LSB: 15, MSB: 0, Description: Osc 1 Mod knob LFO 2 mix
	    Osc1ModKnobWhMix                       = 0x0010, // LSB: 16, MSB: 0, Description: Osc 1 Mod knob Wh mix
	    Osc1ManKnobPitch                       = 0x0011, // LSB: 17, MSB: 0, Description: Osc 1 Man knob pitch
	    Osc2ModKnobLFO2Pitch                   = 0x0012, // LSB: 18, MSB: 0, Description: Osc 2 Mod knob LFO 2 pitch
	    Osc2ModKnobWhPitch                     = 0x0013, // LSB: 19, MSB: 0, Description: Osc 2 Mod knob Wh pitch
	    Osc2ModKnobEnv3Width                   = 0x0014, // LSB: 20, MSB: 0, Description: Osc 2 Mod knob Env 3 width
	    Osc2ModKnobWhWidth                     = 0x0015, // LSB: 21, MSB: 0, Description: Osc 2 Mod knob Wh width
	    Osc2ModKnobEnv3Sync                    = 0x0016, // LSB: 22, MSB: 0, Description: Osc 2 Mod knob Env 3 sync
	    Osc2ModKnobLFO2Sync                    = 0x0017, // LSB: 23, MSB: 0, Description: Osc 2 Mod knob LFO 2 sync
	    Osc2ModKnobWhSync                      = 0x0018, // LSB: 24, MSB: 0, Description: Osc 2 Mod knob Wh sync
	    Osc2ModKnobEnv3Hardness                = 0x0019, // LSB: 25, MSB: 0, Description: Osc 2 Mod knob Env 3 hardness
	    Osc2ModKnobLFO1Hardness                = 0x001A, // LSB: 26, MSB: 0, Description: Osc 2 Mod knob LFO 1 hardness
	    Osc2ModKnobLFO2Hardness                = 0x001B, // LSB: 27, MSB: 0, Description: Osc 2 Mod knob LFO 2 hardness
	    Osc2ModKnobWhHardness                  = 0x001C, // LSB: 28, MSB: 0, Description: Osc 2 Mod knob Wh hardness
	    Osc2ModKnobEnv3Mix                     = 0x001D, // LSB: 29, MSB: 0, Description: Osc 2 Mod knob Env 3 mix
	    Osc2ModKnobLFO1Mix                     = 0x001E, // LSB: 30, MSB: 0, Description: Osc 2 Mod knob LFO 1 mix
	    Osc2ModKnobLFO2Mix                     = 0x001F, // LSB: 31, MSB: 0, Description: Osc 2 Mod knob LFO 2 mix
	    Osc2ModKnobWhMix                       = 0x0020, // LSB: 32, MSB: 0, Description: Osc 2 Mod knob Wh mix
	    Osc2ManKnobPitch                       = 0x0021, // LSB: 33, MSB: 0, Description: Osc 2 Man knob pitch
	    Osc3ModKnobLFO2Pitch                   = 0x0022, // LSB: 34, MSB: 0, Description: Osc 3 Mod knob LFO 2 pitch
	    Osc3ModKnobWhPitch                     = 0x0023, // LSB: 35, MSB: 0, Description: Osc 3 Mod knob Wh pitch
	    Osc3ModKnobEnv3Width                   = 0x0024, // LSB: 36, MSB: 0, Description: Osc 3 Mod knob Env 3 width
	    Osc3ModKnobWhWidth                     = 0x0025, // LSB: 37, MSB: 0, Description: Osc 3 Mod knob Wh width
	    Osc3ModKnobEnv3Sync                    = 0x0026, // LSB: 38, MSB: 0, Description: Osc 3 Mod knob Env3 sync
	    Osc3ModKnobLFO2Sync                    = 0x0027, // LSB: 39, MSB: 0, Description: Osc 3 Mod knob LFO 2 sync
	    Osc3ModKnobWhSync                      = 0x0028, // LSB: 40, MSB: 0, Description: Osc 3 Mod knob Wh sync
	    Osc3ModKnobEnv3Hardness                = 0x0029, // LSB: 41, MSB: 0, Description: Osc 3 Mod knob Env 3 hardness
	    Osc3ModKnobLFO1Hardness                = 0x002A, // LSB: 42, MSB: 0, Description: Osc 3 Mod knob LFO 1 hardness
	    Osc3ModKnobLFO2Hardness                = 0x002B, // LSB: 43, MSB: 0, Description: Osc 3 Mod knob LFO 2 hardness
	    Osc3ModKnobWhHardness                  = 0x002C, // LSB: 44, MSB: 0, Description: Osc 3 Mod knob Wh hardness
	    Osc3ModKnobEnv3Mix                     = 0x002D, // LSB: 45, MSB: 0, Description: Osc 3 Mod knob Env 3 mix
	    Osc3ModKnobLFO1Mix                     = 0x002E, // LSB: 46, MSB: 0, Description: Osc 3 Mod knob LFO 1 mix
	    Osc3ModKnobLFO2Mix                     = 0x002F, // LSB: 47, MSB: 0, Description: Osc 3 Mod knob LFO 2 mix
	    Osc3ModKnobWhMix                       = 0x0030, // LSB: 48, MSB: 0, Description: Osc 3 Mod knob Wh mix
	    Osc3ManKnobPitch                       = 0x0031, // LSB: 49, MSB: 0, Description: Osc 3 Man knob pitch
	    ModKnobEnv2Mix1x3                      = 0x0032, // LSB: 50, MSB: 0, Description: 1*3 Mod knob Env 2 mix
	    ModKnobEnv3Mix1x3                      = 0x0033, // LSB: 51, MSB: 0, Description: 1*3 Mod knob Env 3 mix
	    ModKnobLFO1Mix1x3                      = 0x0034, // LSB: 52, MSB: 0, Description: 1*3 Mod knob LFO 1 mix
	    ModKnobLFO2Mix1x3                      = 0x0035, // LSB: 53, MSB: 0, Description: 1*3 Mod knob LFO 2 mix
	    ModKnobWhMix1x3                        = 0x0036, // LSB: 54, MSB: 0, Description: 1*3 Mod knob Wh mix
	    ModKnobEnv2Mix2x3                      = 0x0037, // LSB: 55, MSB: 0, Description: 2*3 Mod knob Env 2 mix
	    ModKnobEnv3Mix2x3                      = 0x0038, // LSB: 56, MSB: 0, Description: 2*3 Mod knob Env 3 mix
	    ModKnobLFO1Mix2x3                      = 0x0039, // LSB: 57, MSB: 0, Description: 2*3 Mod knob LFO 1 mix
	    ModKnobLFO2Mix2x3                      = 0x003A, // LSB: 58, MSB: 0, Description: 2*3 Mod knob LFO 2 mix
	    ModKnobWhMix2x3                        = 0x003B, // LSB: 59, MSB: 0, Description: 2*3 Mod knob Wh mix
	    NoiseModKnobEnv2Hardness               = 0x003C, // LSB: 60, MSB: 0, Description: Noise Mod knob Env 2 hardness
	    NoiseModKnobEnv3Hardness               = 0x003D, // LSB: 61, MSB: 0, Description: Noise Mod knob Env 3 hardness
	    NoiseModKnobLFO1Hardness               = 0x003E, // LSB: 62, MSB: 0, Description: Noise Mod knob LFO 1 hardness
	    NoiseModKnobLFO2Hardness               = 0x003F, // LSB: 63, MSB: 0, Description: Noise Mod knob LFO 2 hardness
	    NoiseModKnobWhHardness                 = 0x0040, // LSB: 64, MSB: 0, Description: Noise Mod knob Wh hardness
	    NoiseModKnobEnv3Mix                    = 0x0041, // LSB: 65, MSB: 0, Description: Noise Mod knob Env 3 mix
	    NoiseModKnobLFO1Mix                    = 0x0042, // LSB: 66, MSB: 0, Description: Noise Mod knob LFO 1 mix
	    NoiseModKnobLFO2Mix                    = 0x0043, // LSB: 67, MSB: 0, Description: Noise Mod knob LFO 2 mix
	    NoiseModKnobWhMix                      = 0x0044, // LSB: 68, MSB: 0, Description: Noise Mod knob Wh mix
	    Osc1WhLFO1Intensity                    = 0x0045, // LSB: 69, MSB: 0, Description: Osc 1 Wh LFO 1 intensity
	    Osc2WhLFO1Intensity                    = 0x0046, // LSB: 70, MSB: 0, Description: Osc 2 Wh LFO 1 intensity
	    Osc3WhLFO1Intensity                    = 0x0047, // LSB: 71, MSB: 0, Description: Osc 3 Wh LFO 1 intensity
	    Osc1AftertouchLFO1Intensity            = 0x0048, // LSB: 72, MSB: 0, Description: Osc 1 Aftertouch LFO 1 intensity
	    Osc2AftertouchLFO1Intensity            = 0x0049, // LSB: 73, MSB: 0, Description: Osc 2 Aftertouch LFO 1 intensity
	    Osc3AftertouchLFO1Intensity            = 0x004A, // LSB: 74, MSB: 0, Description: Osc 3 Aftertouch LFO 1 intensity
	    Osc1SyncFormantWidth                   = 0x004B, // LSB: 75, MSB: 0, Description: Osc 1 Sync formant width
	    Osc2SyncFormantWidth                   = 0x004C, // LSB: 76, MSB: 0, Description: Osc 2 Sync formant width
	    Osc3SyncFormantWidth                   = 0x004D, // LSB: 77, MSB: 0, Description: Osc 3 Sync formant width
	    Osc1KeySync                            = 0x004E, // LSB: 78, MSB: 0, Description: Osc 1 Key sync
	    Osc2KeySync                            = 0x004F, // LSB: 79, MSB: 0, Description: Osc 2 Key sync
	    Osc3KeySync                            = 0x0050, // LSB: 80, MSB: 0, Description: Osc 3 Key sync
	    Osc1SyncSkew                           = 0x0051, // LSB: 81, MSB: 0, Description: Osc 1 Sync skew
	    Osc2SyncSkew                           = 0x0052, // LSB: 82, MSB: 0, Description: Osc 2 Sync skew
	    Osc3SyncSkew                           = 0x0053, // LSB: 83, MSB: 0, Description: Osc 3 Sync skew
	    MultiPurposePackedNRPN84               = 0x0054, // LSB: 84, MSB: 0, Description: Multi purpose packed NRPN
	    LFO1SpeedAftertouchDepth               = 0x0055, // LSB: 85, MSB: 0, Description: LFO 1 Speed Aftertouch depth
	    LFO2SpeedAftertouchDepth               = 0x0056, // LSB: 86, MSB: 0, Description: LFO 2 Speed Aftertouch depth
	    FilterModKnobWhFrequency               = 0x0057, // LSB: 87, MSB: 0, Description: Filter Mod knob Wh frequency
	    FilterModKnobWhResonance               = 0x0058, // LSB: 88, MSB: 0, Description: Filter Mod knob Wh resonance
	    FilterFrequencyWhLFO2Intensity         = 0x0059, // LSB: 89, MSB: 0, Description: Filter frequency Wh LFO 2 intensity
	    FilterResonanceWhLFO2Intensity         = 0x005A, // LSB: 90, MSB: 0, Description: Filter resonance Wh LFO 2 intensity
	    FilterFrequencyAftertouchLFO2Intensity = 0x005B, // LSB: 91, MSB: 0, Description: Filter frequency Aftertouch LFO 2 intensity
	    FilterResonanceAftertouchLFO2Intensity = 0x005C, // LSB: 92, MSB: 0, Description: Filter resonance Aftertouch LFO 2 intensity
	    FilterAftertouchFrequency              = 0x005D, // LSB: 93, MSB: 0, Description: Filter Aftertouch frequency
	    FilterAftertouchResonance              = 0x005E, // LSB: 94, MSB: 0, Description: Filter Aftertouch resonance
	    CombFilterFrequency                    = 0x005F, // LSB: 95, MSB: 0, Description: Comb filter frequency
	    CombFilterBoost                        = 0x0060, // LSB: 96, MSB: 0, Description: Comb filter boost
	    EffectsDryLevel                        = 0x0061, // LSB: 97, MSB: 0, Description: Effects dry level
	    PanningSpeed                           = 0x0062, // LSB: 98, MSB: 0, Description: Panning speed
	    PanningDepth                           = 0x0063, // LSB: 99, MSB: 0, Description: Panning depth
	    MultiPurposePackedNRPN100              = 0x0064, // LSB: 100, MSB: 0, Description: Multi purpose packed NRPN
	    DelayWidth                             = 0x0065, // LSB: 101, MSB: 0, Description: Delay width
	    VocoderBalance                         = 0x0066, // LSB: 102, MSB: 0, Description: Vocoder balance [*]
	    LFO1SpeedWhDepth                       = 0x0067, // LSB: 103, MSB: 0, Description: LFO 1 speed Wh depth
	    LFO2SpeedWhDepth                       = 0x0068, // LSB: 104, MSB: 0, Description: LFO 2 speed Wh depth
	    Env1Wh                                 = 0x0069, // LSB: 105, MSB: 0, Description: Env 1 Wh
	    Env1Aftertouch                         = 0x006A, // LSB: 106, MSB: 0, Description: Env 1 Aftertouch
	    EQTreble                               = 0x006B, // LSB: 107, MSB: 0, Description: EQ treble
	    EQBass                                 = 0x006C, // LSB: 108, MSB: 0, Description: EQ bass
	    MultiPurposePackedNRPN109              = 0x006D, // LSB: 109, MSB: 0, Description: Multi purpose packed NRPN
	    MultiPurposePackedNRPN110              = 0x006E, // LSB: 110, MSB: 0, Description: Multi purpose packed NRPN
	    PartSemitoneDetune                     = 0x006F, // LSB: 111, MSB: 0, Description: Part semitone detune
	    PartCentsDetune                        = 0x0070, // LSB: 112, MSB: 0, Description: Part cents detune
	    MultiPurposePackedNRPN113              = 0x0071, // LSB: 113, MSB: 0, Description: Multi purpose packed NRPN
	    PartRangeHighestNote                   = 0x0072, // LSB: 114, MSB: 0, Description: Part range highest note
	    PartRangeLowestNote                    = 0x0073, // LSB: 115, MSB: 0, Description: Part range lowest note
	    GlobalMasterTune                       = 0x0074, // LSB: 116, MSB: 0, Description: Global master tune [*]
	    BreathPedalCC02RemapOption             = 0x0075, // LSB: 117, MSB: 0, Description: Breath / Pedal CC02 remap option [*]
	    ArpRealtimeTransposeChannel            = 0x0076, // LSB: 118, MSB: 0, Description: Arp realtime transpose channel [*]
	    ArpRealtimeTransposeRefNote            = 0x0077, // LSB: 119, MSB: 0, Description: Arp realtime transpose ref note [*]
	    FavouritesMapEditLocation              = 0x0078, // LSB: 120, MSB: 0, Description: Favourites map edit location [*]
	    FavouritesMapProgramNumber             = 0x0079, // LSB: 121, MSB: 0, Description: Favourites map program number [*]
	    UserPatternNumberEditSelect            = 0x007A, // LSB: 122, MSB: 0, Description: User pattern number edit select [*]
	    UserPatternEditStep                    = 0x007B, // LSB: 123, MSB: 0, Description: User pattern edit step [*]
	    UserPatternEditNoteValue               = 0x007C, // LSB: 124, MSB: 0, Description: User pattern edit note value [*]
	    UserPatternEditVelocityValue           = 0x007D, // LSB: 125, MSB: 0, Description: User pattern edit velocity value [*]
	    UserPatternEditNumberOfSteps           = 0x007E, // LSB: 126, MSB: 0, Description: User pattern edit no. of steps [*]
	    FilterQNormalise                       = 0x007F, // LSB: 127, MSB: 0, Description: Filter Q normalise
											   
	    LFO1SoftenAmount                       = 0x0178, // LSB: 120, MSB: 1, Description: LFO 1 soften amount
	    LFO2SoftenAmount                       = 0x0278, // LSB: 120, MSB: 2, Description: LFO 2 soften amount
	    ProgramLevelInPerformanceMode          = 0x0378, // LSB: 120, MSB: 3, Description: Program level (in Performance Mode)
	    ArpTransZoneLowestNote                 = 0x0478, // LSB: 120, MSB: 4, Description: Arp trans zone lowest note [*]
	    ArpTransZoneHighestNote                = 0x0578, // LSB: 120, MSB: 5, Description: Arp trans zone highest note [*]
	    UnisonDetune                           = 0x0678, // LSB: 120, MSB: 6, Description: Unison detune
	    FMOnOffOptionsForEachButton            = 0x0778, // LSB: 120, MSB: 7, Description: FM on / off options for each button
	    Env1KeyTracking                        = 0x0878, // LSB: 120, MSB: 8, Description: Env 1 key tracking
	    Env2KeyTracking                        = 0x0978, // LSB: 120, MSB: 9, Description: Env 2 key tracking
	    Env3KeyTracking                        = 0x0A78, // LSB: 120, MSB: 10, Description: Env 3 key tracking
	    EffectsBypass                          = 0x0B78, // LSB: 120, MSB: 11, Description: Effects bypass
	    ArpTransZoneActive                     = 0x0C78, // LSB: 120, MSB: 12, Description: Arp trans zone active [*]
	    SpecialFilterWidth                     = 0x0D78, // LSB: 120, MSB: 13, Description: Special filter width
	    VCODrift                               = 0x0E78, // LSB: 120, MSB: 14, Description: VCO drift
	    NotCurrentlyUsed15                     = 0x0F78, // LSB: 120, MSB: 15, Description: Not Currently Used
	    ExternalPart1SemitoneTranspose         = 0x1078, // LSB: 120, MSB: 16, Description: External Part 1 semitone transpose [*]
	    ExternalPart2SemitoneTranspose         = 0x1178, // LSB: 120, MSB: 17, Description: External Part 2 semitone transpose [*]
	    ExternalPart3SemitoneTranspose         = 0x1278, // LSB: 120, MSB: 18, Description: External Part 3 semitone transpose [*]
	    ExternalPart4SemitoneTranspose         = 0x1378, // LSB: 120, MSB: 19, Description: External Part 4 semitone transpose [*]
	    ExternalPart5SemitoneTranspose         = 0x1478, // LSB: 120, MSB: 20, Description: External Part 5 semitone transpose [*]
	    ExternalPart6SemitoneTranspose         = 0x1578, // LSB: 120, MSB: 21, Description: External Part 6 semitone transpose [*]
	    ExternalPart7SemitoneTranspose         = 0x1678, // LSB: 120, MSB: 22, Description: External Part 7 semitone transpose [*]
	    ExternalPart8SemitoneTranspose         = 0x1778, // LSB: 120, MSB: 23, Description: External Part 8 semitone transpose [*]
	    ExternalPart1VelocityLowestValue       = 0x1878, // LSB: 120, MSB: 24, Description: External Part 1 velocity lowest value [*]
	    ExternalPart2VelocityLowestValue       = 0x1978, // LSB: 120, MSB: 25, Description: External Part 2 velocity lowest value [*]
	    ExternalPart3VelocityLowestValue       = 0x1A78, // LSB: 120, MSB: 26, Description: External Part 3 velocity lowest value [*]
	    ExternalPart4VelocityLowestValue       = 0x1B78, // LSB: 120, MSB: 27, Description: External Part 4 velocity lowest value [*]
	    ExternalPart5VelocityLowestValue       = 0x1C78, // LSB: 120, MSB: 28, Description: External Part 5 velocity lowest value [*]
	    ExternalPart6VelocityLowestValue       = 0x1D78, // LSB: 120, MSB: 29, Description: External Part 6 velocity lowest value [*]
	    ExternalPart7VelocityLowestValue       = 0x1E78, // LSB: 120, MSB: 30, Description: External Part 7 velocity lowest value [*]
	    ExternalPart8VelocityLowestValue       = 0x1F78, // LSB: 120, MSB: 31, Description: External Part 8 velocity lowest value [*]
	    ExternalPart1VelocityHighestValue      = 0x2078, // LSB: 120, MSB: 32, Description: External Part 1 velocity highest value [*]
	    ExternalPart2VelocityHighestValue      = 0x2178, // LSB: 120, MSB: 33, Description: External Part 2 velocity highest value [*]
	    ExternalPart3VelocityHighestValue      = 0x2278, // LSB: 120, MSB: 34, Description: External Part 3 velocity highest value [*]
	    ExternalPart4VelocityHighestValue      = 0x2378, // LSB: 120, MSB: 35, Description: External Part 4 velocity highest value [*]
	    ExternalPart5VelocityHighestValue      = 0x2478, // LSB: 120, MSB: 36, Description: External Part 5 velocity highest value [*]
	    ExternalPart6VelocityHighestValue      = 0x2578, // LSB: 120, MSB: 37, Description: External Part 6 velocity highest value [*]
	    ExternalPart7VelocityHighestValue      = 0x2678, // LSB: 120, MSB: 38, Description: External Part 7 velocity highest value [*]
	    ExternalPart8VelocityHighestValue      = 0x2778, // LSB: 120, MSB: 39, Description: External Part 8 velocity highest value [*]
	    ExternalPart1Channel                   = 0x2878, // LSB: 120, MSB: 40, Description: External Part 1 channel [*]
	    ExternalPart2Channel                   = 0x2978, // LSB: 120, MSB: 41, Description: External Part 2 channel [*]
	    ExternalPart3Channel                   = 0x2A78, // LSB: 120, MSB: 42, Description: External Part 3 channel [*]
	    ExternalPart4Channel                   = 0x2B78, // LSB: 120, MSB: 43, Description: External Part 4 channel [*]
	    ExternalPart5Channel                   = 0x2C78, // LSB: 120, MSB: 44, Description: External Part 5 channel [*]
	    ExternalPart6Channel                   = 0x2D78, // LSB: 120, MSB: 45, Description: External Part 6 channel [*]
	    ExternalPart7Channel                   = 0x2E78, // LSB: 120, MSB: 46, Description: External Part 7 channel [*]
	    ExternalPart8Channel                   = 0x2F78, // LSB: 120, MSB: 47, Description: External Part 8 channel [*]
	    ExternalPart1RangeHighestNote          = 0x3078, // LSB: 120, MSB: 48, Description: External Part 1 range highest note [*]
	    ExternalPart2RangeHighestNote          = 0x3178, // LSB: 120, MSB: 49, Description: External Part 2 range highest note [*]
	    ExternalPart3RangeHighestNote          = 0x3278, // LSB: 120, MSB: 50, Description: External Part 3 range highest note [*]
	    ExternalPart4RangeHighestNote          = 0x3378, // LSB: 120, MSB: 51, Description: External Part 4 range highest note [*]
	    ExternalPart5RangeHighestNote          = 0x3478, // LSB: 120, MSB: 52, Description: External Part 5 range highest note [*]
	    ExternalPart6RangeHighestNote          = 0x3578, // LSB: 120, MSB: 53, Description: External Part 6 range highest note [*]
	    ExternalPart7RangeHighestNote          = 0x3678, // LSB: 120, MSB: 54, Description: External Part 7 range highest note [*]
	    ExternalPart8RangeHighestNote          = 0x3778, // LSB: 120, MSB: 55, Description: External Part 8 range highest note [*]
	    ExternalPart1RangeLowestNote           = 0x3878, // LSB: 120, MSB: 56, Description: External Part 1 range lowest note [*]
	    ExternalPart2RangeLowestNote           = 0x3978, // LSB: 120, MSB: 57, Description: External Part 2 range lowest note [*]
	    ExternalPart3RangeLowestNote           = 0x3A78, // LSB: 120, MSB: 58, Description: External Part 3 range lowest note [*]
	    ExternalPart4RangeLowestNote           = 0x3B78, // LSB: 120, MSB: 59, Description: External Part 4 range lowest note [*]
	    ExternalPart5RangeLowestNote           = 0x3C78, // LSB: 120, MSB: 60, Description: External Part 5 range lowest note [*]
	    ExternalPart6RangeLowestNote           = 0x3D78, // LSB: 120, MSB: 61, Description: External Part 6 range lowest note [*]
	    ExternalPart7RangeLowestNote           = 0x3E78, // LSB: 120, MSB: 62, Description: External Part 7 range lowest note [*]
	    ExternalPart8RangeLowestNote           = 0x3F78, // LSB: 120, MSB: 63, Description: External Part 8 range lowest note [*]
	    ExternalPart1MIDITxOptions             = 0x4078, // LSB: 120, MSB: 64, Description: External Part 1 MIDI Tx options [*]
	    ExternalPart2MIDITxOptions             = 0x4178, // LSB: 120, MSB: 65, Description: External Part 2 MIDI Tx options [*]
	    ExternalPart3MIDITxOptions             = 0x4278, // LSB: 120, MSB: 66, Description: External Part 3 MIDI Tx options [*]
	    ExternalPart4MIDITxOptions             = 0x4378, // LSB: 120, MSB: 67, Description: External Part 4 MIDI Tx options [*]
	    ExternalPart5MIDITxOptions             = 0x4478, // LSB: 120, MSB: 68, Description: External Part 5 MIDI Tx options [*]
	    ExternalPart6MIDITxOptions             = 0x4578, // LSB: 120, MSB: 69, Description: External Part 6 MIDI Tx options [*]
	    ExternalPart7MIDITxOptions             = 0x4678, // LSB: 120, MSB: 70, Description: External Part 7 MIDI Tx options [*]
	    ExternalPart8MIDITxOptions             = 0x4778, // LSB: 120, MSB: 71, Description: External Part 8 MIDI Tx options [*]
	    ExternalPart1ProgramNumber             = 0x4878, // LSB: 120, MSB: 72, Description: External Part 1 Program no. [*]
	    ExternalPart2ProgramNumber             = 0x4978, // LSB: 120, MSB: 73, Description: External Part 2 Program no. [*]
	    ExternalPart3ProgramNumber             = 0x4A78, // LSB: 120, MSB: 74, Description: External Part 3 Program no. [*]
	    ExternalPart4ProgramNumber             = 0x4B78, // LSB: 120, MSB: 75, Description: External Part 4 Program no. [*]
	    ExternalPart5ProgramNumber             = 0x4C78, // LSB: 120, MSB: 76, Description: External Part 5 Program no. [*]
	    ExternalPart6ProgramNumber             = 0x4D78, // LSB: 120, MSB: 77, Description: External Part 6 Program no. [*]
	    ExternalPart7ProgramNumber             = 0x4E78, // LSB: 120, MSB: 78, Description: External Part 7 Program no. [*]
	    ExternalPart8ProgramNumber             = 0x4F78, // LSB: 120, MSB: 79, Description: External Part 8 Program no. [*]
	    ExternalPart1BankLSB                   = 0x5078, // LSB: 120, MSB: 80, Description: External Part 1 Bank LSB [*]
	    ExternalPart2BankLSB                   = 0x5178, // LSB: 120, MSB: 81, Description: External Part 2 Bank LSB [*]
	    ExternalPart3BankLSB                   = 0x5278, // LSB: 120, MSB: 82, Description: External Part 3 Bank LSB [*]
	    ExternalPart4BankLSB                   = 0x5378, // LSB: 120, MSB: 83, Description: External Part 4 Bank LSB [*]
	    ExternalPart5BankLSB                   = 0x5478, // LSB: 120, MSB: 84, Description: External Part 5 Bank LSB [*]
	    ExternalPart6BankLSB                   = 0x5578, // LSB: 120, MSB: 85, Description: External Part 6 Bank LSB [*]
	    ExternalPart7BankLSB                   = 0x5678, // LSB: 120, MSB: 86, Description: External Part 7 Bank LSB [*]
	    ExternalPart8BankLSB                   = 0x5778, // LSB: 120, MSB: 87, Description: External Part 8 Bank LSB [*]
	    ExternalPart1BankMSB                   = 0x5878, // LSB: 120, MSB: 88, Description: External Part 1 Bank MSB [*]
	    ExternalPart2BankMSB                   = 0x5978, // LSB: 120, MSB: 89, Description: External Part 2 Bank MSB [*]
	    ExternalPart3BankMSB                   = 0x5A78, // LSB: 120, MSB: 90, Description: External Part 3 Bank MSB [*]
	    ExternalPart4BankMSB                   = 0x5B78, // LSB: 120, MSB: 91, Description: External Part 4 Bank MSB [*]
	    ExternalPart5BankMSB                   = 0x5C78, // LSB: 120, MSB: 92, Description: External Part 5 Bank MSB [*]
	    ExternalPart6BankMSB                   = 0x5D78, // LSB: 120, MSB: 93, Description: External Part 6 Bank MSB [*]
	    ExternalPart7BankMSB                   = 0x5E78, // LSB: 120, MSB: 94, Description: External Part 7 Bank MSB [*]
	    ExternalPart8BankMSB                   = 0x5F78, // LSB: 120, MSB: 95, Description: External Part 8 Bank MSB [*]
	    ExternalPart1Volume                    = 0x6078, // LSB: 120, MSB: 96, Description: External Part 1 volume [*]
	    ExternalPart2Volume                    = 0x6178, // LSB: 120, MSB: 97, Description: External Part 2 volume [*]
	    ExternalPart3Volume                    = 0x6278, // LSB: 120, MSB: 98, Description: External Part 3 volume [*]
	    ExternalPart4Volume                    = 0x6378, // LSB: 120, MSB: 99, Description: External Part 4 volume [*]
	    ExternalPart5Volume                    = 0x6478, // LSB: 120, MSB: 100, Description: External Part 5 volume [*]
	    ExternalPart6Volume                    = 0x6578, // LSB: 120, MSB: 101, Description: External Part 6 volume [*]
	    ExternalPart7Volume                    = 0x6678, // LSB: 120, MSB: 102, Description: External Part 7 volume [*]
	    ExternalPart8Volume                    = 0x6778, // LSB: 120, MSB: 103, Description: External Part 8 volume [*]
	    ExternalPart1WheelAssignment           = 0x6878, // LSB: 120, MSB: 104, Description: External Part 1 Wheel assignment [*]
	    ExternalPart2WheelAssignment           = 0x6978, // LSB: 120, MSB: 105, Description: External Part 2 Wheel assignment [*]
	    ExternalPart3WheelAssignment           = 0x6A78, // LSB: 120, MSB: 106, Description: External Part 3 Wheel assignment [*]
	    ExternalPart4WheelAssignment           = 0x6B78, // LSB: 120, MSB: 107, Description: External Part 4 Wheel assignment [*]
	    ExternalPart5WheelAssignment           = 0x6C78, // LSB: 120, MSB: 108, Description: External Part 5 Wheel assignment [*]
	    ExternalPart6WheelAssignment           = 0x6D78, // LSB: 120, MSB: 109, Description: External Part 6 Wheel assignment [*]
	    ExternalPart7WheelAssignment           = 0x6E78, // LSB: 120, MSB: 110, Description: External Part 7 Wheel assignment [*]
	    ExternalPart8WheelAssignment           = 0x6F78, // LSB: 120, MSB: 111, Description: External Part 8 Wheel assignment [*]
	    DistortionOutputLevel                  = 0x7078, // LSB: 120, MSB: 112, Description: Distortion output level
	    ArpTransZoneAreaSemitoneDetune         = 0x7178, // LSB: 120, MSB: 113, Description: Arp trans zone area semitone detune [*]
	    LFO1FadeMode                           = 0x7278, // LSB: 120, MSB: 114, Description: LFO 1 fade mode
	    LFO2FadeMode                           = 0x7378, // LSB: 120, MSB: 115, Description: LFO 2 fade mode
	    AudioInput1GainLevel                   = 0x7478, // LSB: 120, MSB: 116, Description: Audio input 1 gain level [*]
	    AudioInput2GainLevel                   = 0x7578, // LSB: 120, MSB: 117, Description: Audio input 2 gain level [*]
	    Env1ADRepeat                           = 0x7678, // LSB: 120, MSB: 118, Description: Env 1 AD repeat
	    Env2ADRepeat                           = 0x7778, // LSB: 120, MSB: 119, Description: Env 2 AD repeat
	    Env3ADRepeat                           = 0x7878, // LSB: 120, MSB: 120, Description: Env 3 AD repeat
	    Env1SustainTime                        = 0x7978, // LSB: 120, MSB: 121, Description: Env 1 sustain time
	    Env2SustainTime                        = 0x7A78, // LSB: 120, MSB: 122, Description: Env 2 sustain time
	    Env3SustainTime                        = 0x7B78, // LSB: 120, MSB: 123, Description: Env 3 sustain time
	    CombFilterFrequencyWh                  = 0x7C78, // LSB: 120, MSB: 124, Description: Comb filter frequency Wh
	    ExtraSysexRxOptions                    = 0x7D78, // LSB: 120, MSB: 125, Description: Extra Sysex Rx options [*]
	    ExtraSysexTxOptions                    = 0x7E78, // LSB: 120, MSB: 126, Description: Extra Sysex Tx options [*]
	    NotCurrentlyUsed127                    = 0x7F78, // LSB: 120, MSB: 127, Description: Not Currently Used
	    Env1LevelTrack                         = 0x017A, // LSB: 122, MSB: 1, Description: Env 1 level track
	    Env2LevelTrack                         = 0x027A, // LSB: 122, MSB: 2, Description: Env 2 level track
	    Env3LevelTrack                         = 0x037A, // LSB: 122, MSB: 3, Description: Env 3 level track
	    Env1SustainRate                        = 0x047A, // LSB: 122, MSB: 4, Description: Env 1 sustain rate
	    Env2SustainRate                        = 0x057A, // LSB: 122, MSB: 5, Description: Env 2 sustain rate
	    Env3SustainRate                        = 0x067A, // LSB: 122, MSB: 6, Description: Env 3 sustain rate
	    Env1LevelNote                          = 0x077A, // LSB: 122, MSB: 7, Description: Env 1 level note
	    Env2LevelNote                          = 0x087A, // LSB: 122, MSB: 8, Description: Env 2 level note
	    Env3LevelNote                          = 0x097A, // LSB: 122, MSB: 9, Description: Env 3 level note
	    DrumMapDetune                          = 0x0A7A, // LSB: 122, MSB: 10, Description: Drum map detune
	    OSCsStartPhase                         = 0x0B7A, // LSB: 122, MSB: 11, Description: OSCs start phase
	    PartArpBankAndPatternUsed              = 0x0C7A, // LSB: 122, MSB: 12, Description: Part Arp Bank & Pattern used
	    ExtraFavouritesBankOptions             = 0x0D7A, // LSB: 122, MSB: 13, Description: Extra Favourites Bank options [*]
	    ExtraChorusTypes                       = 0x0E7A, // LSB: 122, MSB: 14, Description: Extra chorus types
	    AudioSwitch1JackAssignment             = 0x0F7A, // LSB: 122, MSB: 15, Description: Audio / Switch 1 Jack assignment [*]
	    AudioSwitch2JackAssignment             = 0x107A, // LSB: 122, MSB: 16, Description: Audio / Switch 2 Jack assignment [*]
	    FilterOverdriveCurve                   = 0x117A, // LSB: 122, MSB: 17, Description: Filter overdrive curve
	    FilterOSCsBypass                       = 0x127A, // LSB: 122, MSB: 18, Description: Filter OSCs bypass
	    DistortionGainCompensation             = 0x137A, // LSB: 122, MSB: 19, Description: Distortion gain compensation
	    DistortionCurve                        = 0x147A, // LSB: 122, MSB: 20, Description: Distortion curve
	    ChorusDelay                            = 0x157A, // LSB: 122, MSB: 21, Description: Chorus delay
	    ChorusLFOWave                          = 0x167A, // LSB: 122, MSB: 22, Description: Chorus LFO wave
		ChorusSpeed2                           = 0x177A, // LSB: 122, MSB: 23, Description: Chorus speed 2
		ChorusInertia                          = 0x187A, // LSB: 122, MSB: 24, Description: Chorus inertia
		ChorusStereoWidth                      = 0x197A, // LSB: 122, MSB: 25, Description: Chorus stereo width
		ChorusWheelMode                        = 0x1A7A, // LSB: 122, MSB: 26, Description: Chorus Wheel mode
		CombFilterSpeed                        = 0x1B7A, // LSB: 122, MSB: 27, Description: Comb filter speed
		CombFilterDepth                        = 0x1C7A, // LSB: 122, MSB: 28, Description: Comb filter depth
		CombFilterSpread                       = 0x1D7A, // LSB: 122, MSB: 29, Description: Comb filter spread
		CombFilterBoostWh                      = 0x1E7A, // LSB: 122, MSB: 30, Description: Comb filter boost Wh
		PartFootswitch1MIDIRxOption            = 0x1F7A, // LSB: 122, MSB: 31, Description: Part footswitch 1 MIDI Rx option
		PartFootswitch3MIDIRxOption            = 0x207A, // LSB: 122, MSB: 32, Description: Part footswitch 3 MIDI Rx option
		PartPedalBreathMIDIRxOption            = 0x217A, // LSB: 122, MSB: 33, Description: Part pedal / breath MIDI Rx option
		PartFootswitchesAndPedalEnableDisable  = 0x227A, // LSB: 122, MSB: 34, Description: Part footswitches & pedal enable / disable
		Footswitch1Data                        = 0x237A, // LSB: 122, MSB: 35, Description: Footswitch 1 data
		Footswitch3Data                        = 0x247A, // LSB: 122, MSB: 36, Description: Footswitch 3 data
		PerformanceExtSongSelectEnable         = 0x257A, // LSB: 122, MSB: 37, Description: Performance Ext Song select enable [*]
		PerformanceExtSongSelectSong           = 0x267A, // LSB: 122, MSB: 38, Description: Performance Ext song select song [*]
		SysexTransmissionDelay                 = 0x277A, // LSB: 122, MSB: 39, Description: Sysex transmission delay [*]
		TemporaryDisplayDuration               = 0x287A, // LSB: 122, MSB: 40, Description: Temporary display duration [*]
		UserArpPatternEditBank                 = 0x297A, // LSB: 122, MSB: 41, Description: User Arp pattern edit bank [*]
		ArpOutputMIDIChannel                   = 0x2A7A, // LSB: 122, MSB: 42, Description: Arp output MIDI channel
		ExtraArpUserPatternBankSelect          = 0x2B7A, // LSB: 122, MSB: 43, Description: Extra Arp user pattern bank select
		GlobalAftertouchTxOption               = 0x2C7A, // LSB: 122, MSB: 44, Description: Global Aftertouch Tx option [*]
		GlobalKeyVelocityTxOption              = 0x2D7A, // LSB: 122, MSB: 45, Description: Global key velocity Tx option [*]
		GlobalArpKbdNoteTxOption               = 0x2E7A, // LSB: 122, MSB: 46, Description: Global Arp kbd note Tx option [*]
		ExtraDelayRatioOptions                 = 0x2F7A, // LSB: 122, MSB: 47, Description: Extra Delay ratio options
		ArpGateTime                            = 0x307A, // LSB: 122, MSB: 48, Description: Arp gate time
		CurrentlyNotUsed49                     = 0x317A, // LSB: 122, MSB: 49, Description: Currently Not Used
		CurrentlyNotUsed50                     = 0x327A, // LSB: 122, MSB: 50, Description: Currently Not Used
		CurrentlyNotUsed51                     = 0x337A, // LSB: 122, MSB: 51, Description: Currently Not Used
		CurrentlyNotUsed52                     = 0x347A, // LSB: 122, MSB: 52, Description: Currently Not Used
		CurrentlyNotUsed53                     = 0x357A, // LSB: 122, MSB: 53, Description: Currently Not Used
		CurrentlyNotUsed54                     = 0x367A, // LSB: 122, MSB: 54, Description: Currently Not Used
		CurrentlyNotUsed55                     = 0x377A, // LSB: 122, MSB: 55, Description: Currently Not Used
		CurrentlyNotUsed56                     = 0x387A, // LSB: 122, MSB: 56, Description: Currently Not Used
		CurrentlyNotUsed57                     = 0x397A, // LSB: 122, MSB: 57, Description: Currently Not Used
		CurrentlyNotUsed58                     = 0x3A7A, // LSB: 122, MSB: 58, Description: Currently Not Used
		CurrentlyNotUsed59                     = 0x3B7A, // LSB: 122, MSB: 59, Description: Currently Not Used
		CurrentlyNotUsed60                     = 0x3C7A, // LSB: 122, MSB: 60, Description: Currently Not Used
		CurrentlyNotUsed61                     = 0x3D7A, // LSB: 122, MSB: 61, Description: Currently Not Used
		CurrentlyNotUsed62                     = 0x3E7A, // LSB: 122, MSB: 62, Description: Currently Not Used
		CurrentlyNotUsed63                     = 0x3F7A, // LSB: 122, MSB: 63, Description: Currently Not Used
		ExternalPart1VelocityTxOption          = 0x407A, // LSB: 122, MSB: 64, Description: External Part 1 velocity Tx option [*]
		ExternalPart2VelocityTxOption          = 0x417A, // LSB: 122, MSB: 65, Description: External Part 2 velocity Tx option [*]
		ExternalPart3VelocityTxOption          = 0x427A, // LSB: 122, MSB: 66, Description: External Part 3 velocity Tx option [*]
		ExternalPart4VelocityTxOption          = 0x437A, // LSB: 122, MSB: 67, Description: External Part 4 velocity Tx option [*]
		ExternalPart5VelocityTxOption          = 0x447A, // LSB: 122, MSB: 68, Description: External Part 5 velocity Tx option [*]
		ExternalPart6VelocityTxOption          = 0x457A, // LSB: 122, MSB: 69, Description: External Part 6 velocity Tx option [*]
		ExternalPart7VelocityTxOption          = 0x467A, // LSB: 122, MSB: 70, Description: External Part 7 velocity Tx option [*]
		ExternalPart8VelocityTxOption          = 0x477A, // LSB: 122, MSB: 71, Description: External Part 8 velocity Tx option [*]
		ExternalPart1DefaultVelocity           = 0x487A, // LSB: 122, MSB: 72, Description: External Part 1 default velocity [*]
		ExternalPart2DefaultVelocity           = 0x497A, // LSB: 122, MSB: 73, Description: External Part 2 default velocity [*]
		ExternalPart3DefaultVelocity           = 0x4A7A, // LSB: 122, MSB: 74, Description: External Part 3 default velocity [*]
		ExternalPart4DefaultVelocity           = 0x4B7A, // LSB: 122, MSB: 75, Description: External Part 4 default velocity [*]
		ExternalPart5DefaultVelocity           = 0x4C7A, // LSB: 122, MSB: 76, Description: External Part 5 default velocity [*]
		ExternalPart6DefaultVelocity           = 0x4D7A, // LSB: 122, MSB: 77, Description: External Part 6 default velocity [*]
		ExternalPart7DefaultVelocity           = 0x4E7A, // LSB: 122, MSB: 78, Description: External Part 7 default velocity [*]
		ExternalPart8DefaultVelocity           = 0x4F7A, // LSB: 122, MSB: 79, Description: External Part 8 default velocity [*]
		ExternalPart1MIDIDataStreamSize        = 0x507A, // LSB: 122, MSB: 80, Description: External Part 1 MIDI data stream size [*]
		ExternalPart2MIDIDataStreamSize        = 0x517A, // LSB: 122, MSB: 81, Description: External Part 2 MIDI data stream size [*]
		ExternalPart3MIDIDataStreamSize        = 0x527A, // LSB: 122, MSB: 82, Description: External Part 3 MIDI data stream size [*]
		ExternalPart4MIDIDataStreamSize        = 0x537A, // LSB: 122, MSB: 83, Description: External Part 4 MIDI data stream size [*]
		ExternalPart5MIDIDataStreamSize        = 0x547A, // LSB: 122, MSB: 84, Description: External Part 5 MIDI data stream size [*]
		ExternalPart6MIDIDataStreamSize        = 0x557A, // LSB: 122, MSB: 85, Description: External Part 6 MIDI data stream size [*]
		ExternalPart7MIDIDataStreamSize        = 0x567A, // LSB: 122, MSB: 86, Description: External Part 7 MIDI data stream size [*]
		ExternalPart8MIDIDataStreamSize        = 0x577A, // LSB: 122, MSB: 87, Description: External Part 8 MIDI data stream size [*]
		ExternalPart1MIDIStreamEditPosition    = 0x587A, // LSB: 122, MSB: 88, Description: External Part 1 MIDI stream edit position [*]
		ExternalPart2MIDIStreamEditPosition    = 0x597A, // LSB: 122, MSB: 89, Description: External Part 2 MIDI stream edit position [*]
		ExternalPart3MIDIStreamEditPosition    = 0x5A7A, // LSB: 122, MSB: 90, Description: External Part 3 MIDI stream edit position [*]
		ExternalPart4MIDIStreamEditPosition    = 0x5B7A, // LSB: 122, MSB: 91, Description: External Part 4 MIDI stream edit position [*]
		ExternalPart5MIDIStreamEditPosition    = 0x5C7A, // LSB: 122, MSB: 92, Description: External Part 5 MIDI stream edit position [*]
		ExternalPart6MIDIStreamEditPosition    = 0x5D7A, // LSB: 122, MSB: 93, Description: External Part 6 MIDI stream edit position [*]
		ExternalPart7MIDIStreamEditPosition    = 0x5E7A, // LSB: 122, MSB: 94, Description: External Part 7 MIDI stream edit position [*]
		ExternalPart8MIDIStreamEditPosition    = 0x5F7A, // LSB: 122, MSB: 95, Description: External Part 8 MIDI stream edit position [*]
		ExternalPart1MIDIStreamValue00_7F      = 0x607A, // LSB: 122, MSB: 96, Description: External Part 1 MIDI stream value 00-7F [*]
		ExternalPart2MIDIStreamValue00_7F      = 0x617A, // LSB: 122, MSB: 97, Description: External Part 2 MIDI stream value 00-7F [*]
		ExternalPart3MIDIStreamValue00_7F      = 0x627A, // LSB: 122, MSB: 98, Description: External Part 3 MIDI stream value 00-7F [*]
		ExternalPart4MIDIStreamValue00_7F      = 0x637A, // LSB: 122, MSB: 99, Description: External Part 4 MIDI stream value 00-7F [*]
		ExternalPart5MIDIStreamValue00_7F      = 0x647A, // LSB: 122, MSB: 100, Description: External Part 5 MIDI stream value 00-7F [*]
		ExternalPart6MIDIStreamValue00_7F      = 0x657A, // LSB: 122, MSB: 101, Description: External Part 6 MIDI stream value 00-7F [*]
		ExternalPart7MIDIStreamValue00_7F      = 0x667A, // LSB: 122, MSB: 102, Description: External Part 7 MIDI stream value 00-7F [*]
		ExternalPart8MIDIStreamValue00_7F      = 0x677A, // LSB: 122, MSB: 103, Description: External Part 8 MIDI stream value 00-7F [*]
		ExternalPart1MIDIStreamValue80_FF      = 0x687A, // LSB: 122, MSB: 104, Description: External Part 1 MIDI stream value 80-FF [*]
		ExternalPart2MIDIStreamValue80_FF      = 0x697A, // LSB: 122, MSB: 105, Description: External Part 2 MIDI stream value 80-FF [*]
		ExternalPart3MIDIStreamValue80_FF      = 0x6A7A, // LSB: 122, MSB: 106, Description: External Part 3 MIDI stream value 80-FF [*]
		ExternalPart4MIDIStreamValue80_FF      = 0x6B7A, // LSB: 122, MSB: 107, Description: External Part 4 MIDI stream value 80-FF [*]
		ExternalPart5MIDIStreamValue80_FF      = 0x6C7A, // LSB: 122, MSB: 108, Description: External Part 5 MIDI stream value 80-FF [*]
		ExternalPart6MIDIStreamValue80_FF      = 0x6D7A, // LSB: 122, MSB: 109, Description: External Part 6 MIDI stream value 80-FF [*]
		ExternalPart7MIDIStreamValue80_FF      = 0x6E7A, // LSB: 122, MSB: 110, Description: External Part 7 MIDI stream value 80-FF [*]
		ExternalPart8MIDIStreamValue80_FF      = 0x6F7A, // LSB: 122, MSB: 111, Description: External Part 8 MIDI stream value 80-FF [*]
		LFO1DelayMode                          = 0x707A, // LSB: 122, MSB: 112, Description: LFO 1 delay mode
		LFO2DelayMode                          = 0x717A, // LSB: 122, MSB: 113, Description: LFO 2 delay mode
		NotCurrentlyUsed114                    = 0x727A, // LSB: 122, MSB: 114, Description: Not Currently Used
		NotCurrentlyUsed115                    = 0x737A, // LSB: 122, MSB: 115, Description: Not Currently Used
		NotCurrentlyUsed116                    = 0x747A, // LSB: 122, MSB: 116, Description: Not Currently Used
		NotCurrentlyUsed117                    = 0x757A, // LSB: 122, MSB: 117, Description: Not Currently Used
		NotCurrentlyUsed118                    = 0x767A, // LSB: 122, MSB: 118, Description: Not Currently Used
		NotCurrentlyUsed119                    = 0x777A, // LSB: 122, MSB: 119, Description: Not Currently Used
		NotCurrentlyUsed120                    = 0x787A, // LSB: 122, MSB: 120, Description: Not Currently Used
		NotCurrentlyUsed121                    = 0x797A, // LSB: 122, MSB: 121, Description: Not Currently Used
		NotCurrentlyUsed122                    = 0x7A7A, // LSB: 122, MSB: 122, Description: Not Currently Used
		NotCurrentlyUsed123                    = 0x7B7A, // LSB: 122, MSB: 123, Description: Not Currently Used
		NotCurrentlyUsed124                    = 0x7C7A, // LSB: 122, MSB: 124, Description: Not Currently Used
		NotCurrentlyUsed125                    = 0x7D7A, // LSB: 122, MSB: 125, Description: Not Currently Used
		NotCurrentlyUsed126                    = 0x7E7A, // LSB: 122, MSB: 126, Description: Not Currently Used
		NotCurrentlyUsed7f7a                   = 0x7F7A, // LSB: 122, MSB: 127, Description: Not Currently Used

		None                                   = 0xffff,
	};

	enum class PackedNRPN0 : uint8_t
	{
	    Osc1SquareWave                = 0,   // Osc 1 square wave
	    Osc1SawWave                   = 1,   // Osc 1 saw wave
	    Osc1AudioInput1Wave           = 2,   // Osc 1 Audio input 1 wave
	    Osc1AudioInput2Wave           = 3,   // Osc 1 Audio input 2 wave
	    Osc1DoubleSawWave             = 4,   // Osc 1 double saw wave
	    NotCurrentlyUsed5             = 5,   // Not Currently Used
	    NotCurrentlyUsed6             = 6,   // Not Currently Used
	    NotCurrentlyUsed7             = 7,   // Not Currently Used
	    NotCurrentlyUsed8             = 8,   // Not Currently Used
	    NotCurrentlyUsed9             = 9,   // Not Currently Used
	    Osc2SquareWave                = 10,  // Osc 2 square wave
	    Osc2SawWave                   = 11,  // Osc 2 saw wave
	    Osc2AudioInput1Wave           = 12,  // Osc 2 Audio input 1 wave
	    Osc2AudioInput2Wave           = 13,  // Osc 2 Audio input 2 wave
	    Osc2DoubleSawWave             = 14,  // Osc 2 double saw wave
	    NotCurrentlyUsed15            = 15,  // Not Currently Used
	    NotCurrentlyUsed16            = 16,  // Not Currently Used
	    NotCurrentlyUsed17            = 17,  // Not Currently Used
	    NotCurrentlyUsed18            = 18,  // Not Currently Used
	    NotCurrentlyUsed19            = 19,  // Not Currently Used
	    Osc3SquareWave                = 20,  // Osc 3 square wave
	    Osc3SawWave                   = 21,  // Osc 3 saw wave
	    Osc3AudioInput1Wave           = 22,  // Osc 3 Audio input 1 wave
	    Osc3AudioInput2Wave           = 23,  // Osc 3 Audio input 2 wave
	    Osc3DoubleSawWave             = 24,  // Osc 3 double saw wave
	    NotCurrentlyUsed25            = 25,  // Not Currently Used
	    NotCurrentlyUsed26            = 26,  // Not Currently Used
	    NotCurrentlyUsed27            = 27,  // Not Currently Used
	    NotCurrentlyUsed28            = 28,  // Not Currently Used
	    NotCurrentlyUsed29            = 29,  // Not Currently Used
	    Osc1OctaveMinus2              = 30,  // Osc 1 octave -2
	    Osc1OctaveMinus1              = 31,  // Osc 1 octave -1
	    Osc1Octave0                   = 32,  // Osc 1 octave 0
	    Osc1OctavePlus1               = 33,  // Osc 1 octave +1
	    Osc1OctavePlus2               = 34,  // Osc 1 octave +2
	    Osc2OctaveMinus2              = 35,  // Osc 2 octave -2
	    Osc2OctaveMinus1              = 36,  // Osc 2 octave -1
	    Osc2Octave0                   = 37,  // Osc 2 octave 0
	    Osc2OctavePlus1               = 38,  // Osc 2 octave +1
	    Osc2OctavePlus2               = 39,  // Osc 2 octave +2
	    Osc3OctaveMinus2              = 40,  // Osc 3 octave -2
	    Osc3OctaveMinus1              = 41,  // Osc 3 octave -1
	    Osc3Octave0                   = 42,  // Osc 3 octave 0
	    Osc3OctavePlus1               = 43,  // Osc 3 octave +1
	    Osc3OctavePlus2               = 44,  // Osc 3 octave +2
	    Osc1SemitoneTuneMinus12       = 45,  // Osc 1 semitone tune -12
	    Osc1SemitoneTuneMinus11       = 46,  // Osc 1 semitone tune -11
	    Osc1SemitoneTuneMinus10       = 47,  // Osc 1 semitone tune -10
	    Osc1SemitoneTuneMinus9        = 48,  // Osc 1 semitone tune -9
	    Osc1SemitoneTuneMinus8        = 49,  // Osc 1 semitone tune -8
	    Osc1SemitoneTuneMinus7        = 50,  // Osc 1 semitone tune -7
	    Osc1SemitoneTuneMinus6        = 51,  // Osc 1 semitone tune -6
	    Osc1SemitoneTuneMinus5        = 52,  // Osc 1 semitone tune -5
	    Osc1SemitoneTuneMinus4        = 53,  // Osc 1 semitone tune -4
	    Osc1SemitoneTuneMinus3        = 54,  // Osc 1 semitone tune -3
	    Osc1SemitoneTuneMinus2        = 55,  // Osc 1 semitone tune -2
	    Osc1SemitoneTuneMinus1        = 56,  // Osc 1 semitone tune -1
	    Osc1SemitoneTune0             = 57,  // Osc 1 semitone tune 0
	    Osc1SemitoneTunePlus1         = 58,  // Osc 1 semitone tune +1
	    Osc1SemitoneTunePlus2         = 59,  // Osc 1 semitone tune +2
	    Osc1SemitoneTunePlus3         = 60,  // Osc 1 semitone tune +3
	    Osc1SemitoneTunePlus4         = 61,  // Osc 1 semitone tune +4
	    Osc1SemitoneTunePlus5         = 62,  // Osc 1 semitone tune +5
	    Osc1SemitoneTunePlus6         = 63,  // Osc 1 semitone tune +6
	    Osc1SemitoneTunePlus7         = 64,  // Osc 1 semitone tune +7
	    Osc1SemitoneTunePlus8         = 65,  // Osc 1 semitone tune +8
	    Osc1SemitoneTunePlus9         = 66,  // Osc 1 semitone tune +9
	    Osc1SemitoneTunePlus10        = 67,  // Osc 1 semitone tune +10
	    Osc1SemitoneTunePlus11        = 68,  // Osc 1 semitone tune +11
	    Osc1SemitoneTunePlus12        = 69,  // Osc 1 semitone tune +12
	    Osc2SemitoneTuneMinus12       = 70,  // Osc 2 semitone tune -12
	    Osc2SemitoneTuneMinus11       = 71,  // Osc 2 semitone tune -11
	    Osc2SemitoneTuneMinus10       = 72,  // Osc 2 semitone tune -10
	    Osc2SemitoneTuneMinus9        = 73,  // Osc 2 semitone tune -9
	    Osc2SemitoneTuneMinus8        = 74,  // Osc 2 semitone tune -8
	    Osc2SemitoneTuneMinus7        = 75,  // Osc 2 semitone tune -7
	    Osc2SemitoneTuneMinus6        = 76,  // Osc 2 semitone tune -6
	    Osc2SemitoneTuneMinus5        = 77,  // Osc 2 semitone tune -5
	    Osc2SemitoneTuneMinus4        = 78,  // Osc 2 semitone tune -4
	    Osc2SemitoneTuneMinus3        = 79,  // Osc 2 semitone tune -3
	    Osc2SemitoneTuneMinus2        = 80,  // Osc 2 semitone tune -2
	    Osc2SemitoneTuneMinus1        = 81,  // Osc 2 semitone tune -1
	    Osc2SemitoneTune0             = 82,  // Osc 2 semitone tune 0
	    Osc2SemitoneTunePlus1         = 83,  // Osc 2 semitone tune +1
	    Osc2SemitoneTunePlus2         = 84,  // Osc 2 semitone tune +2
	    Osc2SemitoneTunePlus3         = 85,  // Osc 2 semitone tune +3
	    Osc2SemitoneTunePlus4         = 86,  // Osc 2 semitone tune +4
	    Osc2SemitoneTunePlus5         = 87,  // Osc 2 semitone tune +5
	    Osc2SemitoneTunePlus6         = 88,  // Osc 2 semitone tune +6
	    Osc2SemitoneTunePlus7         = 89,  // Osc 2 semitone tune +7
	    Osc2SemitoneTunePlus8         = 90,  // Osc 2 semitone tune +8
	    Osc2SemitoneTunePlus9         = 91,  // Osc 2 semitone tune +9
	    Osc2SemitoneTunePlus10        = 92,  // Osc 2 semitone tune +10
	    Osc2SemitoneTunePlus11        = 93,  // Osc 2 semitone tune +11
	    Osc2SemitoneTunePlus12        = 94,  // Osc 2 semitone tune +12
	    Osc3SemitoneTuneMinus12       = 95,  // Osc 3 semitone tune -12
	    Osc3SemitoneTuneMinus11       = 96,  // Osc 3 semitone tune -11
	    Osc3SemitoneTuneMinus10       = 97,  // Osc 3 semitone tune -10
	    Osc3SemitoneTuneMinus9        = 98,  // Osc 3 semitone tune -9
	    Osc3SemitoneTuneMinus8        = 99,  // Osc 3 semitone tune -8
	    Osc3SemitoneTuneMinus7        = 100, // Osc 3 semitone tune -7
	    Osc3SemitoneTuneMinus6        = 101, // Osc 3 semitone tune -6
	    Osc3SemitoneTuneMinus5        = 102, // Osc 3 semitone tune -5
	    Osc3SemitoneTuneMinus4        = 103, // Osc 3 semitone tune -4
	    Osc3SemitoneTuneMinus3        = 104, // Osc 3 semitone tune -3
	    Osc3SemitoneTuneMinus2        = 105, // Osc 3 semitone tune -2
	    Osc3SemitoneTuneMinus1        = 106, // Osc 3 semitone tune -1
	    Osc3SemitoneTune0             = 107, // Osc 3 semitone tune 0
	    Osc3SemitoneTunePlus1         = 108, // Osc 3 semitone tune +1
	    Osc3SemitoneTunePlus2         = 109, // Osc 3 semitone tune +2
	    Osc3SemitoneTunePlus3         = 110, // Osc 3 semitone tune +3
	    Osc3SemitoneTunePlus4         = 111, // Osc 3 semitone tune +4
	    Osc3SemitoneTunePlus5         = 112, // Osc 3 semitone tune +5
	    Osc3SemitoneTunePlus6         = 113, // Osc 3 semitone tune +6
	    Osc3SemitoneTunePlus7         = 114, // Osc 3 semitone tune +7
	    Osc3SemitoneTunePlus8         = 115, // Osc 3 semitone tune +8
	    Osc3SemitoneTunePlus9         = 116, // Osc 3 semitone tune +9
	    Osc3SemitoneTunePlus10        = 117, // Osc 3 semitone tune +10
	    Osc3SemitoneTunePlus11        = 118, // Osc 3 semitone tune +11
	    Osc3SemitoneTunePlus12        = 119, // Osc 3 semitone tune +12
	    PortamentoTypePortamento      = 120, // Portamento type : Portamento
	    PortamentoTypeGlissando       = 121, // Portamento type : Glissando
	    PortamentoGlideLinear         = 122, // Portamento glide : Linear
	    PortamentoGlideExponential    = 123, // Portamento glide : Exponential
	    LFO1DelayTriggerMulti         = 124, // LFO 1 delay trigger : Multi
	    LFO1DelayTriggerSingle        = 125, // LFO 1 delay trigger : Single
	    LFO2DelayTriggerMulti         = 126, // LFO 2 delay trigger : Multi
	    LFO2DelayTriggerSingle        = 127  // LFO 2 delay trigger : Single
	};

	enum class PackedNRPN1 : uint8_t
	{
	    Filter12dbSlope               = 0,   // Filter 12db slope
	    Filter18dbSlope               = 1,   // Filter 18db slope
	    Filter24dbSlope               = 2,   // Filter 24db slope
	    FilterLPFType                 = 3,   // Filter LPF type
	    FilterBPFType                 = 4,   // Filter BPF type
	    FilterHPFType                 = 5,   // Filter HPF type
	    FilterResLPFType              = 6,   // Filter Res LPF type
	    FilterResBPFType              = 7,   // Filter Res BPF type
	    FilterResHPFType              = 8,   // Filter Res HPF type
	    FilterNotchType               = 9,   // Filter Notch type
	    FilterLPFPlusLPFType          = 10,  // Filter LPF+LPF type
	    FilterBPFPlusBPFType          = 11,  // Filter BPF+BPF type
	    FilterHPFPlusHPFType          = 12,  // Filter HPF+HPF type
	    FilterLPFPlusBPFType          = 13,  // Filter LPF+BPF type
	    FilterBPFPlusHPFType          = 14,  // Filter BPF+HPF type
	    NotCurrentlyUsed15            = 15,  // Not Currently Used
	    LFO1SquareWave                = 16,  // LFO 1 square wave
	    LFO1SawWave                   = 17,  // LFO 1 saw wave
	    LFO1TriangleWave              = 18,  // LFO 1 triangle wave
	    LFO1SNWave                    = 19,  // LFO 1 s/n wave
	    LFO2SquareWave                = 20,  // LFO 2 square wave
	    LFO2SawWave                   = 21,  // LFO 2 saw wave
	    LFO2TriangleWave              = 22,  // LFO 2 triangle wave
	    LFO2SNWave                    = 23,  // LFO 2 s/n wave
	    LFO1TriggeringFreewheel       = 24,  // LFO 1 triggering : Freewheel
	    LFO1TriggeringKeysync         = 25,  // LFO 1 triggering : Keysync
	    LFO2TriggeringFreewheel       = 26,  // LFO 2 triggering : Freewheel
	    LFO2TriggeringKeysync         = 27,  // LFO 2 triggering : Keysync
	    LFO1RangeSlow                 = 28,  // LFO 1 range : Slow
	    LFO1RangeNormal               = 29,  // LFO 1 range : Normal
	    LFO1RangeFast                 = 30,  // LFO 1 range : Fast
	    LFO2RangeSlow                 = 31,  // LFO 2 range : Slow
	    LFO2RangeNormal               = 32,  // LFO 2 range : Normal
	    LFO2RangeFast                 = 33,  // LFO 2 range : Fast
	    EnvsTriggeringMultiMultiMulti = 34,  // Envs triggering : Multi, Multi, Multi
	    EnvsTriggeringMultiMultiSing  = 35,  // Envs triggering : Multi, Multi, Sing
	    EnvsTriggeringMultiSingMulti  = 36,  // Envs triggering : Multi, Sing, Multi
	    EnvsTriggeringMultiSingSing   = 37,  // Envs triggering : Multi, Sing, Sing
	    EnvsTriggeringSingMultiMulti  = 38,  // Envs triggering : Sing, Multi, Multi
	    EnvsTriggeringSingMultiSing   = 39,  // Envs triggering : Sing, Multi, Sing
	    EnvsTriggeringSingSingMulti   = 40,  // Envs triggering : Sing, Sing, Multi
	    EnvsTriggeringSingSingSing    = 41,  // Envs triggering : Sing, Sing, Sing
	    GlideTypeNormalGlide          = 42,  // Glide type : Normal glide
	    GlideTypeAutoGlide            = 43,  // Glide type : Auto glide
	    GlideType2SemitonesDown       = 44,  // Glide type : 2 semitones down
	    GlideType2SemitonesUp         = 45,  // Glide type : 2 semitones up
	    GlideType5SemitonesDown       = 46,  // Glide type : 5 semitones down
	    GlideType5SemitonesUp         = 47,  // Glide type : 5 semitones up
	    GlideType7SemitonesDown       = 48,  // Glide type : 7 semitones down
	    GlideType7SemitonesUp         = 49,  // Glide type : 7 semitones up
	    GlideType12SemitonesDown      = 50,  // Glide type : 12 semitones down
	    GlideType12SemitonesUp        = 51,  // Glide type : 12 semitones up
	    ChorusTypeQuadChorus          = 52,  // Chorus type : Quad chorus
	    ChorusTypeChorusFlanger       = 53,  // Chorus type : Chorus / flanger
	    ChorusTypePhaser              = 54,  // Chorus type : Phaser
	    PanTypeAutopan                = 55,  // Pan type : Autopan
	    PanTypeTremolo                = 56,  // Pan type : Tremolo
	    PanTypeLR                     = 57,  // Pan type : L - R
	    PanTypeRL                     = 58,  // Pan type : R - L
	    BreathSensingMinus5           = 59,  // Breath sensing : -5 [*]
	    BreathSensingMinus4           = 60,  // Breath sensing : -4 [*]
	    BreathSensingMinus3           = 61,  // Breath sensing : -3 [*]
	    BreathSensingMinus2           = 62,  // Breath sensing : -2 [*]
	    BreathSensingMinus1           = 63,  // Breath sensing : -1 [*]
	    BreathSensingNorm             = 64,  // Breath sensing : Norm [*]
	    BreathSensingPlus1            = 65,  // Breath sensing : +1 [*]
	    BreathSensingMinus2_2         = 66,  // Breath sensing : -2 [*]
	    BreathSensingPlus3            = 67,  // Breath sensing : +3 [*]
	    BreathSensingPlus4            = 68,  // Breath sensing : +4 [*]
	    BreathSensingPlus5            = 69,  // Breath sensing : +5 [*]
	    ArpConstantPitchOff           = 70,  // Arp constant pitch Off
	    ArpConstantPitchOn            = 71,  // Arp constant pitch On
	    ArpegigatorOn                 = 72,  // Arpegigator On
	    ArpegigatorOff                = 73,  // Arpegigator Off
	    ArpKeysyncOn                  = 74,  // Arp keysync On
	    ArpKeysyncOff                 = 75,  // Arp keysync Off
	    ArpPatternBankMono            = 76,  // Arp pattern bank : Mono
	    ArpPatternBankPoly            = 77,  // Arp pattern bank : Poly
	    ArpPatternBankUserU           = 78,  // Arp pattern bank : User(U)
	    ArpLatchTypeConstant          = 79,  // Arp latch type : Constant
	    ArpLatchTypePattern           = 80,  // Arp latch type : Pattern
	    ArpQuantizeOff                = 81,  // Arp quantize : Off
	    ArpQuantizeMode1              = 82,  // Arp quantize : Mode 1
	    ArpQuantizeMode2              = 83,  // Arp quantize : Mode 2
	    ArpQuantizeMode3              = 84,  // Arp quantize : Mode 3
	    ArpQuantizeMode4              = 85,  // Arp quantize : Mode 4
	    ArpVelocityPlayed             = 86,  // Arp velocity : Played
	    ArpVelocityFull               = 87,  // Arp velocity : Full
	    ArpVelocityHalf               = 88,  // Arp velocity : Half
	    ArpVelocityProgrammed         = 89,  // Arp velocity : Programmed
	    ArpMuteOff                    = 90,  // Arp mute Off
	    ArpMuteOn                     = 91,  // Arp mute On
	    ArpRealtimeTransposeOn        = 92,  // Arp realtime transpose On
	    ArpRealtimeTransposeOff       = 93,  // Arp realtime transpose Off
	    ArpEditGateNorm               = 94,  // Arp edit gate : Norm
	    ArpEditGateTie                = 95,  // Arp edit gate : Tie
	    ArpEditGateRest               = 96,  // Arp edit gate : Rest
	    ArpEditGateGlide              = 97,  // Arp edit gate : Glide
	    PartOutputs1And2              = 98,  // Part outputs : 1 & 2
	    PartOutputs3And4              = 99,  // Part outputs : 3 & 4
	    PartOutputs5And6              = 100, // Part outputs : 5 & 6
	    PartOutputs7And8              = 101, // Part outputs : 7 & 8
	    ArpOutputProgramOnly          = 102, // Arp output : Program only
	    ArpOutputProgramAndMIDI       = 103, // Arp output : Program & MDI
	    ArpOutputMIDIOnly             = 104, // Arp output : MDI only
	    MIDIClockInternal             = 105, // MDI clock : Internal [*]
	    MIDIClockExternal             = 106, // MDI clock : External [*]
	    FavouritesEditCurrentBank     = 107, // Favourites edit : Current bank [*]
	    FavouritesEditPerfBankA       = 108, // Favourites edit : Perf bank A [*]
	    FavouritesEditPerfBankB       = 109, // Favourites edit : Perf bank B [*]
	    FavouritesEditProgBankA       = 110, // Favourites edit : Prog bank A [*]
	    FavouritesEditProgBankB       = 111, // Favourites edit : Prog bank B [*]
	    FavouritesEditProgBankC       = 112, // Favourites edit : Prog bank C [*]
	    FavouritesEditProgBankD       = 113, // Favourites edit : Prog bank D [*]
	    FavouritesEditPerfBankC       = 114, // Favourites edit : Perf bank C [*]
	    FavouritesEditPerfBankD       = 115, // Favourites edit : Perf bank D [*]
	    FavouritesEditProgBankE       = 116, // Favourites edit : Prog bank E [*]
	    FavouritesEditProgBankF       = 117, // Favourites edit : Prog bank F [*]
	    FavouritesEditProgBankG       = 118, // Favourites edit : Prog bank G [*]
	    FavouritesEditProgBankH       = 119, // Favourites edit : Prog bank H [*]
	    MemoryProtectOn               = 120, // Memory protect On [*]
	    MemoryProtectOff              = 121, // Memory protect Off [*]
	    ArpFillInNoteOrderingOffUp    = 122, // Arp fill-in/note ordering : Off - Up
	    ArpFillInNoteOrderingOnUp     = 123, // Arp fill-in/note ordering : On - Up
	    ArpFillInNoteOrderingOffDown  = 124, // Arp fill-in/note ordering : Off - Down
	    ArpFillInNoteOrderingOnDown   = 125, // Arp fill-in/note ordering : On - Down
	    ArpFillInNoteOrderingOffPlayed = 126, // Arp fill-in/note ordering : Off - Played
	    ArpFillInNoteOrderingOnPlayed = 127  // Arp fill-in/note ordering : On - Played
	};

	// The special filter types (Res LPF .. BPF+HPF) are made of two filter blocks and do not use the slope. Selecting
	// a slope while one of them is active switches the filter to a plain LPF with that slope: the firmware does it for
	// the slope selector as for the front panel's slope keys (BUG-10363).
	constexpr bool isSpecialFilterType(const uint8_t _packedType)
	{
		return _packedType >= static_cast<uint8_t>(PackedNRPN1::FilterResLPFType) &&
			_packedType <= static_cast<uint8_t>(PackedNRPN1::FilterBPFPlusHPFType);
	}

	// NRPN::FMOnOffOptionsForEachButton switches one FM button per message, as the firmware's own FM keys do (their
	// handler 0x020e42 ends in this NRPN): 0-2 switch FM 1*3 / 2*3 / Noise (program-ext byte 3 bits 0-2) on, 3-5 switch
	// that button off. The value is not the bit field: 4 switches FM 2*3 off.
	constexpr uint8_t FmButtonCount = 3;

	constexpr uint8_t fmButtonSelector(const uint8_t _button, const bool _on)
	{
		return static_cast<uint8_t>(_on ? _button : _button + FmButtonCount);
	}

	enum class PackedNRPN84 : uint8_t
	{
	    Osc1PitchBendRangeMinus12     = 0,   // Osc 1 pitch bend range -12
	    Osc1PitchBendRangeMinus11     = 1,   // Osc 1 pitch bend range -11
	    Osc1PitchBendRangeMinus10     = 2,   // Osc 1 pitch bend range -10
	    Osc1PitchBendRangeMinus9      = 3,   // Osc 1 pitch bend range -9
	    Osc1PitchBendRangeMinus8      = 4,   // Osc 1 pitch bend range -8
	    Osc1PitchBendRangeMinus7      = 5,   // Osc 1 pitch bend range -7
	    Osc1PitchBendRangeMinus6      = 6,   // Osc 1 pitch bend range -6
	    Osc1PitchBendRangeMinus5      = 7,   // Osc 1 pitch bend range -5
	    Osc1PitchBendRangeMinus4      = 8,   // Osc 1 pitch bend range -4
	    Osc1PitchBendRangeMinus3      = 9,   // Osc 1 pitch bend range -3
	    Osc1PitchBendRangeMinus2      = 10,  // Osc 1 pitch bend range -2
	    Osc1PitchBendRangeMinus1      = 11,  // Osc 1 pitch bend range -1
	    Osc1PitchBendRange0           = 12,  // Osc 1 pitch bend range 0
	    Osc1PitchBendRange1           = 13,  // Osc 1 pitch bend range 1
	    Osc1PitchBendRange2           = 14,  // Osc 1 pitch bend range 2
	    Osc1PitchBendRange3           = 15,  // Osc 1 pitch bend range 3
	    Osc1PitchBendRange4           = 16,  // Osc 1 pitch bend range 4
	    Osc1PitchBendRange5           = 17,  // Osc 1 pitch bend range 5
	    Osc1PitchBendRange6           = 18,  // Osc 1 pitch bend range 6
	    Osc1PitchBendRange7           = 19,  // Osc 1 pitch bend range 7
	    Osc1PitchBendRange8           = 20,  // Osc 1 pitch bend range 8
	    Osc1PitchBendRange9           = 21,  // Osc 1 pitch bend range 9
	    Osc1PitchBendRange10          = 22,  // Osc 1 pitch bend range 10
	    Osc1PitchBendRange11          = 23,  // Osc 1 pitch bend range 11
	    Osc1PitchBendRange12          = 24,  // Osc 1 pitch bend range 12
	    Osc2PitchBendRangeMinus12     = 25,  // Osc 2 pitch bend range -12
	    Osc2PitchBendRangeMinus11     = 26,  // Osc 2 pitch bend range -11
	    Osc2PitchBendRangeMinus10     = 27,  // Osc 2 pitch bend range -10
	    Osc2PitchBendRangeMinus9      = 28,  // Osc 2 pitch bend range -9
	    Osc2PitchBendRangeMinus8      = 29,  // Osc 2 pitch bend range -8
	    Osc2PitchBendRangeMinus7      = 30,  // Osc 2 pitch bend range -7
	    Osc2PitchBendRangeMinus6      = 31,  // Osc 2 pitch bend range -6
	    Osc2PitchBendRangeMinus5      = 32,  // Osc 2 pitch bend range -5
	    Osc2PitchBendRangeMinus4      = 33,  // Osc 2 pitch bend range -4
	    Osc2PitchBendRangeMinus3      = 34,  // Osc 2 pitch bend range -3
	    Osc2PitchBendRangeMinus2      = 35,  // Osc 2 pitch bend range -2
	    Osc2PitchBendRangeMinus1      = 36,  // Osc 2 pitch bend range -1
	    Osc2PitchBendRange0           = 37,  // Osc 2 pitch bend range 0
	    Osc2PitchBendRange1           = 38,  // Osc 2 pitch bend range 1
	    Osc2PitchBendRange2           = 39,  // Osc 2 pitch bend range 2
	    Osc2PitchBendRange3           = 40,  // Osc 2 pitch bend range 3
	    Osc2PitchBendRange4           = 41,  // Osc 2 pitch bend range 4
	    Osc2PitchBendRange5           = 42,  // Osc 2 pitch bend range 5
	    Osc2PitchBendRange6           = 43,  // Osc 2 pitch bend range 6
	    Osc2PitchBendRange7           = 44,  // Osc 2 pitch bend range 7
	    Osc2PitchBendRange8           = 45,  // Osc 2 pitch bend range 8
	    Osc2PitchBendRange9           = 46,  // Osc 2 pitch bend range 9
	    Osc2PitchBendRange10          = 47,  // Osc 2 pitch bend range 10
	    Osc2PitchBendRange11          = 48,  // Osc 2 pitch bend range 11
	    Osc2PitchBendRange12          = 49,  // Osc 2 pitch bend range 12
	    Osc3PitchBendRangeMinus12     = 50,  // Osc 3 pitch bend range -12
	    Osc3PitchBendRangeMinus11     = 51,  // Osc 3 pitch bend range -11
	    Osc3PitchBendRangeMinus10     = 52,  // Osc 3 pitch bend range -10
	    Osc3PitchBendRangeMinus9      = 53,  // Osc 3 pitch bend range -9
	    Osc3PitchBendRangeMinus8      = 54,  // Osc 3 pitch bend range -8
	    Osc3PitchBendRangeMinus7      = 55,  // Osc 3 pitch bend range -7
	    Osc3PitchBendRangeMinus6      = 56,  // Osc 3 pitch bend range -6
	    Osc3PitchBendRangeMinus5      = 57,  // Osc 3 pitch bend range -5
	    Osc3PitchBendRangeMinus4      = 58,  // Osc 3 pitch bend range -4
	    Osc3PitchBendRangeMinus3      = 59,  // Osc 3 pitch bend range -3
	    Osc3PitchBendRangeMinus2      = 60,  // Osc 3 pitch bend range -2
	    Osc3PitchBendRangeMinus1      = 61,  // Osc 3 pitch bend range -1
	    Osc3PitchBendRange0           = 62,  // Osc 3 pitch bend range 0
	    Osc3PitchBendRange1           = 63,  // Osc 3 pitch bend range 1
	    Osc3PitchBendRange2           = 64,  // Osc 3 pitch bend range 2
	    Osc3PitchBendRange3           = 65,  // Osc 3 pitch bend range 3
	    Osc3PitchBendRange4           = 66,  // Osc 3 pitch bend range 4
	    Osc3PitchBendRange5           = 67,  // Osc 3 pitch bend range 5
	    Osc3PitchBendRange6           = 68,  // Osc 3 pitch bend range 6
	    Osc3PitchBendRange7           = 69,  // Osc 3 pitch bend range 7
	    Osc3PitchBendRange8           = 70,  // Osc 3 pitch bend range 8
	    Osc3PitchBendRange9           = 71,  // Osc 3 pitch bend range 9
	    Osc3PitchBendRange10          = 72,  // Osc 3 pitch bend range 10
	    Osc3PitchBendRange11          = 73,  // Osc 3 pitch bend range 11
	    Osc3PitchBendRange12          = 74,  // Osc 3 pitch bend range 12
	    // The manual's NRPN table lists 75 = Program and 76 = Part. The OS2.0 firmware does the opposite: after
	    // 75 a part plays its own effects block (poly_flags bit 6 = 0), after 76 its program's. Confirmed by ear
	    // against the running firmware, with the two blocks panned differently (BUG-10329).
	    PartEffectsUsedPart           = 75,  // Part effects used : Part
	    PartEffectsUsedProgram        = 76,  // Part effects used : Program
	    PartSustainRxOptionEnable     = 77,  // Part Sustain Rx option : Enable
	    PartSustainRxOptionArpLatch   = 78,  // Part Sustain Rx option : Arp latch
	    PartSustainRxOptionArpMute    = 79,  // Part Sustain Rx option : Arp mute
	    PartSustainRxOptionEnableI    = 80,  // Part Sustain Rx option : Enable (I)
	    PartSustainRxOptionArpLatchI  = 81,  // Part Sustain Rx option : Arp latch (I)
	    PartSustainRxOptionArpMuteI   = 82,  // Part Sustain Rx option : Arp mute (I)
	    PartSustainRxOptionOff        = 83,  // Part Sustain Rx option : Off
	    OscTriggerModePercussive      = 84,  // Osc trigger mode : Percussive
	    OscTriggerModeEnsemble        = 85,  // Osc trigger mode : Ensemble
	    PolyModeMode1                 = 86,  // Poly mode : Mode 1
	    PolyModeMode2                 = 87,  // Poly mode : Mode 2
	    SysexTxSingleProgram          = 88,  // Sysex Tx : Single Program [*]
	    SysexTxAllPrograms            = 89,  // Sysex Tx : All Programs [*]
	    SysexTxSingleProgRequest      = 90,  // Sysex Tx : Single Prog request [*]
	    SysexTxAllProgsRequest        = 91,  // Sysex Tx : All Progs request [*]
	    SysexTxSinglePerformance      = 92,  // Sysex Tx : Single Performance [*]
	    SysexTxAllPerformances        = 93,  // Sysex Tx : All Performances [*]
	    SysexTxSinglePerfRequest      = 94,  // Sysex Tx : Single Perf request [*]
	    SysexTxAllPerfsRequest        = 95,  // Sysex Tx : All Perfs request [*]
	    SysexTxSingleArpPattern       = 96,  // Sysex Tx : Single Arp pattern [*]
	    SysexTxAllArpPatterns         = 97,  // Sysex Tx : All Arp patterns [*]
	    SysexTxSingleArpPattRequest   = 98,  // Sysex Tx : Single Arp patt request [*]
	    SysexTxAllArpPattRequest      = 99,  // Sysex Tx : All Arp patts request [*]
	    SysexTxGlobalParameters       = 100, // Sysex Tx : Global parameters [*]
	    SysexTxGlobalParametersReq    = 101, // Sysex Tx : Global parameters req [*]
	    SysexTxTotalData              = 102, // Sysex Tx : Total data [*]
	    SysexTxTotalDataRequest       = 103, // Sysex Tx : Total data request [*]
	    SysexTxProgBankA              = 104, // Sysex Tx : Prog bank A [*]
	    SysexTxProgBankB              = 105, // Sysex Tx : Prog bank B [*]
	    SysexTxProgBankC              = 106, // Sysex Tx : Prog bank C [*]
	    SysexTxProgBankD              = 107, // Sysex Tx : Prog bank D [*]
	    SysexTxProgBankARequest       = 108, // Sysex Tx : Prog bank A request [*]
	    SysexTxProgBankBRequest       = 109, // Sysex Tx : Prog bank B request [*]
	    SysexTxProgBankCRequest       = 110, // Sysex Tx : Prog bank C request [*]
	    SysexTxProgBankDRequest       = 111, // Sysex Tx : Prog bank D request [*]
	    SysexTxPerfBankA              = 112, // Sysex Tx : Perf bank A [*]
	    SysexTxPerfBankB              = 113, // Sysex Tx : Perf bank B [*]
	    SysexTxPerfBankARequest       = 114, // Sysex Tx : Perf bank A request [*]
	    SysexTxPerfBankBRequest       = 115, // Sysex Tx : Perf bank B request [*]
	    SysexTxProgBankE              = 116, // Sysex Tx : Prog bank E [*]
	    SysexTxProgBankF              = 117, // Sysex Tx : Prog bank F [*]
	    SysexTxProgBankG              = 118, // Sysex Tx : Prog bank G [*]
	    SysexTxProgBankH              = 119, // Sysex Tx : Prog bank H [*]
	    SysexTxProgBankERequest       = 120, // Sysex Tx : Prog bank E request [*]
	    SysexTxProgBankFRequest       = 121, // Sysex Tx : Prog bank F request [*]
	    SysexTxProgBankGRequest       = 122, // Sysex Tx : Prog bank G request [*]
	    SysexTxProgBankHRequest       = 123, // Sysex Tx : Prog bank H request [*]
	    SysexTxPerfBankC              = 124, // Sysex Tx : Perf bank C [*]
	    SysexTxPerfBankD              = 125, // Sysex Tx : Perf bank D [*]
	    SysexTxPerfBankCRequest       = 126, // Sysex Tx : Perf bank C request [*]
	    SysexTxPerfBankDRequest       = 127  // Sysex Tx : Perf bank D request [*]
	};

	enum class PackedNRPN100 : uint8_t
	{
	    DelaySyncOff                     = 0,   // Delay sync: Off
	    DelaySync32ndTriplet             = 1,   // Delay sync: 32nd triplet
	    DelaySync32nd                    = 2,   // Delay sync: 32nd
	    DelaySync16thTriplet             = 3,   // Delay sync: 16th triplet
	    DelaySync16th                    = 4,   // Delay sync: 16th
	    DelaySync8thTriplet              = 5,   // Delay sync: 8th triplet
	    DelaySync16thDotted              = 6,   // Delay sync: 16th dotted
	    DelaySync8th                     = 7,   // Delay sync: 8th
	    DelaySync4thTriplet              = 8,   // Delay sync: 4th triplet
	    DelaySync8thDotted               = 9,   // Delay sync: 8th dotted
	    DelaySync4th                     = 10,  // Delay sync: 4th
	    DelaySync2ndTriplet              = 11,  // Delay sync: 2nd triplet
	    DelaySync4thDotted               = 12,  // Delay sync: 4th dotted
	    DelaySync2nd                     = 13,  // Delay sync: 2nd
	    DelaySync1BarTriplet             = 14,  // Delay sync: 1 bar triplet
	    DelaySync2ndDotted               = 15,  // Delay sync: 2nd dotted
	    DelaySync1Bar                    = 16,  // Delay sync: 1 bar
	    DelaySync2BarTriplet             = 17,  // Delay sync: 2 bar triplet
	    DelaySync1BarDotted              = 18,  // Delay sync: 1 bar dotted
	    DelaySync2Bars                   = 19,  // Delay sync: 2 bars
	    DelaySync4BarTriplet             = 20,  // Delay sync: 4 bar triplet
	    DelaySync3Bars                   = 21,  // Delay sync: 3 bars
	    DelaySync5BarTriplet             = 22,  // Delay sync: 5 bar triplet
	    DelaySync4Bars                   = 23,  // Delay sync: 4 bars
	    DelaySync3BarDotted              = 24,  // Delay sync: 3 bar dotted
	    DelaySync7BarTriplet             = 25,  // Delay sync: 7 bar triplet
	    DelaySync5Bars                   = 26,  // Delay sync: 5 bars
	    DelaySync8BarTriplet             = 27,  // Delay sync: 8 bar triplet
	    DelaySync6Bars                   = 28,  // Delay sync: 6 bars
	    DelaySync7Bars                   = 29,  // Delay sync: 7 bars
	    DelaySync5BarDotted              = 30,  // Delay sync: 5 bar dotted
	    DelaySync8Bars                   = 31,  // Delay sync: 8 bars
	    DelaySync6BarDotted              = 32,  // Delay sync: 6 bar dotted
	    DelaySync7BarDotted              = 33,  // Delay sync: 7 bar dotted
	    DelaySync8BarDotted              = 34,  // Delay sync: 8 bar dotted
	    GlobalVelocitySensingHard        = 35,  // Global velocity sensing: Hard
	    GlobalVelocitySensingSoft        = 36,  // Global velocity sensing: Soft
	    Reserved37                       = 37,  // Reserved
	    Reserved38                       = 38,  // Reserved
	    Reserved39                       = 39,  // Reserved
	    Reserved40                       = 40,  // Reserved
	    Reserved41                       = 41,  // Reserved
	    Reserved42                       = 42,  // Reserved
	    Reserved43                       = 43,  // Reserved
	    Reserved44                       = 44,  // Reserved
	    Reserved45                       = 45,  // Reserved
	    Reserved46                       = 46,  // Reserved
	    Reserved47                       = 47,  // Reserved
	    Reserved48                       = 48,  // Reserved
	    Reserved49                       = 49,  // Reserved
	    Reserved50                       = 50,  // Reserved
	    Reserved51                       = 51,  // Reserved
	    Reserved52                       = 52,  // Reserved
	    Reserved53                       = 53,  // Reserved
	    Reserved54                       = 54,  // Reserved
	    Reserved55                       = 55,  // Reserved
	    Reserved56                       = 56,  // Reserved
	    Reserved57                       = 57,  // Reserved
	    Reserved58                       = 58,  // Reserved
	    Reserved59                       = 59,  // Reserved
	    Reserved60                       = 60,  // Reserved
	    Reserved61                       = 61,  // Reserved
	    Reserved62                       = 62,  // Reserved
	    Reserved63                       = 63,  // Reserved
	    Reserved64                       = 64,  // Reserved
	    Reserved65                       = 65,  // Reserved
	    Reserved66                       = 66,  // Reserved
	    Reserved67                       = 67,  // Reserved
	    Reserved68                       = 68,  // Reserved
	    Reserved69                       = 69,  // Reserved
	    Reserved70                       = 70,  // Reserved
	    Reserved71                       = 71,  // Reserved
	    Reserved72                       = 72,  // Reserved
	    Reserved73                       = 73,  // Reserved
	    Reserved74                       = 74,  // Reserved
	    Reserved75                       = 75,  // Reserved
	    Reserved76                       = 76,  // Reserved
	    Reserved77                       = 77,  // Reserved
	    Reserved78                       = 78,  // Reserved
	    ConstantGateOff                  = 79,  // Constant gate: Off
	    ConstantGateOn                   = 80,  // Constant gate: On
	    UnisonOff                        = 81,  // Unison: Off
	    UnisonOn                         = 82,  // Unison: On
	    Unison2Voice                     = 83,  // Unison: 2 voice
	    Unison3Voice                     = 84,  // Unison: 3 voice
	    Unison4Voice                     = 85,  // Unison: 4 voice
	    Unison5Voice                     = 86,  // Unison: 5 voice
	    Unison6Voice                     = 87,  // Unison: 6 voice
	    Unison7Voice                     = 88,  // Unison: 7 voice
	    Unison8Voice                     = 89,  // Unison: 8 voice
	    KnobModeNormal                   = 90,  // Knob mode: Normal
	    KnobModePickup                   = 91,  // Knob mode: Pickup
	    Reserved92                       = 92,  // Reserved
	    Reserved93                       = 93,  // Reserved
	    FinderDemosOn                    = 94,  // Finder demos: On
	    FinderDemosOff                   = 95,  // Finder demos: Off
	    GlobalProgramChangeTxOn          = 96,  // Global program change Tx: On
	    GlobalProgramChangeTxOff         = 97,  // Global program change Tx: Off
	    GlobalControllersTxOn            = 98,  // Global controllers Tx: On
	    GlobalControllersTxOff           = 99,  // Global controllers Tx: Off
	    PanEffectsNo                     = 100, // Pan Effects: No
	    PanEffectsYes                    = 101, // Pan Effects: Yes
	    Reserved102                      = 102, // Reserved
	    Reserved103                      = 103, // Reserved
	    Reserved104                      = 104, // Reserved
	    Reserved105                      = 105, // Reserved
	    Reserved106                      = 106, // Reserved
	    Reserved107                      = 107, // Reserved
	    Reserved108                      = 108, // Reserved
	    Reserved109                      = 109, // Reserved
	    DelayRatio1Off                   = 110, // Delay ratio 1: Off
	    DelayRatioOff1                   = 111, // Delay ratio Off: 1
	    Reserved112                      = 112, // Reserved
	    Reserved113                      = 113, // Reserved
	    MidiClockAuto                    = 114, // MIDI clock: Auto
	    DrumOneShotOff                   = 115, // Drum one shot: Off
	    DrumOneShotOn                    = 116, // Drum one shot: On
	    NotCurrentlyUsed117              = 117, // Not Currently Used
	    NotCurrentlyUsed118              = 118, // Not Currently Used
	    NotCurrentlyUsed119              = 119, // Not Currently Used
	    NotCurrentlyUsed120              = 120, // Not Currently Used
	    NotCurrentlyUsed121              = 121, // Not Currently Used
	    NotCurrentlyUsed122              = 122, // Not Currently Used
	    NotCurrentlyUsed123              = 123, // Not Currently Used
	    NotCurrentlyUsed124              = 124, // Not Currently Used
	    NotCurrentlyUsed125              = 125, // Not Currently Used
	    NotCurrentlyUsed126              = 126, // Not Currently Used
	    NotCurrentlyUsed127              = 127  // Not Currently Used
	};

	enum class PackedNRPN109 : uint8_t
	{
	    Reserved0                        = 0,   // Reserved
	    ArpOctaveRange1                  = 1,   // Arp octave range: 1
	    ArpOctaveRange2                  = 2,   // Arp octave range: 2
	    ArpOctaveRange3                  = 3,   // Arp octave range: 3
	    ArpOctaveRange4                  = 4,   // Arp octave range: 4
	    Reserved5                        = 5,   // Reserved
	    Reserved6                        = 6,   // Reserved
	    Reserved7                        = 7,   // Reserved
	    Reserved8                        = 8,   // Reserved
	    Reserved9                        = 9,   // Reserved
	    Reserved10                       = 10,  // Reserved
	    Reserved11                       = 11,  // Reserved
	    Reserved12                       = 12,  // Reserved
	    Reserved13                       = 13,  // Reserved
	    Reserved14                       = 14,  // Reserved
	    Reserved15                       = 15,  // Reserved
	    Reserved16                       = 16,  // Reserved
	    Reserved17                       = 17,  // Reserved
	    Reserved18                       = 18,  // Reserved
	    Reserved19                       = 19,  // Reserved
	    Reserved20                       = 20,  // Reserved
	    Reserved21                       = 21,  // Reserved
	    Reserved22                       = 22,  // Reserved
	    Reserved23                       = 23,  // Reserved
	    Reserved24                       = 24,  // Reserved
	    Reserved25                       = 25,  // Reserved
	    Reserved26                       = 26,  // Reserved
	    Reserved27                       = 27,  // Reserved
	    Reserved28                       = 28,  // Reserved
	    Reserved29                       = 29,  // Reserved
	    Reserved30                       = 30,  // Reserved
	    Reserved31                       = 31,  // Reserved
	    GlobalMidiChannel1               = 32,  // Global MIDI channel: 1 [*]
	    GlobalMidiChannel2               = 33,  // Global MIDI channel: 2 [*]
	    GlobalMidiChannel3               = 34,  // Global MIDI channel: 3 [*]
	    GlobalMidiChannel4               = 35,  // Global MIDI channel: 4 [*]
	    GlobalMidiChannel5               = 36,  // Global MIDI channel: 5 [*]
	    GlobalMidiChannel6               = 37,  // Global MIDI channel: 6 [*]
	    GlobalMidiChannel7               = 38,  // Global MIDI channel: 7 [*]
	    GlobalMidiChannel8               = 39,  // Global MIDI channel: 8 [*]
	    GlobalMidiChannel9               = 40,  // Global MIDI channel: 9 [*]
	    GlobalMidiChannel10              = 41,  // Global MIDI channel: 10 [*]
	    GlobalMidiChannel11              = 42,  // Global MIDI channel: 11 [*]
	    GlobalMidiChannel12              = 43,  // Global MIDI channel: 12 [*]
	    GlobalMidiChannel13              = 44,  // Global MIDI channel: 13 [*]
	    GlobalMidiChannel14              = 45,  // Global MIDI channel: 14 [*]
	    GlobalMidiChannel15              = 46,  // Global MIDI channel: 15 [*]
	    GlobalMidiChannel16              = 47,  // Global MIDI channel: 16 [*]
	    PartMidiChannel1                 = 48,  // Part MIDI channel: 1
	    PartMidiChannel2                 = 49,  // Part MIDI channel: 2
	    PartMidiChannel3                 = 50,  // Part MIDI channel: 3
	    PartMidiChannel4                 = 51,  // Part MIDI channel: 4
	    PartMidiChannel5                 = 52,  // Part MIDI channel: 5
	    PartMidiChannel6                 = 53,  // Part MIDI channel: 6
	    PartMidiChannel7                 = 54,  // Part MIDI channel: 7
	    PartMidiChannel8                 = 55,  // Part MIDI channel: 8
	    PartMidiChannel9                 = 56,  // Part MIDI channel: 9
	    PartMidiChannel10                = 57,  // Part MIDI channel: 10
	    PartMidiChannel11                = 58,  // Part MIDI channel: 11
	    PartMidiChannel12                = 59,  // Part MIDI channel: 12
	    PartMidiChannel13                = 60,  // Part MIDI channel: 13
	    PartMidiChannel14                = 61,  // Part MIDI channel: 14
	    PartMidiChannel15                = 62,  // Part MIDI channel: 15
	    PartMidiChannel16                = 63,  // Part MIDI channel: 16
	    PartMidiChannelOmni              = 64,  // Part MIDI channel: Omni
	    PartMidiChannelGlobal            = 65,  // Part MIDI channel: Global
	    SysexRxDisabled                  = 66,  // Sysex Rx: Disabled [*]
	    SysexRxNormal                    = 67,  // Sysex Rx: Normal (Rx as sent) [*]
	    SysexRxAllProgsToBankA           = 68,  // Sysex Rx: All Progs to bank A [*]
	    SysexRxAllProgsToBankB           = 69,  // Sysex Rx: All Progs to bank B [*]
	    SysexRxAllProgsToBankC           = 70,  // Sysex Rx: All Progs to bank C [*]
	    SysexRxAllProgsToBankD           = 71,  // Sysex Rx: All Progs to bank D [*]
	    SysexRxAllPerfsToBankA           = 72,  // Sysex Rx: All Perfs to bank A [*]
	    SysexRxAllPerfsToBankB           = 73,  // Sysex Rx: All Perfs to bank B [*]
	    SysexRxAllProgsToBankE           = 74,  // Sysex Rx: All Progs to bank E [*]
	    SysexRxAllProgsToBankF           = 75,  // Sysex Rx: All Progs to bank F [*]
	    SysexRxAllProgsToBankG           = 76,  // Sysex Rx: All Progs to bank G [*]
	    SysexRxAllProgsToBankH           = 77,  // Sysex Rx: All Progs to bank H [*]
	    SysexRxAllPerfsToBankC           = 78,  // Sysex Rx: All Perfs to bank C [*]
	    SysexRxAllPerfsToBankD           = 79,  // Sysex Rx: All Perfs to bank D [*]
	    PartVelocityCurveNormal          = 80,  // Part velocity curve: Normal
	    PartVelocityCurveInverse         = 81,  // Part velocity curve: Inverse
	    PartVelocityCurveCrossFadeHigh   = 82,  // Part velocity curve: Cross fade - high
	    PartVelocityCurveCrossFadeLow    = 83,  // Part velocity curve: Cross fade - low
	    PartVelocityCurveToValue60       = 84,  // Part velocity curve: To value 60
	    PartVelocityCurveFromValue61     = 85,  // Part velocity curve: From value 61
	    PartVelocityCurveToValue70       = 86,  // Part velocity curve: To value 70
	    PartVelocityCurveFromValue71     = 87,  // Part velocity curve: From value 71
	    PartVelocityCurveToValue80       = 88,  // Part velocity curve: To value 80
	    PartVelocityCurveFromValue81     = 89,  // Part velocity curve: From value 81
	    PartVelocityCurveToValue90       = 90,  // Part velocity curve: To value 90
	    PartVelocityCurveFromValue91     = 91,  // Part velocity curve: From value 91
	    PartVelocityCurveToValue100      = 92,  // Part velocity curve: To value 100
	    PartVelocityCurveFromValue101    = 93,  // Part velocity curve: From value 101
	    PartVelocityCurveToValue110      = 94,  // Part velocity curve: To value 110
	    PartVelocityCurveFromValue111    = 95,  // Part velocity curve: From value 111
	    DelayRatio1to1                   = 96,  // Delay ratio: 1:1
	    DelayRatio1to0_75                = 97,  // Delay ratio: 1:0.75
	    DelayRatio0_75to1                = 98,  // Delay ratio: 0.75:1
	    DelayRatio1to0_66                = 99,  // Delay ratio: 1:0.66
	    DelayRatio0_66to1                = 100, // Delay ratio: 0.66:1
	    DelayRatio1to0_5                 = 101, // Delay ratio: 1:0.5
	    DelayRatio0_5to1                 = 102, // Delay ratio: 0.5:1
	    DelayRatio1to0_33                = 103, // Delay ratio: 1:0.33
	    DelayRatio0_33to1                = 104, // Delay ratio: 0.33:1
	    DelayRatio1to0_25                = 105, // Delay ratio: 1:0.25
	    DelayRatio0_25to1                = 106, // Delay ratio: 0.25:1
	    Reserved107                      = 107, // Reserved
	    Reserved108                      = 108, // Reserved
	    Reserved109                      = 109, // Reserved
	    Reserved110                      = 110, // Reserved
	    Reserved111                      = 111, // Reserved
	    Reserved112                      = 112, // Reserved
	    Reserved113                      = 113, // Reserved
	    Reserved114                      = 114, // Reserved
	    Reserved115                      = 115, // Reserved
	    Reserved116                      = 116, // Reserved
	    Reserved117                      = 117, // Reserved
	    Reserved118                      = 118, // Reserved
	    Reserved119                      = 119, // Reserved
	    Reserved120                      = 120, // Reserved
	    Reserved121                      = 121, // Reserved
	    Reserved122                      = 122, // Reserved
	    Reserved123                      = 123, // Reserved
	    Reserved124                      = 124, // Reserved
	    Reserved125                      = 125, // Reserved
	    Reserved126                      = 126, // Reserved
	    Reserved127                      = 127  // Reserved
	};

	enum class PackedNRPN110 : uint8_t
	{
	    ArpSync32ndTriplet              = 0,   // Arp sync: 32nd triplet
	    ArpSync32nd                     = 1,   // Arp sync: 32nd
	    ArpSync16thTriplet              = 2,   // Arp sync: 16th triplet
	    ArpSync16th                     = 3,   // Arp sync: 16th
	    ArpSync8thTriplet               = 4,   // Arp sync: 8th triplet
	    ArpSync16thDotted               = 5,   // Arp sync: 16th dotted
	    ArpSync8th                      = 6,   // Arp sync: 8th
	    ArpSync4thTriplet               = 7,   // Arp sync: 4th triplet
	    ArpSync8thDotted                = 8,   // Arp sync: 8th dotted
	    ArpSync4th                      = 9,   // Arp sync: 4th
	    ArpSync2ndTriplet               = 10,  // Arp sync: 2nd triplet
	    ArpSync4thDotted                = 11,  // Arp sync: 4th dotted
	    ArpSync2nd                      = 12,  // Arp sync: 2nd
	    ArpSync1BarTriplet              = 13,  // Arp sync: 1 bar triplet
	    ArpSync2ndDotted                = 14,  // Arp sync: 2nd dotted
	    ArpSync1Bar                     = 15,  // Arp sync: 1 bar
	    ArpSync2BarTriplet              = 16,  // Arp sync: 2 bar triplet
	    ArpSync1BarDotted               = 17,  // Arp sync: 1 bar dotted
	    ArpSync2Bars                    = 18,  // Arp sync: 2 bars
	    ArpSync4BarTriplet              = 19,  // Arp sync: 4 bar triplet
	    ArpSync3Bars                    = 20,  // Arp sync: 3 bars
	    ArpSync5BarTriplet              = 21,  // Arp sync: 5 bar triplet
	    ArpSync4Bars                    = 22,  // Arp sync: 4 bars
	    ArpSync3BarDotted               = 23,  // Arp sync: 3 bar dotted
	    ArpSync7BarTriplet              = 24,  // Arp sync: 7 bar triplet
	    ArpSync5Bars                    = 25,  // Arp sync: 5 bars
	    ArpSync8BarTriplet              = 26,  // Arp sync: 8 bar triplet
	    ArpSync6Bars                    = 27,  // Arp sync: 6 bars
	    ArpSync7Bars                    = 28,  // Arp sync: 7 bars
	    ArpSync5BarDotted               = 29,  // Arp sync: 5 bar dotted
	    ArpSync8Bars                    = 30,  // Arp sync: 8 bars
	    ArpSync6BarDotted               = 31,  // Arp sync: 6 bar dotted
	    ArpSync7BarDotted               = 32,  // Arp sync: 7 bar dotted
	    ArpSync8BarDotted               = 33,  // Arp sync: 8 bar dotted
	    GlobalRxProgChEnabled           = 34,  // Global Rx prog ch: Enabled [*]
	    GlobalRxProgChFaves             = 35,  // Global Rx prog ch: Faves [*]
	    GlobalRxProgChDisabled          = 36,  // Global Rx prog ch: Disabled [*]
	    FavesEditBankArpMono            = 37,  // Faves edit bank: Arp Mono [*]
	    FavesEditBankArpPoly            = 38,  // Faves edit bank: Arp Poly [*]
	    FavesEditBankArpUser            = 39,  // Faves edit bank: Arp User() [*]
	    LFO1SyncOff                     = 40,  // LFO 1 sync: Off
	    LFO1Sync32ndTriplet             = 41,  // LFO 1 sync: 32nd triplet
	    LFO1Sync32nd                    = 42,  // LFO 1 sync: 32nd
	    LFO1Sync16thTriplet             = 43,  // LFO 1 sync: 16th triplet
	    LFO1Sync16th                    = 44,  // LFO 1 sync: 16th
	    LFO1Sync8thTriplet              = 45,  // LFO 1 sync: 8th triplet
	    LFO1Sync16thDotted              = 46,  // LFO 1 sync: 16th dotted
	    LFO1Sync8th                     = 47,  // LFO 1 sync: 8th
	    LFO1Sync4thTriplet              = 48,  // LFO 1 sync: 4th triplet
	    LFO1Sync8thDotted               = 49,  // LFO 1 sync: 8th dotted
	    LFO1Sync4th                     = 50,  // LFO 1 sync: 4th
	    LFO1Sync2ndTriplet              = 51,  // LFO 1 sync: 2nd triplet
	    LFO1Sync4thDotted               = 52,  // LFO 1 sync: 4th dotted
	    LFO1Sync2nd                     = 53,  // LFO 1 sync: 2nd
	    LFO1Sync1BarTriplet             = 54,  // LFO 1 sync: 1 bar triplet
	    LFO1Sync2ndDotted               = 55,  // LFO 1 sync: 2nd dotted
	    LFO1Sync1Bar                    = 56,  // LFO 1 sync: 1 bar
	    LFO1Sync2BarTriplet             = 57,  // LFO 1 sync: 2 bar triplet
	    LFO1Sync1BarDotted              = 58,  // LFO 1 sync: 1 bar dotted
	    LFO1Sync2Bars                   = 59,  // LFO 1 sync: 2 bars
	    LFO1Sync4BarTriplet             = 60,  // LFO 1 sync: 4 bar triplet
	    LFO1Sync3Bars                   = 61,  // LFO 1 sync: 3 bars
	    LFO1Sync5BarTriplet             = 62,  // LFO 1 sync: 5 bar triplet
	    LFO1Sync4Bars                   = 63,  // LFO 1 sync: 4 bars
	    LFO1Sync3BarDotted              = 64,  // LFO 1 sync: 3 bar dotted
	    LFO1Sync7BarTriplet             = 65,  // LFO 1 sync: 7 bar triplet
	    LFO1Sync5Bars                   = 66,  // LFO 1 sync: 5 bars
	    LFO1Sync8BarTriplet             = 67,  // LFO 1 sync: 8 bar triplet
	    LFO1Sync6Bars                   = 68,  // LFO 1 sync: 6 bars
	    LFO1Sync7Bars                   = 69,  // LFO 1 sync: 7 bars
	    LFO1Sync5BarDotted              = 70,  // LFO 1 sync: 5 bar dotted
	    LFO1Sync8Bars                   = 71,  // LFO 1 sync: 8 bars
	    LFO1Sync6BarDotted              = 72,  // LFO 1 sync: 6 bar dotted
	    LFO1Sync7BarDotted              = 73,  // LFO 1 sync: 7 bar dotted
	    LFO1Sync8BarDotted              = 74,  // LFO 1 sync: 8 bar dotted
	    GlobalRxControllersEnabled      = 75,  // Global Rx controllers: Enabled [*]
	    PartProgChangeFilterOff         = 76,  // Part prog change filter Off
	    PartProgChangeFilterOn          = 77,  // Part prog change filter On
	    ArpOutputRangingOn              = 78,  // Arp output ranging On
	    ArpOutputRangingOff             = 79,  // Arp output ranging Off
	    LFO2SyncOff                     = 80,  // LFO 2 sync: Off
	    LFO2Sync32ndTriplet             = 81,  // LFO 2 sync: 32nd triplet
	    LFO2Sync32nd                    = 82,  // LFO 2 sync: 32nd
	    LFO2Sync16thTriplet             = 83,  // LFO 2 sync: 16th triplet
	    LFO2Sync16th                    = 84,  // LFO 2 sync: 16th
	    LFO2Sync8thTriplet              = 85,  // LFO 2 sync: 8th triplet
	    LFO2Sync16thDotted              = 86,  // LFO 2 sync: 16th dotted
	    LFO2Sync8th                     = 87,  // LFO 2 sync: 8th
	    LFO2Sync4thTriplet              = 88,  // LFO 2 sync: 4th triplet
	    LFO2Sync8thDotted               = 89,  // LFO 2 sync: 8th dotted
	    LFO2Sync4th                     = 90,  // LFO 2 sync: 4th
	    LFO2Sync2ndTriplet              = 91,  // LFO 2 sync: 2nd triplet
	    LFO2Sync4thDotted               = 92,  // LFO 2 sync: 4th dotted
	    LFO2Sync2nd                     = 93,  // LFO 2 sync: 2nd
	    LFO2Sync1BarTriplet             = 94,  // LFO 2 sync: 1 bar triplet
	    LFO2Sync2ndDotted               = 95,  // LFO 2 sync: 2nd dotted
	    LFO2Sync1Bar                    = 96,  // LFO 2 sync: 1 bar
	    LFO2Sync2BarTriplet             = 97,  // LFO 2 sync: 2 bar triplet
	    LFO2Sync1BarDotted              = 98,  // LFO 2 sync: 1 bar dotted
	    LFO2Sync2Bars                   = 99,  // LFO 2 sync: 2 bars
	    LFO2Sync4BarTriplet             = 100, // LFO 2 sync: 4 bar triplet
	    LFO2Sync3Bars                   = 101, // LFO 2 sync: 3 bars
	    LFO2Sync5BarTriplet             = 102, // LFO 2 sync: 5 bar triplet
	    LFO2Sync4Bars                   = 103, // LFO 2 sync: 4 bars
	    LFO2Sync3BarDotted              = 104, // LFO 2 sync: 3 bar dotted
	    LFO2Sync7BarTriplet             = 105, // LFO 2 sync: 7 bar triplet
	    LFO2Sync5Bars                   = 106, // LFO 2 sync: 5 bars
	    LFO2Sync8BarTriplet             = 107, // LFO 2 sync: 8 bar triplet
	    LFO2Sync6Bars                   = 108, // LFO 2 sync: 6 bars
	    LFO2Sync7Bars                   = 109, // LFO 2 sync: 7 bars
	    LFO2Sync5BarDotted              = 110, // LFO 2 sync: 5 bar dotted
	    LFO2Sync8Bars                   = 111, // LFO 2 sync: 8 bars
	    LFO2Sync6BarDotted              = 112, // LFO 2 sync: 6 bar dotted
	    LFO2Sync7BarDotted              = 113, // LFO 2 sync: 7 bar dotted
	    LFO2Sync8BarDotted              = 114, // LFO 2 sync: 8 bar dotted
	    GlobalRxControllersDisabled     = 115, // Global Rx controllers: Disabled [*]
	    PartControllerFilterOff         = 116, // Part controller filter Off
	    PartControllerFilterOn          = 117, // Part controller filter On
	    PartPedalBreathOff              = 118, // Part pedal / breath Off
	    PartPedalBreathOn               = 119, // Part pedal / breath On
	    Reserved120                     = 120, // Reserved
	    Reserved121                     = 121, // Reserved
	    Reserved122                     = 122, // Reserved
	    Reserved123                     = 123, // Reserved
	    Reserved124                     = 124, // Reserved
	    Reserved125                     = 125, // Reserved
	    PartSustainRxOptionPartMute     = 126, // Part Sustain Rx option: Part mute
	    PartSustainRxOptionPartMuteF    = 127  // Part Sustain Rx option: Part mute (f)
	};

	enum class PackedNRPN113 : uint8_t
	{
	    PartPolyphonyOff                 = 0,   // Part polyphony: Off
	    PartProgramPolyphonyMono         = 1,   // Part/Program polyphony: Mono
	    PartProgramPolyphonyPoly         = 2,   // Part/Program polyphony: Poly
	    PartPolyphonyProg                = 3,   // Part polyphony: Prog
	    Reserved4                        = 4,   // Reserved
	    Reserved5                        = 5,   // Reserved
	    Reserved6                        = 6,   // Reserved
	    Reserved7                        = 7,   // Reserved
	    Reserved8                        = 8,   // Reserved
	    Reserved9                        = 9,   // Reserved
	    Reserved10                       = 10,  // Reserved
	    Reserved11                       = 11,  // Reserved
	    PedalSw3PedalR                   = 12,  // Pedal / sw3: Pedal-R [*]
	    PedalSw3PedalT                   = 13,  // Pedal / sw3: Pedal-T [*]
	    PedalSw3Switch                   = 14,  // Pedal / sw3: Switch [*]
	    PedalSw3SwitchI                  = 15,  // Pedal / sw3: Switch-I [*]
	    VocSibilanceTypeHpass            = 16,  // Voc sibilance type: Hpass [*]
	    VocSibilanceTypeNoise            = 17,  // Voc sibilance type: Noise [*]
	    VocoderInputAudioInput1          = 18,  // Vocoder input: Audio input (1) [*]
	    VocoderInputAudioInput3          = 19,  // Vocoder input: Audio input (3) [*]
	    VocoderInputPart1                = 20,  // Vocoder input: Part 1 [*]
	    VocoderInputPart2                = 21,  // Vocoder input: Part 2 [*]
	    VocoderInputPart3                = 22,  // Vocoder input: Part 3 [*]
	    VocoderInputPart4                = 23,  // Vocoder input: Part 4 [*]
	    VocoderInputPart5                = 24,  // Vocoder input: Part 5 [*]
	    VocoderInputPart6                = 25,  // Vocoder input: Part 6 [*]
	    VocoderInputPart7                = 26,  // Vocoder input: Part 7 [*]
	    VocoderInputPart8                = 27,  // Vocoder input: Part 8 [*]
	    VocoderInsertPart1               = 28,  // Vocoder insert: Part 1 [*]
	    VocoderInsertPart2               = 29,  // Vocoder insert: Part 2 [*]
	    VocoderInsertPart3               = 30,  // Vocoder insert: Part 3 [*]
	    VocoderInsertPart4               = 31,  // Vocoder insert: Part 4 [*]
	    VocoderInsertPart5               = 32,  // Vocoder insert: Part 5 [*]
	    VocoderInsertPart6               = 33,  // Vocoder insert: Part 6 [*]
	    VocoderInsertPart7               = 34,  // Vocoder insert: Part 7 [*]
	    VocoderInsertPart8               = 35,  // Vocoder insert: Part 8 [*]
	    EffectsConfigDpRpC               = 36,  // Effects config: D + R + C
	    EffectsConfigDgRgC               = 37,  // Effects config: D > R > C
	    EffectsConfigDgCgR               = 38,  // Effects config: D > C > R
	    EffectsConfigRgDgC               = 39,  // Effects config: R > D > C
	    EffectsConfigRgCgD               = 40,  // Effects config: R > C > D
	    EffectsConfigCgDgR               = 41,  // Effects config: C > D > R
	    EffectsConfigCgRgD               = 42,  // Effects config: C > R > D
	    EffectsConfigDpbRgCb             = 43,  // Effects config: D + [R > C]
	    EffectsConfigDpbCgRb             = 44,  // Effects config: D + [C > R]
	    EffectsConfigRpbDgCb             = 45,  // Effects config: R + [D > C]
	    EffectsConfigRpbCgDb             = 46,  // Effects config: R + [C > D]
	    EffectsConfigCpbDgRb             = 47,  // Effects config: C + [D > R]
	    EffectsConfigCpbRgDb             = 48,  // Effects config: C + [R > D]
	    EffectsConfigDgbRpCb             = 49,  // Effects config: D > [R + C]
	    EffectsConfigRgbDpCb             = 50,  // Effects config: R > [D + C]
	    EffectsConfigCgbDpRb             = 51,  // Effects config: C > [D + R]
	    EffectsConfigbRpCbgD             = 52,  // Effects config: [R + C] > D
	    EffectsConfigbDpCbgR             = 53,  // Effects config: [D + C] > R
	    EffectsConfigbDpRbgC             = 54,  // Effects config: [D + R] > C
	    Part1MuteOff                     = 55,  // Part 1 mute Off [*]
	    Part2MuteOff                     = 56,  // Part 2 mute Off [*]
	    Part3MuteOff                     = 57,  // Part 3 mute Off [*]
	    Part4MuteOff                     = 58,  // Part 4 mute Off [*]
	    Part5MuteOff                     = 59,  // Part 5 mute Off [*]
	    Part6MuteOff                     = 60,  // Part 6 mute Off [*]
	    Part7MuteOff                     = 61,  // Part 7 mute Off [*]
	    Part8MuteOff                     = 62,  // Part 8 mute Off [*]
	    Part1MuteOn                      = 63,  // Part 1 mute On [*]
	    Part2MuteOn                      = 64,  // Part 2 mute On [*]
	    Part3MuteOn                      = 65,  // Part 3 mute On [*]
	    Part4MuteOn                      = 66,  // Part 4 mute On [*]
	    Part5MuteOn                      = 67,  // Part 5 mute On [*]
	    Part6MuteOn                      = 68,  // Part 6 mute On [*]
	    Part7MuteOn                      = 69,  // Part 7 mute On [*]
	    Part8MuteOn                      = 70,  // Part 8 mute On [*]
	    PassToEffectsProgramOnly         = 71,  // Pass to effects: Program only
	    PassToEffectsAudioInput1Only     = 72,  // Pass to effects: Audio input (1) only
	    PassToEffectsProgramInput1       = 73,  // Pass to effects: Program & Input (1)
	    PassToEffectsAudioInput2Only     = 74,  // Pass to effects: Audio input (2) only
	    PassToEffectsProgramInput2       = 75,  // Pass to effects: Program & Input (2)
	    SelectPart1                      = 76,  // Select Part 1 [*]
	    SelectPart2                      = 77,  // Select Part 2 [*]
	    SelectPart3                      = 78,  // Select Part 3 [*]
	    SelectPart4                      = 79,  // Select Part 4 [*]
	    SelectPart5                      = 80,  // Select Part 5 [*]
	    SelectPart6                      = 81,  // Select Part 6 [*]
	    SelectPart7                      = 82,  // Select Part 7 [*]
	    SelectPart8                      = 83,  // Select Part 8 [*]
	    ArpPartEditViaKlotOff            = 84,  // Arp part edit via klot: Off [*]
	    ArpPartEditViaKlotOn             = 85,  // Arp part edit via klot: On [*]
	    ArpPartEditViaKlotNoteOnly       = 86,  // Arp part edit via klot: Note only [*]
	    ArpPartEditViaKlotVelOnly        = 87,  // Arp part edit via klot: Vel only [*]
	    ArpPartEditViaKlotGateOnly       = 88,  // Arp part edit via klot: Gate only [*]
	    BreathModeAbsolute               = 89,  // Breath mode: Absolute [*]
	    BreathModeModPlus                = 90,  // Breath mode: Mod + [*]
	    BreathModeModMinus               = 91,  // Breath mode: Mod - [*]
	    Reserved92                       = 92,  // Reserved
	    Reserved93                       = 93,  // Reserved
	    Reserved94                       = 94,  // Reserved
	    Reserved95                       = 95,  // Reserved
	    VocoderSibilanceLevel0           = 96,  // Vocoder sibilance level 0 [*]
	    VocoderSibilanceLevel1           = 97,  // Vocoder sibilance level 1 [*]
	    VocoderSibilanceLevel2           = 98,  // Vocoder sibilance level 2 [*]
	    VocoderSibilanceLevel3           = 99,  // Vocoder sibilance level 3 [*]
	    VocoderSibilanceLevel4           = 100, // Vocoder sibilance level 4 [*]
	    VocoderSibilanceLevel5           = 101, // Vocoder sibilance level 5 [*]
	    VocoderSibilanceLevel6           = 102, // Vocoder sibilance level 6 [*]
	    VocoderSibilanceLevel7           = 103, // Vocoder sibilance level 7 [*]
	    VocoderSibilanceLevel8           = 104, // Vocoder sibilance level 8 [*]
	    VocoderSibilanceLevel9           = 105, // Vocoder sibilance level 9 [*]
	    VocoderSibilanceLevel10          = 106, // Vocoder sibilance level 10 [*]
	    VocoderSibilanceLevel11          = 107, // Vocoder sibilance level 11 [*]
	    VocoderSibilanceLevel12          = 108, // Vocoder sibilance level 12 [*]
	    VocoderSibilanceLevel13          = 109, // Vocoder sibilance level 13 [*]
	    VocoderSibilanceLevel14          = 110, // Vocoder sibilance level 14 [*]
	    VocoderSibilanceLevel15          = 111, // Vocoder sibilance level 15 [*]
	    VocoderWidth0                    = 112, // Vocoder width 0 [*]
	    VocoderWidth1                    = 113, // Vocoder width 1 [*]
	    VocoderWidth2                    = 114, // Vocoder width 2 [*]
	    VocoderWidth3                    = 115, // Vocoder width 3 [*]
	    VocoderWidth4                    = 116, // Vocoder width 4 [*]
	    VocoderWidth5                    = 117, // Vocoder width 5 [*]
	    VocoderWidth6                    = 118, // Vocoder width 6 [*]
	    VocoderWidth7                    = 119, // Vocoder width 7 [*]
	    VocoderWidth8                    = 120, // Vocoder width 8 [*]
	    VocoderWidth9                    = 121, // Vocoder width 9 [*]
	    VocoderWidth10                   = 122, // Vocoder width 10 [*]
	    VocoderWidth11                   = 123, // Vocoder width 11 [*]
	    VocoderWidth12                   = 124, // Vocoder width 12 [*]
	    VocoderWidth13                   = 125, // Vocoder width 13 [*]
	    VocoderWidth14                   = 126, // Vocoder width 14 [*]
	    VocoderWidth15                   = 127  // Vocoder width 15 [*]
	};

	void toEvents(std::vector<synthLib::SMidiEvent>& _events, NRPN _nrpn, uint8_t _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN0 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN1 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN84 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN100 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN109 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN110 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);
	void toEvents(std::vector<synthLib::SMidiEvent>& _events, PackedNRPN113 _value, synthLib::MidiEventSource _source = synthLib::MidiEventSource::Unknown, uint32_t _offset = 0);

	std::string_view toString(MidiController _cc);
	std::string_view toString(NRPN _cc);
	std::string_view toString(PackedNRPN0 _cc);
	std::string_view toString(PackedNRPN1 _cc);
	std::string_view toString(PackedNRPN84 _cc);
	std::string_view toString(PackedNRPN100 _cc);
	std::string_view toString(PackedNRPN109 _cc);
	std::string_view toString(PackedNRPN110 _cc);
	std::string_view toString(PackedNRPN113 _cc);

	// The space the front panel's name editor inserts is 0x18, not 0x20; the display shows it blank. Names entered on
	// a synth carry it between their words, in the patch archives of every model.
	constexpr uint8_t NameEditorSpace = 0x18;

	// The 16-byte name of a program or performance at _offset of its dump, without its trailing spaces
	std::string readName(const uint8_t* _data, size_t _size, size_t _offset);
	// Writes a UTF-8 name there, padded with spaces. A character the synth does not have becomes a question mark: a byte
	// above 0x7f would make the dump invalid
	void writeName(uint8_t* _data, size_t _size, size_t _offset, const std::string& _name);

	// The second line of the display's main screen names what plays: "Prog A000" for program 0 of bank A, "Perf A000"
	// for a performance, "Drum d023" for slot 23 of drum map d. Finds _word ("Prog ", "Perf " or "Drum ") followed by a
	// bank letter and three digits in _line and returns those; false on every other screen.
	bool findDisplayedPatch(const std::string& _line, const char* _word, char& _bank, int& _number);

	// The 2 x 22 characters of the LCD, from a front panel frame the device sends (synthLib::fp LcdText); false for any
	// other frame
	bool getLcdText(const synthLib::SysexBuffer& _frame, std::string& _text);
}
