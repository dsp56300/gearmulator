#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace es5510
{
	constexpr size_t ProgramWords = 160;
	constexpr size_t GprCount = 0xc0;

	constexpr uint32_t DramWords = 1u << 20;
	constexpr uint32_t DramMask = DramWords - 1u;

	constexpr uint8_t FlagN = 1 << 7;
	constexpr uint8_t FlagC = 1 << 6;
	constexpr uint8_t FlagV = 1 << 5;
	constexpr uint8_t FlagLt = 1 << 4;
	constexpr uint8_t FlagZ = 1 << 3;
	constexpr uint8_t FlagNot = 1 << 2;
	constexpr uint8_t FlagMask = FlagN | FlagC | FlagV | FlagLt | FlagZ;

	// Everything a pass carries over to the next one. The interpreter and the generated code work on the
	// same copy, so either can run any pass. The pipeline is not in here: END drains it.
	struct Registers
	{
		std::array<int32_t, GprCount> m_gpr{};
		int16_t m_ser0r = 0;
		int16_t m_ser0l = 0;
		int16_t m_ser1r = 0;
		int16_t m_ser1l = 0;
		int16_t m_ser2r = 0;
		int16_t m_ser2l = 0;
		int16_t m_ser3r = 0;
		int16_t m_ser3l = 0;
		int64_t m_machl = 0;
		// READ-AFTER-SKIP SHADOW (silicon-verified, test7_fuzz, 2026-06-22): the MAC datapath computes a
		// would-be result+latch every cycle. The instruction IMMEDIATELY after a SKIPPED MAC reads MACL/MACH
		// ($F2/$F3) from that uncommitted shadow (a 1-cycle read-after-skip hazard), then it reverts; the
		// COMMITTED accumulator (m_machl) and sticky latch (m_mac_overflow) advance only on a NON-skipped MAC.
		// m_mac_sat = macStore(would-be result) (rail-direction source for the shadow); m_mac_shadow_overflow =
		// would-be latch. For a non-skipped MAC the shadow equals the committed state, so MACL/MACH reads are
		// unchanged.
		int64_t m_mac_sat = 0;
		bool m_mac_overflow = false;
		bool m_mac_shadow_overflow = false;
		uint8_t m_ccr = 0;
		uint8_t m_cmr = 0;
		int32_t m_dil = 0;
		int32_t m_memsiz = 0x00ffffff;
		int32_t m_memmask = 0;
		int32_t m_memincrement = 0x01000000;
		int32_t m_memshift = 24;
		int32_t m_dlength = 0;
		int32_t m_abase = 0;
		int32_t m_bbase = 0;
		int32_t m_dbase = 0;
		int32_t m_sigreg = 1;
		int32_t m_mulshift = 1;
		std::array<int32_t, 2> m_dol{};
		int32_t m_dol_count = 0;
		// Owned by ES5510 and as long-lived.
		int16_t *m_dram_data = nullptr;
	};
	enum class State : uint8_t
	{
		Running = 0,
		Halted = 1,
	};

	enum OpSrcDst : uint8_t
	{
		SrcDstReg = 1 << 0,
		SrcDstDelay = 1 << 1,
		SrcDstBoth = (1 << 0) | (1 << 1),
	};

	enum RamControlAccess : uint8_t
	{
		RamControlDelay = 0,
		RamControlTableA,
		RamControlTableB,
		RamControlIO,
	};

	enum RamCycle : uint8_t
	{
		RamCycleRead = 0,
		RamCycleWrite = 1,
		RamCycleDumpFifo = 2,
	};

	struct OpSelect
	{
		OpSrcDst alu_src;
		OpSrcDst alu_dst;
		OpSrcDst mac_src;
		OpSrcDst mac_dst;
	};

	struct RamControl
	{
		RamCycle cycle;
		RamControlAccess access;
	};

	struct Alu
	{
		uint8_t a_reg = 0;
		uint8_t b_reg = 0;
		OpSrcDst src = SrcDstReg;
		OpSrcDst dst = SrcDstReg;
		uint8_t op = 0;
		int32_t a_value = 0;
		int32_t b_value = 0;
		int32_t result = 0;
		bool update_ccr = false;
		bool write_result = false;
	};

	struct MulAcc
	{
		uint8_t c_reg = 0;
		uint8_t d_reg = 0;
		OpSrcDst src = SrcDstReg;
		OpSrcDst dst = SrcDstReg;
		bool accumulate = false;
		int32_t c_value = 0;
		int32_t d_value = 0;
		int64_t product = 0;
		int64_t result = 0;
		bool write_result = false;
	};

	struct Ram
	{
		int32_t address = 0;
		// The DOL head is sampled one cycle after issue; the live FIFO is
		// popped independently when the operation matures one cycle later.
		int32_t write_data = 0;
		bool io = false;
		bool write_data_valid = false;
		RamCycle cycle = RamCycleRead;
		bool valid = false;
	};

	struct DecodedInstruction
	{
		RamControl ram_control{};
		OpSelect op_select{};
		uint8_t a_reg = 0;
		uint8_t b_reg = 0;
		uint8_t c_reg = 0;
		uint8_t d_reg = 0;
		uint8_t alu_op = 0;
		bool skippable = false;
		bool accumulate = false;
	};

	inline constexpr std::array<OpSelect, 16> kOperandSelect = {{
		{SrcDstReg, SrcDstReg, SrcDstReg, SrcDstReg},
		{SrcDstReg, SrcDstReg, SrcDstReg, SrcDstDelay},
		{SrcDstReg, SrcDstReg, SrcDstReg, SrcDstBoth},
		{SrcDstReg, SrcDstReg, SrcDstDelay, SrcDstReg},
		{SrcDstReg, SrcDstReg, SrcDstDelay, SrcDstBoth},
		{SrcDstReg, SrcDstDelay, SrcDstReg, SrcDstReg},
		{SrcDstReg, SrcDstDelay, SrcDstDelay, SrcDstReg},
		{SrcDstReg, SrcDstBoth, SrcDstReg, SrcDstReg},
		{SrcDstReg, SrcDstBoth, SrcDstDelay, SrcDstReg},
		{SrcDstDelay, SrcDstReg, SrcDstReg, SrcDstReg},
		{SrcDstDelay, SrcDstReg, SrcDstReg, SrcDstDelay},
		{SrcDstDelay, SrcDstReg, SrcDstReg, SrcDstBoth},
		{SrcDstDelay, SrcDstReg, SrcDstDelay, SrcDstReg},
		{SrcDstDelay, SrcDstReg, SrcDstDelay, SrcDstBoth},
		{SrcDstDelay, SrcDstBoth, SrcDstReg, SrcDstReg},
		{SrcDstDelay, SrcDstBoth, SrcDstDelay, SrcDstReg},
	}};

	inline constexpr std::array<RamControl, 8> kRamControl = {{
		{RamCycleRead, RamControlDelay},
		{RamCycleWrite, RamControlDelay},
		{RamCycleRead, RamControlTableA},
		{RamCycleWrite, RamControlTableA},
		{RamCycleRead, RamControlTableB},
		{RamCycleDumpFifo, RamControlDelay},
		{RamCycleRead, RamControlIO},
		{RamCycleWrite, RamControlIO},
	}};

	constexpr DecodedInstruction decode(const uint64_t _instruction)
	{
		DecodedInstruction result;
		result.ram_control = kRamControl[(_instruction >> 3) & 0x07];
		result.op_select = kOperandSelect[(_instruction >> 8) & 0x0f];
		result.a_reg = static_cast<uint8_t>(_instruction >> 16);
		result.b_reg = static_cast<uint8_t>(_instruction >> 24);
		result.c_reg = static_cast<uint8_t>(_instruction >> 32);
		result.d_reg = static_cast<uint8_t>(_instruction >> 40);
		result.alu_op = static_cast<uint8_t>((_instruction >> 12) & 0x0f);
		result.skippable = ((_instruction >> 7) & 1) != 0;
		result.accumulate = ((_instruction >> 6) & 1) != 0;
		return result;
	}
} // namespace es5510
