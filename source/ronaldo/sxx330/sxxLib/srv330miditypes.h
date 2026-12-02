#pragma once

#include <cstdint>

namespace sxxLib
{
namespace srv330
{
	// ================================================================
	// SysEx framing
	// ================================================================

	enum : uint8_t
	{
		kSysExStart         = 0xF0,
		kSysExEnd           = 0xF7,
		kManufacturerRoland = 0x41,
		// One Model ID per device in the family; the sysex is otherwise identical.
		kModelId            = 0x59,		// SRV-330
		kModelIdSde         = 0x5A,		// SDE-330
		kModelIdSdx         = 0x66,		// SDX-330
		kCmdRequestData1    = 0x11,		// RQ1
		kCmdDataSet1        = 0x12,		// DT1
	};

	enum : uint8_t
	{
		kDeviceIdMin = 0x00,
		kDeviceIdMax = 0x0F,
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
		// -------- Address areas (base addresses) --------
		kAddrBulkSystem         = makeAddr(0x00, 0x00, 0x00),
		kAddrBulkPrograms       = makeAddr(0x00, 0x08, 0x00),
		kAddrIndividualSystem   = makeAddr(0x10, 0x00, 0x00),
		kAddrIndividualPrograms = makeAddr(0x10, 0x08, 0x00),
		kAddrTemporaryBuffer    = makeAddr(0x20, 0x00, 0x00),
		kAddrDisplayData        = makeAddr(0x20, 0x01, 0x00),
		kAddrPanelControl       = makeAddr(0x20, 0x02, 0x00),
		kAddrInformation        = makeAddr(0x20, 0x03, 0x00),

		// Plugin-internal "Active Edit Buffer" address — well outside the protocol
		// manual's documented address space so it can never collide with anything a
		// real SRV-330 might respond to. Roland firmware ignores it; the V55 device
		// wrapper intercepts RQ1s targeting it and synthesises a proper DT1 reply
		// containing the active edit buffer in standard program-block sysex form.
		kAddrActiveEditBuffer   = makeAddr(0x30, 0x00, 0x00),

		// Plugin-internal too: a DT1 of a program's name field (kProgramNameSize nibble-bytes)
		// to this address renames the program in the active edit buffer, without loading it
		// again. Past the edit buffer's stride, so a block write never reaches it.
		kAddrActiveEditBufferName = makeAddr(0x30, 0x10, 0x00),

		// -------- Early Reflection / Ambiance / End-of-Bulk (bulk only) --------
		kAddrEarlyReflection    = makeAddr(0x0E, 0x00, 0x00),
		kAddrAmbianceTable      = makeAddr(0x0E, 0x20, 0x00),
		kAddrEndOfBulkMark      = makeAddr(0x0F, 0x7F, 0x7F),

		// -------- Program block layout --------
		kProgramBlockStride     = makeAddr(0x00, 0x08, 0x00),	// 1024 bytes per program
		kProgramNameStart       = 0x00,							// 18 chars × 2 nibble-bytes
		kProgramNameSize        = 36,
		kProgramNameEnd         = 0x23,							// last byte fixed zero
		kProgramAlgorithmNumber = 0x24,							// 2 nibble-bytes
		kProgramReserved        = 0x26,							// 2 nibble-bytes
		kProgramParamBase       = 0x28,							// 135 parameter slots
		kProgramParamSlotSize   = 6,							// 2 (number) + 4 (value)
		kProgramParamSlotCount  = 135,
		// SRV-330 only. Its 100 user programs are followed by 300 factory presets;
		// the SDE-330 and SDX-330 have 200 user programs and 100 presets each, so a
		// device-agnostic caller wants srv330::userProgramCount() instead.
		kProgramCount           = 100,
		kProgramNameMaxChars    = 17,							// byte 0x23 reserved

		// -------- System parameter offsets (within Bulk/IndividualSystem) --------
		kSystemOmniMode         = 0x00,							// 0=off, 1=on
		kSystemRxProgramChange  = 0x01,							// 0=no, 1=yes
		kSystemTxExpPedal       = 0x02,							// 0..31, 64..95=CC, 127=off
		kSystemBypassKeyDef     = 0x03,							// 0=BYPASS, 1=MUTE
		kSystemLcdContrast      = 0x04,							// 0..100
		kSystemProgramChangeMap = makeAddr(0x00, 0x01, 0x00),	// 128 entries × 4 nibble-bytes
		kSystemPcMapEntries     = 128,
		kSystemPcMapStride      = 4,

		// -------- Temporary buffer offsets --------
		kTempBufferParamNumber  = 0x00,							// 2 nibble-bytes
		kTempBufferParamValue   = 0x02,							// 4 nibble-bytes (signed 16-bit)
		kTempBufferSize         = 6,

		// -------- Display data offsets (ASCII, 0x20..0x7F) --------
		kDisplayLine1Offset     = 0x03,
		kDisplayLine1Length     = 0x11,
		kDisplayProgNumOffset   = 0x40,
		kDisplayProgNumLength   = 0x03,
		kDisplayLine2Offset     = 0x43,
		kDisplayLine2Length     = 0x11,
		kDisplayBlockEnd        = 0x54,

		// -------- Panel control offsets (write only) --------
		kPanelSwitchGroup1      = 0x00,
		kPanelSwitchGroup2      = 0x01,
		kPanelRotaryEncoder     = 0x02,
		kPanelMute              = 0x03,
		kPanelControlSwitch     = 0x04,
		kPanelLockMode          = 0x10,

		// -------- Information offsets (read only) --------
		kInfoModelNameLength    = 0x00,
		kInfoModelName          = 0x01,
		kInfoModelNameChars     = 7,
		kInfoSoftwareVersion    = 0x10,
		kInfoSoftwareVersionLen = 8,
		kInfoLevelMeterL        = 0x20,
		kInfoLevelMeterR        = 0x21,
		kInfoBlockEnd           = 0x22,
	};

	// ================================================================
	// Switch-group bit masks (Table-5)
	// ================================================================

	enum : uint8_t
	{
		// Group 1 byte (panel offset 0x00): 00ab_cdef
		kSwitchG1_Func2  = 1 << 5,
		kSwitchG1_Func3  = 1 << 4,
		kSwitchG1_Down   = 1 << 3,
		kSwitchG1_Page   = 1 << 2,
		kSwitchG1_Memory = 1 << 1,
		kSwitchG1_Bypass = 1 << 0,

		// Group 2 byte (panel offset 0x01): 00ab_cdef
		kSwitchG2_Program = 1 << 5,
		kSwitchG2_Func1   = 1 << 4,
		kSwitchG2_Up      = 1 << 3,
		kSwitchG2_Edit    = 1 << 2,
		kSwitchG2_System  = 1 << 1,
		kSwitchG2_Exit    = 1 << 0,
	};

	enum class RotaryDirection : uint8_t
	{
		Clockwise        = 0,
		CounterClockwise = 1,
	};

	// ================================================================
	// Level meter LED bits (Information 0x20 / 0x21): 0abc_defg
	// ================================================================

	enum : uint8_t
	{
		kLevelLedOver  = 1 << 6,
		kLevelLedP6dB  = 1 << 5,
		kLevelLed0dB   = 1 << 4,
		kLevelLedM3dB  = 1 << 3,
		kLevelLedM6dB  = 1 << 2,
		kLevelLedM10dB = 1 << 1,
		kLevelLedM20dB = 1 << 0,
	};

	// ================================================================
	// Algorithm numbers (Table-2.2.1)
	// ================================================================

	enum class Algorithm : uint8_t
	{
		Reverb1A = 0,
		Reverb1B,
		Reverb1C,
		Reverb1E,
		Reverb2AB,
		Reverb2AC,
		Reverb2AE,
		Reverb2BA,
		Reverb2BC,
		Reverb2BE,
		Reverb3A,
		Reverb3B,
		Reverb3C,
		Reverb3E,
		Reverb4A,
		Reverb4B,
		Reverb4C,
		Reverb4E,
		Reverb2xC,
		PlateA,
		PlateB,
		ReverbA_PlateA,
		ReverbA_PlateB,
		ReverbB_PlateA,
		ReverbB_PlateB,
		ReverbC_PlateA,
		ReverbC_PlateB,
		ReverbE_PlateA,
		ReverbE_PlateB,
		ReverbA_Delay,
		ReverbB_Delay,
		ReverbA_PlateA_Delay,
		DelayedReverbB,
		ChorusReverbA,
		ChorusReverbB,
		ChorusReverbC,
		ChorusReverbE,
		ChorusReverbD1,		// scan shows #37, #38, #39 all labelled "Type D"
		ChorusReverbD2,
		ChorusReverbD3,
		ChorusReverb2xC,
		PhaserReverbA,
		PhaserReverbB,
		PhaserReverbC,
		PhaserReverbE,
		DirectMixChorusReverbB,
		DelayChorus,
		PhaserDelay,
		ThreeDEarlyReflection_ReverbA,
		ThreeDEarlyReflection_ReverbB,
		ThreeDEarlyReflection_ReverbC,
		ThreeDEarlyReflection_ReverbE,
		ThreeDEarlyReflection_PlateA,
		ThreeDEarlyReflection_PlateB,
		ThreeDAmbience,
		ThreeDNonLinear,
		ThreeDNonLinearReverbB,
		ReverbB_3DNonLinear,

		Count = 58
	};

	// ================================================================
	// Parameter numbers (Table-2.2.2)
	// ================================================================

	enum class ParamNumber : uint16_t
	{
		ERLvl = 0, ERTim, ERDif, ERDmp,
		RevTm, PrDly, Dnsty,
		LoDFq, LoDmp, HiDFq, HiDmp,
		Depth, Brill, ThreeDEff,	// the firmware calls it 3DEff
		RSize, HFDmp,
		TypeA, Elv1A, Azm1A, Elv2A, Azm2A,
		PrDyA, EnT1A, EnT2A, EnT3A, EnT4A,
		EnL1A, EnL2A, EnL3A,
		TypeB, Elv1B, Azm1B, Elv2B, Azm2B,
		PrDyB, EnT1B, EnT2B, EnT3B, EnT4B,
		EnL1B, EnL2B, EnL3B,
		LowFq, LowGn, Low_Q,
		MidFq, MidGn, Mid_Q,
		HigFq, HigGn, Hig_Q,
		DyTmA, DyFbA, DyLvA,
		DyTmB, DyFbB, DyLvB,
		ChoPD, ChoRt, ChoDp, ChoPh,
		GtMod, GtBal, GtThr, GtATm, GtHTm, GtRTm,
		OutLv, SwMod,
		C1Src, C1Trg, C1Min, C1Max,
		C2Src, C2Trg, C2Min, C2Max,
		C3Src, C3Trg, C3Min, C3Max,
		C4Src, C4Trg, C4Min, C4Max,
		C5Src, C5Trg, C5Min, C5Max,
		CTL,
		NAM,
		PRM,
		BYPAS,

		EndOfParameterList = 255
	};

	// ================================================================
	// Controller source values (*Src)
	//
	// The numeric value stored in a C*Src parameter slot follows:
	//   -1 = OFF, 0 = ExpPedal, 1 = CtlSwitch, 2 = PitchBend,
	//    3 = AfterTouch, 4 = Note, 5 = Velocity,
	//    6..101 = CC#0..CC#95.
	// ================================================================

	enum class ControlSource : int16_t
	{
		Off        = -1,
		ExpPedal   =  0,
		CtlSwitch  =  1,
		PitchBend  =  2,
		AfterTouch =  3,
		Note       =  4,
		Velocity   =  5,
	};

	// ================================================================
	// Enum values for parameters with symbolic ranges
	// ================================================================

	enum class GateMode : uint8_t
	{
		Thru = 0,
		Gate = 1,
		Duck = 2,
	};

	enum class SwitchMode : uint8_t
	{
		Normal = 0,
		Toggle = 1,
	};

	enum class Bypass : uint8_t
	{
		Off = 0,
		On  = 1,
	};

	enum class ErTypeMode : uint8_t	// TypeA / TypeB
	{
		OneToTwoInverse = 0,	// 1 <- -2
		Normal          = 1,
		OneToTwo        = 2,	// 1 -> 2
	};
} // namespace srv330
} // namespace sxxLib
