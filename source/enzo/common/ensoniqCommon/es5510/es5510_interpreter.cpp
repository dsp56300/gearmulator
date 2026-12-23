#include "es5510.hpp"

#include <algorithm>

namespace
{
// Silicon has small low-product corrections and larger predecessor-dependent
// carry-save effects. The optional table models the well-characterized small
// correction. The larger stateful effect remains unknown, but isolated MACH
// results are exact across the current coherent target-coefficient campaigns.
#if ES5510_MULTIPLIER_CORRECTION_TABLE
#include "es5510_mulbias_table.h" // static const uint8_t kMulBiasTable[256*128/8]
#endif

	inline int64_t macProductCorrection(const uint32_t c, const int64_t rawProduct, const bool accurate)
	{
#if ES5510_MULTIPLIER_CORRECTION_TABLE
		if (!accurate)
			return 0;

		// Reuse the already-computed signed product. Its low seven bits are the
		// same modulo 128 for signed and unsigned multiplication.
		const uint32_t idx = ((c & 0xFFu) << 7) | (static_cast<uint64_t>(rawProduct) & 0x7Fu);
		return ((kMulBiasTable[idx >> 3] >> (idx & 7)) & 1) ? 0x80 : 0;
#else
		(void)c;
		(void)rawProduct;
		(void)accurate;
		return 0;
#endif
	}

	int32_t macHigh(int64_t result) { return static_cast<int32_t>((result & 0x0000ffffff000000LL) >> 24); }

	// MAC overflow / saturation. The manual (3.4) gives the accumulator TWO guard bits; on the rig the MACH
	// output of a long MAX*MAX accumulate cycles with period 8 in k, i.e. the running sum wraps mod 2^50 — so
	// the accumulator is effectively 50-bit and RETAINS the guarded sum across a chain (macStore). The output
	// saturation is the sticky-toggle latch described above macComputeSat().
	//
	// Value to store after a MAC: the 50-bit guarded, modulo-2^50,
	// sign-extended accumulator measured on silicon.
	inline int64_t macStore(int64_t result)
	{
		const int64_t v = result & ((int64_t(1) << 50) - 1);
		return (v & (int64_t(1) << 49)) ? (v - (int64_t(1) << 50)) : v; // sign-extend from bit 49
	}
	// MAC saturation = a SATURATING ACCUMULATOR with a STICKY-TOGGLE overflow latch. Reverse-engineered on
	// silicon from 8500+ points incl. arbitrary-preload single-add probes (es5510_investigation/rig_tests/
	// test6_saturation/SATURATION_MODEL.md). Saturation is NOT a function of the final accumulator value: on
	// each accumulating MAC the chip computes the two's-complement add-overflow at bit 47 (the 24-bit-output
	// sign bit) of acc_old + product and TOGGLES a latch by it (sat ^= overflow). The latch tracks the PARITY
	// of how many times the running value crossed +-2^47 since the accumulator was last loaded (a mac=0 loads
	// and clears it). Read-out: latch set -> rail (following bit 47 of the CURRENT value); latch clear -> raw.
	// ONE rule for BOTH product-shift modes: shift-2's mulshift=2 products can carry bit47=1 while positive, so
	// a single product can self-overflow and the SAME final value can be RAW or SAT depending on the PATH (so
	// a value-based rule cannot be exact). bit 47 sits below the 48-bit product mask, so the existing (masked)
	// product48 carries the correct sign. Validated 100% on EVERY silicon dataset — held-out single adds AND
	// deep multi-accumulate (|acc| up to 2^50), both shifts (the only misses are +-1-LSB </<= boundary rows,
	// subject to the still-open multiplier correction model).
	// Updates the STICKY-TOGGLE latch: on each accumulate, sat ^= (two's-complement overflow at bit 47 of
	// acc_old + product); a non-accumulating MAC (mac=0) loads the accumulator and clears the latch.
	inline void macComputeSat(bool accumulate, int64_t acc_old, int64_t product, int64_t result, bool &satLatch)
	{
		if (!accumulate) // mac=0 loads the accumulator, clears the latch
		{
			satLatch = false;
			return;
		}
		const int so = static_cast<int>((acc_old >> 47) & 1);
		const int sd = static_cast<int>((product >> 47) & 1);
		const int sn = static_cast<int>((result >> 47) & 1);
		satLatch ^= ((so == sd) && (sn != so)); // toggle by the per-add bit-47 overflow
	}
	// The saturated MACH ($F3) / MACL ($F2) rail (used only when the latch is set). The rail follows bit 47 of
	// the CURRENT accumulator value (inverted: the saturated field-sign codeword $800000/$7FFFFF <-> bit47 0/1).
	inline int32_t macSatHigh(int64_t machl) { return ((machl >> 47) & 1) ? 0x007fffff : 0x00800000; }
	inline int32_t macSatLow(int64_t machl) { return ((machl >> 47) & 1) ? 0x00ffffff : 0x00000000; }
	// Carry-save per-product bias ABSORPTION. Reverse-engineered on silicon (es5510_investigation/rig_tests/
	// test7_fuzz/models/bit7_guard_carry.py; a 10-model RE workflow converged here): the radix-4 Booth multiplier
	// injects the small per-product round correction (post-shift bit 8 at shift-1 / bit 9 at shift-2) into the
	// carry-save accumulator as a deferred GUARD CARRY at pre-shift bit 7 of the low partial product. On an
	// ACCUMULATE, whenever a real low-byte data carry crosses bit7->bit8 it collides with that deferred guard at
	// the single bit-8 carry-save slot and exactly 0x100 is swallowed. Trigger = carry OUT OF BIT 7, independent
	// of mulshift; a mac=0 LOAD is a clean set (no prior carry-save content). The dropped 0x100 sits at bit 8, far
	// below the MACH (bit 24) audio output, so MACH stays bit-exact while the host-visible MACL becomes bit-exact.
	// Validated: 2141/2141 fitted + 663/663 held-out fresh-silicon natural MAC chains + 366/366 preloaded single
	// adds, both shifts, lengths 1-12 (es5510Test test_macl_bias_absorption).
	inline int64_t macBiasAbsorb(bool accumulate, int64_t acc_old, int64_t product48, int64_t result,
								 const bool accurate)
	{
#if ES5510_MULTIPLIER_CORRECTION_TABLE
		if (!accurate)
			return result;

		// product48 & 0xFF == (rawProduct << mulshift) & 0xFF: the bias lands at bit 8/9, above bit 7, so it
		// never disturbs the low byte that decides the carry-out-of-bit-7 -> use product48's low byte directly.
		if (accumulate && ((acc_old & 0xFF) + (product48 & 0xFF)) >= 0x100)
			return result - 0x100;
#else
		(void)accumulate;
		(void)acc_old;
		(void)product48;
		(void)accurate;
#endif
		return result;
	}
} // namespace

void ES5510::apply_ram_op(const Ram &_ram, const bool _pop_existing_dol)
{
	if (!_ram.valid)
		return;

	// Read first (load DIL), then write (pop DOL, write DRAM): a same-step read+write
	// at the same address sees the OLD value, not the just-written one.  A write's
	// data was sampled into the RAM pipeline one instruction after issue; the pop
	// still acts on the live FIFO here, one instruction later.
	if (_ram.cycle == RamCycleRead || _ram.cycle == RamCycleDumpFifo)
	{
		if (_ram.io)
			// DIL is a 16-bit left-justified latch: its low 8 bits read as 0 for BOTH RAM and I/O sources
			// (manual §3.5.3, lines 643-644). The DRAM path below enforces this via <<8; mirror it for I/O
			// by masking off the low byte. (Both shipping cores currently return 0 here, so this is a
			// defensive spec-conformance fix, not an audio change.)
			m_dil = m_io_read_cb ? (m_io_read_cb(static_cast<uint32_t>(_ram.address)) & 0x00ffff00) : 0;
		else
			m_dil = (static_cast<int32_t>(dram_r(_ram.address)) << 8) & 0x00ffffff;
	}
	if (_ram.cycle == RamCycleWrite || _ram.cycle == RamCycleDumpFifo)
	{
		if (_ram.cycle == RamCycleWrite)
		{
			// All writes sample DOL one cycle after issue.  The data word and
			// the later FIFO pop are therefore deliberately decoupled.
			const int32_t data = _ram.write_data_valid ? _ram.write_data : m_dol[0];
			if (_ram.io)
			{
				if (m_io_write_cb)
					m_io_write_cb(static_cast<uint32_t>(_ram.address), data & 0x00ffffff);
			}
			else
			{
				// Spec (2-deep FIFO): pop the DOL to DRAM. Writing an empty FIFO re-emits the last
				// word written (m_dol[0] retains its value at count==0). Floor (>>8, toward -inf) —
				// chip-measured (conformance6).
				dram_w(_ram.address, static_cast<int16_t>(data >> 8));
			}
		}
		// A simultaneous multiplier push arrives before this RAM event, but
		// an empty FIFO at the start of the cycle does not let the older pop
		// consume that newly arrived word.  With one/two pre-existing words,
		// the pop is active normally.  (The caller snapshots occupancy before
		// committing the pending MAC.)
		if (_pop_existing_dol)
		{
			if (m_dol_count > 1)
				m_dol[0] = m_dol[1];
			if (m_dol_count > 0)
				--m_dol_count;
		}
		// Spec: writing an empty FIFO causes the last word in the DOL to be re-written.
		// m_dol[0] retains its value at count=0, so subsequent writes output the same value.
	}
}

void ES5510::execute_one(const bool _accurate_multiplier)
{
	if (m_state == State::Halted)
	{
		if (m_halt_asserted)
		{
			m_host_control &= ~0x04;
			return;
		}

		m_state = State::Running;
		m_host_control |= 0x04;
		m_pc = 0;
	}

	if (m_pc >= m_instr.size())
	{
		m_state = State::Halted;
		return;
	}
	execute_one(m_decoded[m_pc], _accurate_multiplier);
}

void ES5510::execute_one(const DecodedInstruction &_instruction, const bool _accurate_multiplier)
{
	m_ram_pp = m_ram_p;
	m_ram_p = m_ram;

	const RamControl ram_control = _instruction.ram_control;

	m_ram.cycle = ram_control.cycle;
	m_ram.io = (ram_control.access == RamControlIO);
	m_ram.valid = true;

	const int32_t offset = m_gpr[m_pc];
	switch (ram_control.access)
	{
	case RamControlDelay:
		m_ram.address = (((m_dbase + offset) % (m_dlength + m_memincrement)) & m_memmask) >> m_memshift;
		break;
	case RamControlTableA:
		m_ram.address = ((m_abase + offset) & m_memmask) >> m_memshift;
		break;
	case RamControlTableB:
		m_ram.address = ((m_bbase + offset) & m_memmask) >> m_memshift;
		break;
	case RamControlIO:
		m_ram.address = offset & 0x00fffff0;
		break;
	}

	const OpSelect &op_select = _instruction.op_select;
	const bool skippable = _instruction.skippable;
	bool skip = false;

	const bool pop_existing_dol = m_dol_count > 0;
	if (m_mac_writtenback)
	{
		// The pending MAC was already committed (END path -> next pass's PC0). Don't re-process it; the
		// read-shadow for this cycle is just the committed state.
		m_mac_sat = m_machl;
		m_mac_shadow_overflow = m_mac_overflow;
	}
	else
	{
		commit_pending_mac(_accurate_multiplier);
	}

	// Per ES5510 spec section 4.3.4: all DRAM access has a two-cycle
	// pipeline.  Reads still arrive before this instruction captures DIL.
	// The preceding MAC commit intentionally occurs first: its DOL push can
	// overstuff the live FIFO before this older operation pops it.
	apply_ram_op(m_ram_pp, pop_existing_dol);

	m_mulacc.c_reg = _instruction.c_reg;
	m_mulacc.d_reg = _instruction.d_reg;
	m_mulacc.src = op_select.mac_src;
	m_mulacc.dst = op_select.mac_dst;
	m_mulacc.accumulate = _instruction.accumulate;

	if (m_mulacc.src == SrcDstReg)
		m_mulacc.c_value = read_reg(m_mulacc.c_reg);
	else
		m_mulacc.c_value = m_dil;
	m_mulacc.d_value = read_reg(m_mulacc.d_reg);
	m_mac_writtenback = false; // a fresh MAC is now pending — its shadow is computed at the next instruction

	if (m_alu.write_result)
	{
		uint8_t flags = m_ccr;
		m_alu.result = alu_operation(m_alu.op, m_alu.a_value, m_alu.b_value, flags);
		if (m_alu.op != 0x4)
		{
			if ((m_alu.dst & SrcDstReg) != 0)
				write_reg(m_alu.a_reg, m_alu.result);
			if ((m_alu.dst & SrcDstDelay) != 0)
			{
				write_to_dol(m_alu.result);
			}
		}
		// An explicit ALU result written to CCR and the opcode's automatic flags meet as wired-AND inputs
		// on each flag bit the opcode drives. Undriven flag bits come from the explicit result. This
		// per-bit merge is silicon-exact across all CCR-destination vectors; neither whole-result-wins nor
		// whole-flags-win is correct. MOV is flag-inert. CMP never writes a result, so it simply drives flags.
		const bool explicit_ccr_write = m_alu.op != 0x4 && (m_alu.dst & SrcDstReg) != 0 && m_alu.a_reg == 0xFA;
		if (m_alu.update_ccr)
		{
			if (!explicit_ccr_write)
			{
				m_ccr = flags;
			}
			else
			{
				uint8_t driven = 0;
				switch (m_alu.op)
				{
				case 0x0:
				case 0x1:
				case 0x2:
				case 0x3:
				case 0x4:
				case 0xD:
					driven = FLAG_MASK;
					break;
				case 0x5:
				case 0x6:
				case 0x7:
					driven = FLAG_N | FLAG_Z;
					break;
				case 0x8:
				case 0xC:
				case 0xE:
					driven = FLAG_N | FLAG_C | FLAG_Z;
					break;
				case 0xA:
				case 0xB:
					driven = FLAG_N | FLAG_V | FLAG_Z;
					break;
				default:
					break;
				}
				m_ccr = static_cast<uint8_t>((m_ccr & ~driven) | (m_ccr & flags & driven));
			}
		}
	}

	// Silicon has two distinct write-side events.  One cycle after a write is
	// issued, that instruction's MAC/ALU result has reached DOL and the older
	// RAM operation has already popped; sample the resulting FIFO head into
	// the write pipeline now.  The actual transfer/pop is on the next cycle.
	// This ordering gives ordinary consecutive writes A,B, while a MAC push
	// into full [B,C] can first collapse it to [D], an older write emits its
	// already sampled B and pops D, and later empty writes retain D
	// (mac_fifo_target_schedule.py and mac_write_pair_matrix.py, real chip,
	// 2026-06-24).
	if (m_ram_p.valid && m_ram_p.cycle == RamCycleWrite)
	{
		m_ram_p.write_data = m_dol[0];
		m_ram_p.write_data_valid = true;
	}

	if (skippable)
	{
		bool skip_condition_satisfied = (m_ccr & m_cmr & FLAG_MASK) != 0;
		if (is_flag_set(m_cmr, FLAG_NOT))
			skip_condition_satisfied = !skip_condition_satisfied;
		skip = skip_condition_satisfied;
	}

	m_mulacc.write_result = !skip;

	m_alu.a_reg = _instruction.a_reg;
	m_alu.b_reg = _instruction.b_reg;
	m_alu.op = _instruction.alu_op;
	m_alu.src = op_select.alu_src;
	m_alu.dst = op_select.alu_dst;
	m_alu.write_result = !skip;
	// Any instruction encoded with the skip bit set is prevented from driving CCR, regardless of whether
	// its condition evaluates true. This includes CMP: the manual's CMP-specific sentence conflicts with
	// its general conditional-execution rule, and the real chip sides with the general rule in all nine
	// direct cases (true and false conditions). MOV is always flag-inert.
	m_alu.update_ccr = !skippable && (m_alu.op != 0x9);

	if (m_alu.op == 0x0f)
	{
		alu_operation_end(_accurate_multiplier);
		// END either halts or restarts at PC0. Do not fall through to the normal
		// instruction increment: in continuous execution that would restart at
		// PC1 and silently skip instruction zero on every pass after the first.
		return;
	}
	else
	{
		const int alu_operands = (m_alu.op <= 0x7) ? 2 : ((m_alu.op <= 0xe) ? 1 : 0);

		if (alu_operands == 1)
		{
			// 1-operand ALU ops (MOV/ABS/shift, 0x8..0xE) operate on the B input, which is ALWAYS the
			// register file. alu_src=Delay routes DIL onto the A input only — these ops don't use A, so
			// they IGNORE alu_src and never see DIL. Silicon-verified on the SD-1 ES5510: with a DRAM
			// round-trip making DIL=MAX, a 2-op ADD(DIL,ZERO) reads MAX (A=DIL) but a 1-op MOV with
			// alu_src=Delay returns b_reg (ZERO / whatever B points at), NOT DIL. So DIL can only be read
			// into a register via a 2-operand op (e.g. ADD(DIL,ZERO)); the canonical "MOV DIL>reg" idiom
			// does NOT work on hardware. (es5510_investigation/rig_tests/test7_fuzz found this.)
			m_alu.b_value = read_reg(m_alu.b_reg);
			// The A-bus still carries a value for 1-op ops (the dst reg, or DIL when alu_src=Delay) even
			// though the operation uses only B. Only DIFF reads it — for its V/LT flags (V = sign(a)^sign(b),
			// silicon-verified). The other 1-op ops ignore it, so fetching it is harmless to their results.
			m_alu.a_value = (m_alu.src == SrcDstReg) ? read_reg(m_alu.a_reg) : m_dil;
		}
		else
		{
			if (m_alu.src == SrcDstReg)
				m_alu.a_value = read_reg(m_alu.a_reg);
			else
				m_alu.a_value = m_dil;
			m_alu.b_value = read_reg(m_alu.b_reg);
		}
	}

	// Writes and DOL pops now at ram_pp (above)

	++m_pc;
}

int32_t ES5510::read_reg(const uint8_t reg) const
{
	if (reg < 0xc0)
		return m_gpr[reg];

	switch (reg)
	{
	case 234:
		return (static_cast<int32_t>(m_ser0r) << 8) & 0x00ffffff;
	case 235:
		return (static_cast<int32_t>(m_ser0l) << 8) & 0x00ffffff;
	case 236:
		return (static_cast<int32_t>(m_ser1r) << 8) & 0x00ffffff;
	case 237:
		return (static_cast<int32_t>(m_ser1l) << 8) & 0x00ffffff;
	case 238:
		return (static_cast<int32_t>(m_ser2r) << 8) & 0x00ffffff;
	case 239:
		return (static_cast<int32_t>(m_ser2l) << 8) & 0x00ffffff;
	case 240:
		return (static_cast<int32_t>(m_ser3r) << 8) & 0x00ffffff;
	case 241:
		return (static_cast<int32_t>(m_ser3l) << 8) & 0x00ffffff;
	// MACL/MACH reads come from the READ-AFTER-SKIP SHADOW: rail follows the would-be latch/result
	// (m_mac_shadow_overflow / m_mac_sat), raw follows the COMMITTED accumulator (m_machl). For a
	// non-skipped MAC the shadow equals the committed state, so this matches the plain accumulator read.
	case 242:
		return m_mac_shadow_overflow ? macSatLow(m_mac_sat) : static_cast<int32_t>(m_machl & 0x00ffffff);
	case 243:
		return m_mac_shadow_overflow ? macSatHigh(m_mac_sat) : macHigh(m_machl);
	case 244:
		return m_dil;
	case 245:
		return m_dlength | 0x0F; // 20-bit Address Generator, low 4 bits read as ones
	case 246:
		return m_abase | 0x0F;
	case 247:
		return m_bbase | 0x0F;
	case 248:
		return m_dbase | 0x0F;
	// SIGREG/CCR/CMR are PARTIAL-width registers: only the high implemented bits are driven, the
	// unimplemented low bits read back as ONES on the bus (silicon, both as ALU operands and host reads;
	// es5510_investigation/rig_tests/test7_fuzz fuzz5 found this, characterized bit-exact). Same pattern
	// as the address generators above (| 0x0F). SIGREG implements bits 23-22 (sign + mulshift); CCR the 5
	// flags (bits 23-19); CMR the 5 flags + NOT (bits 23-18).
	case 249:
		return (m_sigreg & 0x00C00000) | 0x003FFFFF;
	case 250:
		return (static_cast<int32_t>(m_ccr) << 16) | 0x0007FFFF;
	case 251:
		return (static_cast<int32_t>(m_cmr) << 16) | 0x0003FFFF;
	case 252:
		return 0x00ffffff;
	case 253:
		return 0x00800000;
	case 254:
		return 0x007fffff;
	case 255:
		return 0;
	default:
		return 0;
	}
}

void ES5510::write_reg(const uint8_t reg, int32_t value)
{
	value &= 0x00ffffff;

	if (reg < 0xc0)
	{
		m_gpr[reg] = value;
		return;
	}

	switch (reg)
	{
	case 234:
		m_ser0r = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 235:
		m_ser0l = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 236:
		m_ser1r = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 237:
		m_ser1l = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 238:
		m_ser2r = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 239:
		m_ser2l = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 240:
		m_ser3r = static_cast<int16_t>((value >> 8) & 0xffff);
		break;
	case 241:
		m_ser3l = static_cast<int16_t>((value >> 8) & 0xffff);
		break;

	case 242:
	{
		const int64_t masked = m_machl & (int64_t(0x00ffffffU) << 24);
		const int64_t shifted = int64_t(value & 0x00ffffff) << 0;
		m_machl = sign_extend(masked | shifted, 48);
		m_mac_sat = m_machl; // keep the read-shadow in sync with an explicit MACL write
		m_mac_shadow_overflow = m_mac_overflow;
		break;
	}
	case 243:
	{
		// MOV x>MACH: set the high 24 bits, preserving the low 24 (MACL).
		const int64_t masked = m_machl & (int64_t(0x00ffffffU) << 0);
		const int64_t shifted = int64_t(value & 0x00ffffff) << 24;
		m_machl = sign_extend(masked | shifted, 48);
		m_mac_overflow = false;
		m_mac_sat = m_machl; // keep the read-shadow in sync with an explicit MACH write
		m_mac_shadow_overflow = false;
		break;
	}

	case 244:
		m_memshift = count_low_ones(value);
		m_memsiz = 0x00ffffff >> (24 - m_memshift);
		m_memmask = 0x00ffffff & ~m_memsiz;
		m_memincrement = 1 << m_memshift;
		// Per ES5510 spec, changing MEMSIZ immediately affects DBASE addressing.
		m_dbase &= m_memmask;
		break;

	// Address Generator is 20-bit wide; low 4 bits of 24-bit GPR not stored
	case 245:
		m_dlength = value & ~0x0F;
		break;
	case 246:
		m_abase = value & ~0x0F;
		break;
	case 247:
		m_bbase = value & ~0x0F;
		break;
	case 248:
		m_dbase = value & ~0x0F;
		break;
	case 249:
		m_sigreg = value & 0x00ffffff;
		m_mulshift = ((m_sigreg & 0x00400000) != 0) ? 1 : 2;
		break;
	case 250:
		m_ccr = static_cast<uint8_t>((value >> 16) & FLAG_MASK);
		break;
	case 251:
		m_cmr = static_cast<uint8_t>((value >> 16) & (FLAG_MASK | FLAG_NOT));
		break;
	default:
		break;
	}
}

void ES5510::write_to_dol(const int32_t value)
{
	// The normal two-entry path is oldest-first. Silicon contradicts the manual
	// for an overstuffed FIFO: pushing C into full [A,B] collapses it to the
	// single entry [C], rather than retaining [B,C]. A following dump empties it,
	// and then pushing D makes two RAM writes emit D,D (dump_fifo.py).
	if (m_dol_count >= 2)
	{
		m_dol[0] = value;
		m_dol_count = 1;
	}
	else
	{
		m_dol[m_dol_count] = value;
		++m_dol_count;
	}
}

void ES5510::commit_pending_mac(const bool _accurate_multiplier)
{
	// Compute + (conditionally) commit the one MAC pending in m_mulacc. Shared by execute_one's
	// per-instruction tick and alu_operation_end's HALT drain. In the END case the operands are the
	// ones freshly read at END's tick — committing here (rather than letting it fire on the next
	// run_once at PC=0) avoids clobbering a host program-reload / GPR write with stale operands.
	//
	// The 24x24 multiplier output is 48 bits wide: a single product enters the
	// accumulator at its sign-extended 48-bit width, so an OVERFLOWING SINGLE
	// PRODUCT reads RAW, not saturated (hardware-validated: MIN*MIN -> $800000,
	// MAX*MAX shift-2 -> $FFFFFC, MIN*MAX shift-2 -> $000002; mac_overflow_path.py).
	const int64_t raw_product = sign_extend(m_mulacc.c_value, 24) * sign_extend(m_mulacc.d_value, 24);
	const int64_t product48 = sign_extend(
		(((raw_product + macProductCorrection(m_mulacc.c_value, raw_product, _accurate_multiplier)) << m_mulshift) &
		 0x0000ffffffffffffLL),
		48);
	m_mulacc.product = product48;
	const int64_t acc_old = m_machl; // running accumulator before this add (= the saturating add's addend)
	m_mulacc.result = m_mulacc.accumulate ? (product48 + acc_old) : product48;
	m_mulacc.result = macBiasAbsorb(m_mulacc.accumulate, acc_old, product48, m_mulacc.result, _accurate_multiplier);

	// 50-bit guarded accumulator + saturating-accumulator readout (sticky-toggle latch; see
	// macComputeSat above). mac=0 loads and clears the latch; each accumulate toggles it by the per-add
	// bit-47 overflow. The substituted rail follows bit 47 of the current accumulator value.
	//
	// READ-AFTER-SKIP SHADOW: the multiplier+adder+latch run EVERY cycle, so the would-be result and
	// would-be latch (m_mac_sat / m_mac_shadow_overflow) are computed even when this MAC is SKIPPED.
	// The instruction immediately after reads MACL/MACH ($F2/$F3) from this shadow (read_reg 242/243) —
	// a 1-cycle read-after-skip hazard, silicon-verified (test7_fuzz: skipped overflowing accumulate
	// rails its read at gap-0 only, skipped mac=0 load reads raw at gap-0 only; both revert at gap>=1).
	// The COMMITTED accumulator/sticky-latch (m_machl / m_mac_overflow) advance only when NOT skipped,
	// so a skipped MAC never persistently changes them. For a non-skipped MAC the shadow equals the
	// committed state, so this is identical to the old behaviour there.
	bool wb_overflow = m_mac_overflow;
	macComputeSat(m_mulacc.accumulate, acc_old, product48, m_mulacc.result, wb_overflow);
	m_mac_sat = macStore(m_mulacc.result);
	m_mac_shadow_overflow = wb_overflow;
	if (m_mulacc.write_result)
	{
		m_machl = m_mac_sat;
		m_mac_overflow = wb_overflow;
		const int32_t tmp = m_mac_overflow ? macSatHigh(m_machl) : macHigh(m_machl);
		if ((m_mulacc.dst & SrcDstReg) != 0)
			write_reg(m_mulacc.c_reg, tmp);
		if ((m_mulacc.dst & SrcDstDelay) != 0)
		{
			write_to_dol(tmp);
		}
	}
	// Harmless in execute_one (write_result is overwritten by !skip right after); required in the END
	// drain so the just-committed MAC is not re-fired at the next PC=0.
	m_mulacc.write_result = false;
	m_mac_writtenback = true;
}

void ES5510::alu_operation_end(const bool _accurate_multiplier)
{
	if (m_halt_asserted)
	{
		// Complete the pending MAC writeback now using operands freshly read at END's tick.
		// Without this, the writeback would fire on the next run_once at PC=0 — and if the
		// host reloaded the program (or wrote new GPRs) in between, those operands are stale
		// and clobber the firmware's setup.
		if (!m_mac_writtenback)
		{
			commit_pending_mac(_accurate_multiplier);
		}
		// ALU op=0xf returns 0 (default branch in alu_operation), so firing it would just
		// write 0 to a_reg — suppress instead.
		m_alu.write_result = false;

		// HALT completes both pending RAM stages, then clears the pipeline. Marker
		// reads in END-2/END-1/END leave the END marker in DIL while halted, and PC0/PC1
		// both continue to see that marker after resume (real chip:
		// halt_ram_timing.py). DIL is retained; the DOL pointers/count reset.
		apply_ram_op(m_ram_p);
		apply_ram_op(m_ram);
		m_ram = {};
		m_ram_p = {};
		m_ram_pp = {};

		m_state = State::Halted;
		m_host_control &= ~0x04;
		m_dol_count = 0;
	}

	m_dbase -= m_memincrement;
	if (m_dbase < 0)
		m_dbase = m_dlength;

	if (m_state == State::Running)
		m_pc = 0;
}

int32_t ES5510::alu_operation(const uint8_t op, const int32_t a, const int32_t b, uint8_t &flags) const
{
	int32_t tmp;
	switch (op)
	{
	case 0x0:
		tmp = add24(a, b, flags);
		return saturate24(tmp, flags, (a & 0x00800000) != 0);
	case 0x1:
		tmp = sub24(a, b, flags);
		return saturate24(tmp, flags, (a & 0x00800000) != 0);
	case 0x2:
		return add24(a, b, flags);
	case 0x3:
		return sub24(a, b, flags);
	case 0x4:
		sub24(a, b, flags);
		return a;
	case 0x5:
	{
		const int32_t r = a & b;
		flags = set_flag_to(flags, FLAG_N, (r & 0x00800000) != 0);
		flags = set_flag_to(flags, FLAG_Z, r == 0);
		return r;
	}
	case 0x6:
	{
		const int32_t r = a | b;
		flags = set_flag_to(flags, FLAG_N, (r & 0x00800000) != 0);
		flags = set_flag_to(flags, FLAG_Z, r == 0);
		return r;
	}
	case 0x7:
	{
		const int32_t r = a ^ b;
		flags = set_flag_to(flags, FLAG_N, (r & 0x00800000) != 0);
		flags = set_flag_to(flags, FLAG_Z, r == 0);
		return r;
	}
	case 0x8:
	{
		flags = set_flag_to(flags, FLAG_N, false);
		const bool neg = (b & 0x00800000) != 0;
		flags = set_flag_to(flags, FLAG_C, neg);
		const int32_t r = neg ? (0x00ffffff ^ b) : b;
		flags = set_flag_to(flags, FLAG_Z, r == 0); // HW sets Z on every zero result
		return r;
	}
	case 0x9:
		return b;
	case 0xa:
		return asl24(b, 2, flags);
	case 0xb:
		return asl24(b, 8, flags);
	case 0xc:
	{
		const int32_t r = (b << 15) & 0x007fffff;
		flags = set_flag_to(flags, FLAG_N, false);
		flags = set_flag_to(flags, FLAG_C, (b & 0x00000100) != 0);
		flags = set_flag_to(flags, FLAG_Z, r == 0); // HW sets Z on every zero result
		return r;
	}
	case 0xd:
	{
		// DIFF = $7FFFFF - B. sub24 gives the result and correct N/C/Z, but its V is computed from the
		// constant $7FFFFF; on silicon DIFF's overflow comes from the A-bus (a = dst reg / DIL) instead:
		// V = sign(a) ^ sign(b), and LT = N ^ V. Silicon-verified (flags2 RE, 288/288).
		const int32_t r = sub24(0x007fffff, b, flags);
		const bool v = ((a ^ b) & 0x00800000) != 0;
		flags = set_flag_to(flags, FLAG_V, v);
		flags = set_flag_to(flags, FLAG_LT, is_flag_set(flags, FLAG_N) ^ v);
		return r;
	}
	case 0xe:
	{
		const int32_t r = (b >> 1) | (b & 0x00800000);
		flags = set_flag_to(flags, FLAG_N, (b & 0x00800000) != 0);
		flags = set_flag_to(flags, FLAG_C, (b & 1) != 0);
		flags = set_flag_to(flags, FLAG_Z, r == 0); // HW sets Z on every zero result
		return r;
	}
	default:
		return 0;
	}
}

uint8_t ES5510::set_flag_to(const uint8_t flags, const uint8_t flag, const bool set)
{
	return set ? static_cast<uint8_t>(flags | flag) : static_cast<uint8_t>(flags & ~flag);
}

bool ES5510::is_flag_set(const uint8_t flags, const uint8_t flag) { return (flags & flag) != 0; }

int32_t ES5510::add24(const int32_t a, const int32_t b, uint8_t &flags)
{
	const int32_t a_sign = a & 0x00800000;
	const int32_t b_sign = b & 0x00800000;
	const int32_t result = a + b;
	const int32_t result_sign = result & 0x00800000;

	const bool overflow = (a_sign == b_sign) && (a_sign != result_sign);
	const bool carry = (result & 0x01000000) != 0;
	const bool negative = result_sign != 0;
	const bool less_than = (overflow && !negative) || (!overflow && negative);

	flags = set_flag_to(flags, FLAG_C, carry);
	flags = set_flag_to(flags, FLAG_N, negative);
	flags = set_flag_to(flags, FLAG_Z, (result & 0x00ffffff) == 0);
	flags = set_flag_to(flags, FLAG_V, overflow);
	flags = set_flag_to(flags, FLAG_LT, less_than);

	return result & 0x00ffffff;
}

int32_t ES5510::saturate24(const int32_t value, uint8_t &flags, const bool negative)
{
	if (is_flag_set(flags, FLAG_V))
	{
		flags = set_flag_to(flags, FLAG_N, negative);
		// LT = N ^ V (signed less-than). saturate24 overwrites N with the rail sign, so LT must be
		// recomputed from the POST-saturation N — silicon-verified (flags2 RE, ADD/SUB LT == N^V 288/288).
		// Here V is set, so LT = negative ^ 1 = !negative. (The pre-sat LT from add24/sub24 used the
		// pre-sat N and was wrong on overflow.)
		flags = set_flag_to(flags, FLAG_LT, !negative);
		// Z is NOT cleared on saturation: silicon sets Z from the PRE-saturation
		// low-24 result (audit C09, chip-verified — ADD MIN+MIN and ASL2 $400000
		// overflow to a pre-sat low-24 of 0 and read Z=1 despite the saturated value).
		// add24/sub24 already set Z on their pre-saturation result; leave it.
		return negative ? 0x00800000 : 0x007fffff;
	}
	return value;
}

int32_t ES5510::sub24(const int32_t a, const int32_t b, uint8_t &flags)
{
	// True subtraction as a + ~b + 1, NOT add24(a, negate24(b)): folding the
	// negate into the operand loses the carry-in (C reads as borrow for b == 0)
	// and b's original sign, so overflow goes undetected for b == $800000 —
	// spec 3.3.1 requires e.g. SUB 0 - MIN to saturate to $7FFFFF.
	const int32_t a_sign = a & 0x00800000;
	const int32_t b_sign = b & 0x00800000;
	const int32_t result = a + ((b & 0x00ffffff) ^ 0x00ffffff) + 1;
	const int32_t result_sign = result & 0x00800000;

	const bool overflow = (a_sign != b_sign) && (a_sign != result_sign);
	// Hardware-validated (64/64): C on SUB/SUBU/CMP/DIFF = borrow = unsigned(a) <
	// unsigned(b), i.e. the *complement* of the carry-out (no-borrow) convention.
	const bool carry = (result & 0x01000000) == 0; // C = borrow (unsigned a < b)
	const bool negative = result_sign != 0;
	const bool less_than = (overflow && !negative) || (!overflow && negative);

	flags = set_flag_to(flags, FLAG_C, carry);
	flags = set_flag_to(flags, FLAG_N, negative);
	flags = set_flag_to(flags, FLAG_Z, (result & 0x00ffffff) == 0);
	flags = set_flag_to(flags, FLAG_V, overflow);
	flags = set_flag_to(flags, FLAG_LT, less_than);

	return result & 0x00ffffff;
}

int32_t ES5510::asl24(const int32_t value, const int shift, uint8_t &flags)
{
	const int32_t src24 = value & 0x00ffffff;
	const bool carry = ((src24 >> (24 - shift)) & 1) != 0;
	const int64_t shifted = sign_extend(src24, 24) << shift;
	const bool overflow = (shifted > 0x007fffffLL) || (shifted < -0x00800000LL);
	const int32_t result =
		overflow ? (shifted < 0 ? 0x00800000 : 0x007fffff) : (static_cast<int32_t>(shifted) & 0x00ffffff);

	flags = set_flag_to(flags, FLAG_V, overflow);
	flags = set_flag_to(flags, FLAG_N, (result & 0x00800000) != 0);
	// Z from the PRE-saturation shifted value (chip-verified, audit C09): ASL2 $400000
	// overflows to low-24 == 0 and reads Z=1 even though the saturated result is $7FFFFF.
	flags = set_flag_to(flags, FLAG_Z, (static_cast<int32_t>(shifted) & 0x00ffffff) == 0);

	return result;
}

int8_t ES5510::count_low_ones(int32_t x)
{
	int8_t n = 0;
	while ((x & 1) == 1)
	{
		++n;
		x >>= 1;
	}
	return n;
}

int64_t ES5510::sign_extend(const int64_t value, const int bits)
{
	const int64_t shift = 64 - bits;
	return (value << shift) >> shift;
}
