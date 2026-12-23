#pragma once

#include <cstdint>
#include <vector>
#include <array>

#include "dsp56kEmu/types.h"

namespace nova
{
	enum class DeviceType
	{
		Invalid = -1,
		Sn1,	// 1998
		Nova,	// 1999
		Sn2,	// 2000
		Sn2Kbd,	// 2000, the 5-octave keyboard: the rack's hardware behind a front panel of its own
		Nova2,	// 2001
	};

	enum class DspUsage
	{
		Invalid = -1,
		Io,
		Voice,
		Fx
	};

	enum class DspType
	{
		Invalid = -1,
		Dsp56303,
		Dsp56362,
	};

	struct DspConfig
	{
		DspUsage usage;
		DspType chip;
		uint32_t baseAddressOffset;
		bool expansion;
		const char* name;
	};

	template<DeviceType Type> struct DeviceProps;

	template<> struct DeviceProps<DeviceType::Sn1>
	{
		static constexpr uint32_t RomSize     = 0x100000;
		static constexpr uint32_t FlashSize   = 0x100000;	// TODO

		static constexpr uint32_t FlashAddr   = 0x200000;
		static constexpr uint32_t RomAddr     = 0x280000;
		static constexpr uint32_t RamAddr     = 0x400000;
		static constexpr uint32_t Dsp0Addr    = 0x800000;

		static constexpr uint32_t DspOffset   = 0x000008;
		static constexpr uint32_t Shift       = 0x000000; // $1
	};

	template<> struct DeviceProps<DeviceType::Nova>
	{
		static constexpr uint32_t RomSize     = 0x100000;
		static constexpr uint32_t FlashSize   = 0x080000;

		static constexpr uint32_t FlashAddr   = 0x880000;
		static constexpr uint32_t RomAddr     = 0x800000;
		static constexpr uint32_t Dsp0Addr    = 0x900000;
		static constexpr uint32_t RamAddr     = 0xa00000;

		static constexpr uint32_t DspOffset   = 0x000001;
		static constexpr uint32_t Shift       = 10;	      // $400
	};

	template<> struct DeviceProps<DeviceType::Sn2>
	{
		static constexpr uint32_t RamAddr     = 0x200000;

		static constexpr uint32_t PalAddrL    = 0x300000;
		static constexpr uint32_t PalAddrH    = 0x380000;

		static constexpr uint32_t FlashAddr   = 0x400000;
		static constexpr uint32_t FlashSize   = 0x080000;
		static constexpr uint32_t FlashCount  = 0x000003;

		static constexpr uint32_t RomAddr     = 0x600000;
		static constexpr uint32_t RomSize     = 0x100000;

		static constexpr uint32_t Dsp0Addr    = 0x800000;
		static constexpr uint32_t DspOffset   = 0x000001;

		static constexpr uint32_t Shift		  = 16;       // $10000

		// ReSharper disable once CppVariableCanBeMadeConstexpr - https://developercommunity.visualstudio.com/t/Compile-error--when-declare-static-const/1320740
		inline static const std::initializer_list<DspConfig> DspConfigs
		{
			DspConfig{DspUsage::Io   , DspType::Dsp56303,  0, false, "U17"},

			DspConfig{DspUsage::Voice, DspType::Dsp56362,  1, false, "U18"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  2, false, "U19"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  3, false, "U20"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  4, false, "U21"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  5, false, "U22"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  6, false, "U23"},

			DspConfig{DspUsage::Fx   , DspType::Dsp56362,  8, false, "U31"},
			DspConfig{DspUsage::Fx   , DspType::Dsp56362,  9, false, "U32"},

			DspConfig{DspUsage::Voice, DspType::Dsp56362, 10,  true, "U2" },
			DspConfig{DspUsage::Voice, DspType::Dsp56362, 11,  true, "U3" },
			DspConfig{DspUsage::Voice, DspType::Dsp56362, 12,  true, "U4" },
			DspConfig{DspUsage::Voice, DspType::Dsp56362, 13,  true, "U5" },
			DspConfig{DspUsage::Voice, DspType::Dsp56362, 14,  true, "U6" },
			DspConfig{DspUsage::Voice, DspType::Dsp56362, 15,  true, "U7" }
		};
	};

	// Nova II Keyboard: same memory map and DSP layout as the SN2, but FEWER voice DSPs (lower CPU load).
	// The firmware carries the SN2's full 6-voice DSP table (offsets 1-6) but allows the FIRST 3 voice DSPs
	// to be absent: voice slots 1-3 are OPTIONAL, slots 4-6 are MANDATORY, FX (8-9) and IO (0) mandatory.
	// A 12-voice Nova II therefore populates IO(0) + voice(4,5,6) + FX(8,9); offsets 1-3 are unpopulated
	// and the firmware boots each DSP with a timeout, so the optional slots simply drop out (3 mandatory +
	// 3 optional voice DSPs).
	template<> struct DeviceProps<DeviceType::Nova2>
	{
		static constexpr uint32_t RamAddr     = DeviceProps<DeviceType::Sn2>::RamAddr;

		static constexpr uint32_t PalAddrL    = DeviceProps<DeviceType::Sn2>::PalAddrL;
		static constexpr uint32_t PalAddrH    = DeviceProps<DeviceType::Sn2>::PalAddrH;

		static constexpr uint32_t FlashAddr   = DeviceProps<DeviceType::Sn2>::FlashAddr;
		static constexpr uint32_t FlashSize   = DeviceProps<DeviceType::Sn2>::FlashSize;
		// The Nova II Keyboard has only 2x512KB preset-flash chips (1.0MB), vs the SN2's 3x512KB (1.5MB): it
		// lacks the SN2's 3rd flash chip (program banks E-H). Confirmed by the OS2 readme ("Nova II has only 4
		// banks"; the SN2 "has double the amount of memory") and the PCB (2 identical flash chips + the EPROM).
		static constexpr uint32_t FlashCount  = 2;

		static constexpr uint32_t RomAddr     = DeviceProps<DeviceType::Sn2>::RomAddr;
		static constexpr uint32_t RomSize     = DeviceProps<DeviceType::Sn2>::RomSize;

		static constexpr uint32_t Dsp0Addr    = DeviceProps<DeviceType::Sn2>::Dsp0Addr;
		static constexpr uint32_t DspOffset   = DeviceProps<DeviceType::Sn2>::DspOffset;

		static constexpr uint32_t Shift       = DeviceProps<DeviceType::Sn2>::Shift;

		// IO=0, Voice=4-6 (the 3 MANDATORY voice DSPs), FX=8-9. Offsets 1-3 are the optional voice DSPs and
		// are left unpopulated on a 12-voice Nova II.
		inline static const std::initializer_list<DspConfig> DspConfigs
		{
			DspConfig{DspUsage::Io   , DspType::Dsp56303,  0, false, "U17"},

			DspConfig{DspUsage::Voice, DspType::Dsp56362,  4, false, "U21"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  5, false, "U22"},
			DspConfig{DspUsage::Voice, DspType::Dsp56362,  6, false, "U23"},

			DspConfig{DspUsage::Fx   , DspType::Dsp56362,  8, false, "U31"},
			DspConfig{DspUsage::Fx   , DspType::Dsp56362,  9, false, "U32"},
		};
	};

	static constexpr DeviceType g_deviceType = DeviceType::Sn2;

	static constexpr uint32_t g_romSize       = DeviceProps<g_deviceType>::RomSize;
	static constexpr uint32_t g_flashSize     = DeviceProps<g_deviceType>::FlashSize;
	static constexpr uint32_t g_flashCount    = DeviceProps<g_deviceType>::FlashCount;
											  
	static constexpr uint32_t g_dspOffset     = DeviceProps<g_deviceType>::DspOffset;
	static const     auto     g_dspConfigs    = DeviceProps<g_deviceType>::DspConfigs;
	static constexpr uint32_t g_addrShift     = DeviceProps<g_deviceType>::Shift;

	static constexpr uint32_t g_romAddr       = DeviceProps<g_deviceType>::RomAddr;
	static constexpr uint32_t g_flashAddr     = DeviceProps<g_deviceType>::FlashAddr;
	static constexpr uint32_t g_dsp0Addr      = DeviceProps<g_deviceType>::Dsp0Addr;
	static constexpr uint32_t g_dspResetAddrH = DeviceProps<g_deviceType>::PalAddrL + (3<<g_addrShift);
	static constexpr uint32_t g_dspResetAddrL = g_dspResetAddrH + 1;
	static constexpr uint32_t g_palAddrL      = DeviceProps<g_deviceType>::PalAddrL;
	static constexpr uint32_t g_palAddrH      = DeviceProps<g_deviceType>::PalAddrH;

	static constexpr uint32_t g_samplerate    = 30'000'000 / 768;

	static constexpr bool     g_useExpansion  = false;

	using TAudioInputs = std::array<std::vector<dsp56k::TWord>, 2>;
	using TAudioOutputs = std::array<std::vector<dsp56k::TWord>, 16>;
}
