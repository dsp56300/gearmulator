#pragma once

#include <cstdint>

#include "wLib/wMidiTypes.h"

namespace mqLib
{
	enum MidiHeaderByte : uint8_t
	{
		IdQ = 0x0f,
		IdMicroQ = 0x10,
	};

	enum class SysexCommand : uint8_t
	{
		Invalid = 0xff,

		SingleRequest = 0x00, SingleDump = 0x10, SingleParameterChange = 0x20, SingleParameterRequest = 0x30,
		MultiRequest  = 0x01, MultiDump  = 0x11, MultiParameterChange  = 0x21, MultiParameterRequest  = 0x31,
		DrumRequest	  = 0x02, DrumDump   = 0x12, DrumParameterChange   = 0x22, DrumParameterRequest   = 0x32,
		PatternRequest = 0x03, PatternDump = 0x13,	// Q step sequencer pattern (PATD). No single-parameter access (OS 3.02 ignores PATP)
		GlobalRequest = 0x04, GlobalDump = 0x14, GlobalParameterChange = 0x24, GlobalParameterRequest = 0x34,
		ModeRequest   = 0x07, ModeDump   = 0x17, ModeParameterChange   = 0x27, ModeParameterRequest   = 0x37,
	};

	enum class MidiBufferNum : uint8_t
	{
		DeprecatedSingleBankA = 0x00,
		DeprecatedSingleBankB = 0x01,
		DeprecatedSingleBankC = 0x02,
		DeprecatedSingleBankX = 0x03,
		AllSounds = 0x10,
		SingleEditBufferSingleMode = 0x20,
		SingleEditBufferMultiMode = 0x30,
		EditBufferSingleLayer = 0x30,
		EditBufferDrumMap = 0x30,
		SingleBankA = 0x40,
		SingleBankB = 0x41,
		SingleBankC = 0x42,
		SingleBankX = 0x48,

		DeprecatedMultiBankInternal = 0x00,
		DeprecatedMultiBankCard = 0x03,
		MultiEditBuffer = 0x20,
		MultiBankInternal = 0x40,
		MultiBankCard = 0x48,

		DeprecatedDrumBankInternal = 0x00,
		DeprecatedDrumBankCard = 0x01,
		DrumEditBuffer = 0x20,
		DrumBankInternal = 0x40,
		DrumBankCard = 0x48,	// ?? midi doc says $40, but that is for the internal one, assuming 48 is meant, similar to all other card buffers
	};

	enum class MidiSoundLocation : uint8_t
	{
		AllSinglesBankA = 0x40,
		AllSinglesBankB,
		AllSinglesBankC,
		AllSinglesBankX = 0x48,
		EditBufferCurrentSingle = 0x00,
		EditBufferFirstMultiSingle = 0x00,
		EditBufferFirstSingleLayer = 0x00,
		EditBufferFirstDrumMapInstrument = 0x10,
	};

	namespace mq
	{
		constexpr uint32_t g_singleNameLength = 16;
		constexpr uint32_t g_singleNameOffset = 370;

		constexpr uint32_t g_categoryLength = 4;
		constexpr uint32_t g_categoryOffset = 386;

		// a drum map carries a name just like a multi does, but at its own offset
		constexpr uint32_t g_drumMapNameLength = 16;
		constexpr uint32_t g_drumMapNameOffset = 375;
	};

	namespace q
	{
		constexpr uint32_t g_singleNameLength = 16;
		constexpr uint32_t g_singleNameOffset = 371;

		constexpr uint32_t g_categoryLength = 4;
		constexpr uint32_t g_categoryOffset = 387;

		// current sound format version of a single (SDAT index 0), the Q converts older formats on receipt
		constexpr uint8_t g_singleVersion = 9;

		// Xphorm (SDAT indices): the sound blends toward the stored program bank/number while the Mod Wheel
		// (mode 1) or Pressure (mode 2) moves. The firmware (OS 3.02) keeps a copy of that program per part and
		// reads it again whenever bank or number are written, and on the current part when a sound dump arrives.
		// It blends all parameters when the source moves or a sound dump arrives, a single one when its value
		// changes. Programs are stored only when addressed with the bank numbers that the MIDI spec calls
		// deprecated (0 to 2 = A to C), a store also replaces the sound of every part that plays that program.
		constexpr uint32_t g_xphormMode = 125;
		constexpr uint32_t g_xphormBank = 126;
		constexpr uint32_t g_xphormNumber = 127;
	};

	enum class GlobalParameter : uint8_t
	{
		// Global data
		Version,

		// Initial instrument settings
		InstrumentSelection = 20,
		SingleMultiMode = 21,
		MultiNumber = 22,

		// Instr. 1-4
		InstrumentASingleNumber = 1,	InstrumentBSingleNumber,	InstrumentCSingleNumber,	InstrumentDSingleNumber,
		InstrumentABankNumber = 9,		InstrumentBBankNumber,		InstrumentCBankNumber,		InstrumentDBankNumber,

		// Pedal/CV
		PedalOffset = 70,
		PedalGain,
		PedalCurve,
		PedalControl,

		// MIDI Setup
		Tuning = 5,
		Transpose,
		ControllerSend,
		ControllerReceive,
		ControllerW = 53,
		ControllerX,
		ControllerY,
		ControllerZ,
		ArpSend = 15,
		Clock = 19,
		MidiChannel = 24,
		SysExDeviceId,
		LocalControl,

		// Program change
		ProgramChangeRx = 57,
		ProgramChangeTx = 74,

		// Display Setup
		PopupTime = 27,
		LabelTime,
		DisplayContrast,

		// Keyboard setp
		OnVelocityCurve = 30,
		ReleaseVelocityCurve,
		PressureCurve,

		// External input
		InputGain = 33,

		// FX setup
		GlobalLinkFX2 = 35,

		// Mix in
		Send = 58,
		Level
	};

	// The GlobalParameter enum values above ARE the byte offsets into the 200-byte global
	// data block (GDATA) on the microQ. The Waldorf Q lays its global data out completely
	// differently (MIDI spec section 2.4.5), so translate a logical parameter to the Q's
	// offset when running as a Q. The returned offset doubles as the GlobalParameterChange
	// address: page = index >> 7, PAL = index & 0x7f. Parameters the Q does not have fall
	// back to the microQ offset.
	inline uint32_t getGlobalParameterIndex(GlobalParameter _p, const bool _isQ)
	{
		if(!_isQ)
			return static_cast<uint32_t>(_p);

		switch(_p)
		{
		// initial instrument settings + per-instrument sound/bank numbers
		case GlobalParameter::InstrumentASingleNumber:	return 0;
		case GlobalParameter::InstrumentBSingleNumber:	return 1;
		case GlobalParameter::InstrumentCSingleNumber:	return 2;
		case GlobalParameter::InstrumentDSingleNumber:	return 3;
		case GlobalParameter::InstrumentABankNumber:	return 16;
		case GlobalParameter::InstrumentBBankNumber:	return 17;
		case GlobalParameter::InstrumentCBankNumber:	return 18;
		case GlobalParameter::InstrumentDBankNumber:	return 19;
		case GlobalParameter::InstrumentSelection:		return 32;
		case GlobalParameter::SingleMultiMode:			return 33;	// "Mode": 0 = Single, 1 = Multi
		case GlobalParameter::MultiNumber:				return 34;
		// pedals / CV (CV Pedal 1)
		case GlobalParameter::PedalOffset:				return 4;
		case GlobalParameter::PedalGain:				return 5;
		case GlobalParameter::PedalCurve:				return 6;
		case GlobalParameter::PedalControl:				return 7;
		// MIDI setup
		case GlobalParameter::Tuning:					return 12;
		case GlobalParameter::Transpose:				return 13;
		case GlobalParameter::ControllerSend:			return 14;
		case GlobalParameter::ControllerReceive:		return 15;
		case GlobalParameter::ControllerW:				return 23;
		case GlobalParameter::ControllerX:				return 24;
		case GlobalParameter::ControllerY:				return 25;
		case GlobalParameter::ControllerZ:				return 26;
		case GlobalParameter::ArpSend:					return 27;
		case GlobalParameter::Clock:					return 31;
		case GlobalParameter::MidiChannel:				return 36;
		case GlobalParameter::SysExDeviceId:			return 37;
		case GlobalParameter::LocalControl:				return 38;
		// program change
		case GlobalParameter::ProgramChangeRx:			return 21;
		case GlobalParameter::ProgramChangeTx:			return 46;
		// display setup
		case GlobalParameter::PopupTime:				return 39;	// Q: Display Timeout
		case GlobalParameter::DisplayContrast:			return 40;
		// keyboard setup
		case GlobalParameter::OnVelocityCurve:			return 41;
		case GlobalParameter::ReleaseVelocityCurve:		return 42;
		case GlobalParameter::PressureCurve:			return 43;
		case GlobalParameter::InputGain:				return 44;
		// mix in
		case GlobalParameter::Send:						return 71;
		case GlobalParameter::Level:					return 72;
		default:
			// microQ-only parameters (Version, LabelTime, GlobalLinkFX2) have no Q
			// equivalent - fall back to the microQ offset.
			return static_cast<uint32_t>(_p);
		}
	}

	enum class MultiParameter
	{
		Volume = 0,

		ControlW = 1,		ControlX,		ControlY,		ControlZ,

		Name00 = 16, Name01, Name02, Name03, Name04, Name05, Name06, Name07, Name08, Name09, Name10, Name11, Name12, Name13, Name14, Name15,

		Inst0SoundBank = 32,
		Inst0SoundNumber,
		Inst0MidiChannel,
		Inst0Volume,
		Inst0Transpose,
		Inst0Detune,
		Inst0Output,
		Inst0Flags,
		Inst0Pan,
		Inst0ReservedA,
		Inst0ReservedB,
		Inst0Pattern,
		Inst0VeloLow,
		Inst0VeloHigh,
		Inst0KeyLow,
		Inst0KeyHigh,
		Inst0MidiRxFlags,

		Inst0 = Inst0SoundBank,		Inst1 = 54,		Inst2 = 76,		Inst3 = 98,
		Inst4 = 120,				Inst5 = 142,	Inst6 = 164,	Inst7 = 186,
		Inst8 = 208,				Inst9 = 230,	Inst10 = 252,	Inst11 = 274,
		Inst12 = 296,				Inst13 = 318,	Inst14 = 340,	Inst15 = 362,

		Last = 378,

		Padding0,
		Padding1,
		Padding2,
		Padding3,
		Padding4,

		Count
	};

	enum SysexIndex
	{
		// first parameter of a dump
		IdxSingleBank = 5,
		IdxSingleProgram = 6,
		IdxSingleParamFirst = 7,
		IdxMultiParamFirst  = IdxSingleParamFirst,
		IdxDrumParamFirst   = IdxSingleParamFirst,
		IdxGlobalParamFirst = wLib::IdxBuffer,
		// all MOD messages carry a format byte (MODF, MIDI spec 2.1.9) before the payload:
		// F0 3E id dev 17 MODF FDAT CHK F7
		IdxModeFormat = wLib::IdxBuffer,
		IdxModeParamFirst = IdxModeFormat + 1,

		IdxSingleParamIndexH = wLib::IdxBuffer + 1,
		IdxSingleParamIndexL = IdxSingleParamIndexH + 1,
		IdxSingleParamValue  = IdxSingleParamIndexL + 1,

		IdxMultiParamIndexH = wLib::IdxBuffer,
		IdxMultiParamIndexL = IdxMultiParamIndexH + 1,
		IdxMultiParamValue  = IdxMultiParamIndexL + 1,

		IdxDrumParamIndexH = wLib::IdxBuffer,
		IdxDrumParamIndexL = IdxMultiParamIndexH + 1,
		IdxDrumParamValue  = IdxMultiParamIndexL + 1,

		IdxGlobalParamIndexH = wLib::IdxBuffer,
		IdxGlobalParamIndexL = IdxGlobalParamIndexH + 1,
		IdxGlobalParamValue  = IdxGlobalParamIndexL + 1,

		// MODP: F0 3E id dev 27 MODF PAH PAL MODV F7
		IdxModeParamIndexH = IdxModeFormat + 1,
		IdxModeParamIndexL = IdxModeParamIndexH + 1,
		IdxModeParamValue  = IdxModeParamIndexL + 1
	};

	// Values of GlobalParameter::Clock. The Q reacts to incoming MIDI clock only in the Auto
	// modes; in Internal it ignores it and runs on its own Tempo (Q manual, Global menu).
	enum class ClockMode : uint8_t
	{
		Internal = 0,	// ignore incoming MIDI clock, do not send it
		Send,			// ignore incoming MIDI clock, send it
		Auto,			// sync to incoming MIDI clock, send own clock if none is received
		AutoThru		// like Auto, additionally forwarding the clock
	};

	enum class BankSelectLSB : uint8_t
	{
		BsDeprecatedSingleBankA = 0x0,
		BsDeprecatedSingleBankB = 0x1,
		BsDeprecatedSingleBankC = 0x2,
		BsDeprecatedDrumBank = 0x4,
		BsSingleBankA = 0x40,
		BsSingleBankB = 0x41,
		BsSingleBankC = 0x42,
		BsDrumBank = 0x50,
		BsMultiBank = 0x60,
	};
}
