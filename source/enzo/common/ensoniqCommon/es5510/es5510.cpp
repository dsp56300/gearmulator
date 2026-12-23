#include "es5510.hpp"

#include "es5510_lowering.hpp"

#include "esp/espJit.hpp"

#include "jitCompileWorker.h"

#include <algorithm>
#include <cstring>
#include <string>

// Runs a program on the generated code once that is compiled and on the interpreter until then. Both work on
// es5510::Registers and give the same bits, so the switch, whenever the worker is done, cannot be heard.
struct ES5510::JitDispatcher
{
	struct Snapshot
	{
		std::array<uint64_t, es5510::ProgramWords> program{};
		bool ioCallbacks = false;
	};

	espJit::Code code;
	Snapshot current; // what the code, or the compile in flight, is of
	bool ready = false;
	uint64_t compiles = 0;

	// Declared after the back end so that it is destroyed, and its thread joined, first.
	chips::JitCompileWorker<espJit::Code::Compile, Snapshot> compiler{[this](const Snapshot &_snapshot) {
		const auto program = es5510::lower(_snapshot.program, _snapshot.ioCallbacks, espJit::g_reuseWindow);
		return program && code.compile(*program);
	}};

	// Per pass, with the program when it was written to.
	bool update(const ES5510 &_esp, const bool _programDirty)
	{
		const auto fill = [&](Snapshot &_snapshot) { _snapshot = current; };
		if (_programDirty)
		{
			const bool ioCallbacks = _esp.m_io_read_cb || _esp.m_io_write_cb;
			if (compiles + compiler.inFlight() == 0 || current.program != _esp.m_instr || current.ioCallbacks != ioCallbacks)
			{
				current = {_esp.m_instr, ioCallbacks};
				ready = false;
				compiler.kick(fill);
			}
		}
		bool compiled = false;
		if (compiler.poll(fill, compiled))
		{
			ready = compiled;
			++compiles;
		}
		return ready;
	}
};

ES5510::ES5510() : m_dram(std::make_unique<int16_t[]>(DRAM_SIZE))
{
	m_dram_data = m_dram.get();
	reset();
}

ES5510::~ES5510() = default;
ES5510::ES5510(ES5510 &&) noexcept = default;
ES5510 &ES5510::operator=(ES5510 &&) noexcept = default;

void ES5510::reset()
{
	m_halt_asserted = true;
	m_pc = 0;
	m_state = State::Running;

	m_gpr.fill(0);
	m_instr.fill(0);
	m_decoded.fill(es5510::decode(0));
	m_program_dirty = true;
	std::fill_n(m_dram_data, DRAM_SIZE, 0);

	m_ser0r = m_ser0l = m_ser1r = m_ser1l = 0;
	m_ser2r = m_ser2l = m_ser3r = m_ser3l = 0;
	m_machl = 0;
	m_mac_overflow = false;
	m_mac_sat = 0;
	m_mac_shadow_overflow = false;
	m_mac_writtenback = true;
	m_at_pass_start = true;

	m_dil = 0;
	m_memsiz = 0x00ffffff;
	m_memmask = 0;
	m_memincrement = 0x01000000;
	m_memshift = 24;
	m_dlength = 0;
	m_abase = m_bbase = m_dbase = 0;
	m_sigreg = 0;
	m_mulshift = 2;
	m_ccr = 0;
	m_cmr = 0;

	m_dol = {0, 0};
	m_dol_count = 0;

	m_dil_latch = m_dol_latch = m_dadr_latch = m_gpr_latch = 0;
	m_instr_latch = 0;
	m_ram_sel = 0;
	m_host_control = 0x04; // Host access not OK while running.
	m_host_serial = 0;

	m_alu = {};
	m_mulacc = {};
	m_ram = {};
	m_ram_p = {};
	m_ram_pp = {};
}

uint8_t ES5510::host_r(const uint16_t offset)
{
	uint8_t ret = 0x00;
	switch (offset)
	{
	case 0x00:
		ret = static_cast<uint8_t>((m_gpr_latch >> 16) & 0xff);
		break;
	case 0x01:
		ret = static_cast<uint8_t>((m_gpr_latch >> 8) & 0xff);
		break;
	case 0x02:
		ret = static_cast<uint8_t>(m_gpr_latch & 0xff);
		break;

	case 0x03:
		ret = static_cast<uint8_t>((m_instr_latch >> 40) & 0xff);
		break;
	case 0x04:
		ret = static_cast<uint8_t>((m_instr_latch >> 32) & 0xff);
		break;
	case 0x05:
		ret = static_cast<uint8_t>((m_instr_latch >> 24) & 0xff);
		break;
	case 0x06:
		ret = static_cast<uint8_t>((m_instr_latch >> 16) & 0xff);
		break;
	case 0x07:
		ret = static_cast<uint8_t>((m_instr_latch >> 8) & 0xff);
		break;
	case 0x08:
		ret = static_cast<uint8_t>(m_instr_latch & 0xff);
		break;

	case 0x09:
		ret = static_cast<uint8_t>((m_dil_latch >> 16) & 0xff);
		break;
	case 0x0a:
		ret = static_cast<uint8_t>((m_dil_latch >> 8) & 0xff);
		break;
	case 0x0b:
		ret = 0x00;
		break;

	case 0x0c:
		ret = static_cast<uint8_t>((m_dol_latch >> 16) & 0xff);
		break;
	case 0x0d:
		ret = static_cast<uint8_t>((m_dol_latch >> 8) & 0xff);
		break;
	case 0x0e:
		ret = 0xff;
		break;

	case 0x0f:
		ret = static_cast<uint8_t>((m_dadr_latch >> 16) & 0xff);
		break;
	case 0x10:
		ret = static_cast<uint8_t>((m_dadr_latch >> 8) & 0xff);
		break;
	case 0x11:
		ret = static_cast<uint8_t>(m_dadr_latch & 0xff);
		break;

	case 0x12:
		// Host Control read. Silicon-measured (SD-1 rig, 2026-06-21): reads 0x00 while RUNNING (HALT low);
		// when HALTED it reads bit7=1 (host-access/idle status — undocumented, manual lists bit7 as N.A.)
		// plus the writable Refresh-Disable (bit0) and RAM-Clear (bit1) bits read back, while bit2 (Host
		// Access OK/, read-only) reads 0 when ready. The emulator previously hardcoded 0x00.
		ret = m_halt_asserted ? static_cast<uint8_t>(0x80 | (m_host_control & 0x03)) : 0x00;
		break;
	case 0x16:
		ret = 0x27;
		break;

	default:
		ret = 0x00;
		break;
	}

	return ret;
}

void ES5510::host_w(const uint16_t offset, const uint8_t data)
{
	switch (offset)
	{
	case 0x00:
		m_gpr_latch = (m_gpr_latch & 0x00ffff) | (static_cast<int32_t>(data) << 16);
		break;
	case 0x01:
		m_gpr_latch = (m_gpr_latch & 0xff00ff) | (static_cast<int32_t>(data) << 8);
		break;
	case 0x02:
		m_gpr_latch = (m_gpr_latch & 0xffff00) | static_cast<int32_t>(data);
		break;

	case 0x03:
		m_instr_latch = (m_instr_latch & 0x00ffffffffffULL) | (static_cast<uint64_t>(data) << 40);
		break;
	case 0x04:
		m_instr_latch = (m_instr_latch & 0xff00ffffffffULL) | (static_cast<uint64_t>(data) << 32);
		break;
	case 0x05:
		m_instr_latch = (m_instr_latch & 0xffff00ffffffULL) | (static_cast<uint64_t>(data) << 24);
		break;
	case 0x06:
		m_instr_latch = (m_instr_latch & 0xffffff00ffffULL) | (static_cast<uint64_t>(data) << 16);
		break;
	case 0x07:
		m_instr_latch = (m_instr_latch & 0xffffffff00ffULL) | (static_cast<uint64_t>(data) << 8);
		break;
	case 0x08:
		m_instr_latch = (m_instr_latch & 0xffffffffff00ULL) | static_cast<uint64_t>(data);
		break;

	case 0x0c:
		m_dol_latch = (m_dol_latch & 0x00ffff) | (static_cast<int32_t>(data) << 16);
		break;
	case 0x0d:
		m_dol_latch = (m_dol_latch & 0xff00ff) | (static_cast<int32_t>(data) << 8);
		break;
	case 0x0e:
		m_dol_latch = (m_dol_latch & 0xffff00) | static_cast<int32_t>(data);
		break;

	case 0x0f:
	{
		m_dadr_latch = (m_dadr_latch & 0x00ffff) | (static_cast<uint32_t>(data) << 16);
		const auto physAddr = static_cast<int32_t>((m_dadr_latch & m_memmask) >> m_memshift);
		if (m_ram_sel)
			m_dil_latch = static_cast<int32_t>(dram_r(physAddr)) << 8;
		else
		{
			const auto val = static_cast<int16_t>(m_dol_latch >> 8);
			dram_w(physAddr, val);
		}
	}
	break;
	case 0x10:
		m_dadr_latch = (m_dadr_latch & 0xff00ff) | (static_cast<uint32_t>(data) << 8);
		break;
	case 0x11:
		m_dadr_latch = (m_dadr_latch & 0xffff00) | static_cast<uint32_t>(data);
		break;

	case 0x12:
		m_host_control = (m_host_control & 0x4) | (data & 0x3);
		if ((m_host_control & 0x2) != 0)
		{
			if (m_state == State::Halted)
				std::fill_n(m_dram_data, DRAM_SIZE, 0);
			m_host_control &= ~0x2;
		}
		break;

	case 0x14:
		m_ram_sel = data & 0x80;
		break;

	case 0x18:
		m_host_serial = data;
		break;

	case 0x1f:
		if (m_halt_asserted)
			m_state = State::Halted;
		break;

	case 0x80:
		if (data < 0xa0)
			m_instr_latch = m_instr[data];
		if (data < 0xc0)
			m_gpr_latch = m_gpr[data] & 0x00ffffff;
		else if (data >= 0xea)
			m_gpr_latch = read_reg(data);
		break;

	case 0xa0:
		write_reg(data, m_gpr_latch);
		break;

	case 0xc0:
		if (data < 0xa0)
			write_instruction(data, m_instr_latch & 0xffffffffffffULL);
		break;

	case 0xe0:
		if (data < 0xa0)
			write_instruction(data, m_instr_latch & 0xffffffffffffULL);
		write_reg(data, m_gpr_latch);
		break;

	default:
		break;
	}
}

void ES5510::write_instruction(const uint8_t _address, const uint64_t _instruction)
{
	if (m_instr[_address] == _instruction)
		return;
	m_instr[_address] = _instruction;
	m_decoded[_address] = es5510::decode(_instruction);
	m_program_dirty = true;
}

// Serial registers are immediate here. Real hardware clocks output through a
// slot-timed one-frame latch; model that delay at the device/serial boundary.
int16_t ES5510::ser_r(const int offset) const
{
	switch (offset)
	{
	case 0:
		return m_ser0l;
	case 1:
		return m_ser0r;
	case 2:
		return m_ser1l;
	case 3:
		return m_ser1r;
	case 4:
		return m_ser2l;
	case 5:
		return m_ser2r;
	case 6:
		return m_ser3l;
	case 7:
		return m_ser3r;
	default:
		return 0;
	}
}

void ES5510::ser_w(const int offset, const int16_t data)
{
	switch (offset)
	{
	case 0:
		m_ser0l = data;
		break;
	case 1:
		m_ser0r = data;
		break;
	case 2:
		m_ser1l = data;
		break;
	case 3:
		m_ser1r = data;
		break;
	case 4:
		m_ser2l = data;
		break;
	case 5:
		m_ser2r = data;
		break;
	case 6:
		m_ser3l = data;
		break;
	case 7:
		m_ser3r = data;
		break;
	default:
		break;
	}
}

void ES5510::run_once()
{
	if (jit_ready())
	{
		m_active_backend = Backend::Jit;
		m_jit->code.run(static_cast<es5510::Registers *>(this), 0, 1);

		// What END does in alu_operation_end()
		m_state = State::Halted;
		m_halt_asserted = true;
		m_host_control &= ~0x04;
		m_dol_count = 0;
		m_dbase -= m_memincrement;
		if (m_dbase < 0)
			m_dbase = m_dlength;
		return;
	}

	const bool accurate = accurate_multiplier();
	m_active_backend = accurate ? Backend::Interpreter : Backend::Bridge;
	set_halt(false);
	if (m_state == State::Halted)
		execute_one(accurate);
	set_halt(true);

	while (m_state != State::Halted)
		execute_one(accurate);
	m_at_pass_start = true;
}

bool ES5510::jit_ready()
{
	if (m_backend != Backend::Auto && m_backend != Backend::Jit)
		return false;
	if (!m_jit)
		return false;
	const bool ready = m_jit->update(*this, m_program_dirty);
	m_program_dirty = false;
	return ready && m_at_pass_start;
}

bool ES5510::accurate_multiplier() const
{
#if ES5510_MULTIPLIER_CORRECTION_TABLE
	return m_backend == Backend::Interpreter || (m_backend != Backend::Bridge && !espJit::Code::Available);
#else
	return false;
#endif
}

void ES5510::set_backend(const Backend backend)
{
	m_backend = backend;
	if (!espJit::Code::Available || (backend != Backend::Auto && backend != Backend::Jit))
		return;
	if (!m_jit)
	{
		m_jit = std::make_unique<JitDispatcher>();
		m_program_dirty = true;
	}
	m_jit->compiler.setSynchronous(backend == Backend::Jit);
}

void ES5510::set_io_read_callback(std::function<int32_t(uint32_t)> cb)
{
	m_io_read_cb = std::move(cb);
	m_program_dirty = true;
}

void ES5510::set_io_write_callback(std::function<void(uint32_t, int32_t)> cb)
{
	m_io_write_cb = std::move(cb);
	m_program_dirty = true;
}

bool ES5510::jit_available() { return espJit::Code::Available; }

uint64_t ES5510::jit_compile_count() const { return m_jit ? m_jit->compiles : 0; }

void ES5510::run_continuous(int passes)
{
	if (passes < 1)
		passes = 1;

	const bool accurate = accurate_multiplier();
	m_active_backend = accurate ? Backend::Interpreter : Backend::Bridge;
	m_at_pass_start = false;
	set_halt(false);
	int ends = 0;
	long guard = 0;
	const long limit = static_cast<long>(passes) * 8192 + 100000;

	if (m_state == State::Halted)
	{
		const bool at_end = ((m_instr[0] >> 12) & 0x0f) == 0x0f;
		execute_one(accurate);
		if (at_end && ++ends >= passes)
			return;
	}

	while (m_state != State::Halted && guard++ < limit)
	{
		const bool at_end = ((m_instr[m_pc] >> 12) & 0x0f) == 0x0f;
		execute_one(accurate);
		if (at_end && ++ends >= passes)
			return;
	}
}

void ES5510::dump_state(std::FILE *out) const
{
	if (!out)
		return;
	// Fixed 808-byte record; layout documented in es5510.hpp / parse_state_dump.py.
	std::fwrite(m_gpr.data(), sizeof(int32_t), m_gpr.size(), out); // 192 x int32 GPRs
	const int16_t ser[8] = {m_ser0l, m_ser0r, m_ser1l, m_ser1r,
							m_ser2l, m_ser2r, m_ser3l, m_ser3r}; // [6]=L out, [7]=R out
	std::fwrite(ser, sizeof(int16_t), 8, out);
	const int32_t dol[3] = {m_dol[0], m_dol[1], static_cast<int32_t>(m_dol_count)};
	std::fwrite(dol, sizeof(int32_t), 3, out);
	std::fwrite(&m_dil, sizeof(int32_t), 1, out);
	std::fwrite(&m_machl, sizeof(int64_t), 1, out);
}

void ES5510::list_program(std::FILE *out) const
{
	auto reg_name = [](const uint8_t reg) -> const char * {
		switch (reg)
		{
		case 234:
			return "SER0R";
		case 235:
			return "SER0L";
		case 236:
			return "SER1R";
		case 237:
			return "SER1L";
		case 238:
			return "SER2R";
		case 239:
			return "SER2L";
		case 240:
			return "SER3R";
		case 241:
			return "SER3L";
		case 242:
			return "MACL";
		case 243:
			return "MACH";
		case 244:
			return "DIL/MEMSIZ";
		case 245:
			return "DLENGTH";
		case 246:
			return "ABASE";
		case 247:
			return "BBASE";
		case 248:
			return "DBASE";
		case 249:
			return "SIGREG";
		case 250:
			return "CCR";
		case 251:
			return "CMR";
		case 252:
			return "MINUS1";
		case 253:
			return "MIN";
		case 254:
			return "MAX";
		case 255:
			return "ZERO";
		default:
			return nullptr;
		}
	};

	auto describe_reg = [&](const uint8_t reg, const char *alias) -> std::string {
		const char *base = reg_name(reg);
		char gpr[16];
		if (base == nullptr)
		{
			std::snprintf(gpr, sizeof(gpr), "GPR_%02x", reg);
			base = gpr;
		}

		if (alias != nullptr && alias[0] != '\0')
			return std::string(base) + "/" + alias;
		return std::string(base);
	};

	auto describe_src_dst = [&](const uint8_t reg, const char *alias, const OpSrcDst mode) -> std::string {
		switch (mode)
		{
		case SrcDstReg:
			return describe_reg(reg, alias);
		case SrcDstDelay:
			return "Delay";
		case SrcDstBoth:
			return describe_reg(reg, alias) + ",Delay";
		default:
			return "?";
		}
	};

	auto describe_instr = [&](const uint64_t instr, const uint32_t gpr_value, const char *a_name, const char *b_name,
							  const char *c_name, const char *d_name) -> std::string {
		static constexpr const char *k_alu_opcode[16] = {"ADD", "SUB", "ADDU", "SUBU", "CMP",  "AND",  "OR",  "XOR",
														 "ABS", "MOV", "ASL2", "ASL8", "LS15", "DIFF", "ASR", "END"};
		static constexpr uint8_t k_alu_operands[16] = {2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 0};
		static constexpr const char *k_ram_desc[8] = {
			"Read Delay+%06x",		 "Write Delay+%06x",	 "Read Table A+%06x",
			"Write Table A+%06x",	 "Read Table B+%06x",	 "Read Delay+%06x and Dump FIFO",
			"Read from I/O at %06x", "Write to I/O at %06x",
		};

		const uint8_t d_reg = static_cast<uint8_t>((instr >> 40) & 0xff);
		const uint8_t c_reg = static_cast<uint8_t>((instr >> 32) & 0xff);
		const uint8_t b_reg = static_cast<uint8_t>((instr >> 24) & 0xff);
		const uint8_t a_reg = static_cast<uint8_t>((instr >> 16) & 0xff);
		const uint8_t alu_opcode = static_cast<uint8_t>((instr >> 12) & 0x0f);
		const uint8_t operand_select = static_cast<uint8_t>((instr >> 8) & 0x0f);
		const bool skippable = ((instr >> 7) & 0x01) != 0;
		const bool mac_acc = ((instr >> 6) & 0x01) != 0;
		const uint8_t ram_control = static_cast<uint8_t>((instr >> 3) & 0x07);
		const OpSelect &op_select = kOperandSelect[operand_select];

		std::string out;
		const uint8_t operands = k_alu_operands[alu_opcode];
		if (operands == 0)
		{
			out += k_alu_opcode[alu_opcode];
		}
		else if (operands == 1)
		{
			// A 1-operand ALU op fetches its operand from the B field on the Y bus; alu_src=Delay is an
			// X/A-side flag it ignores (silicon-verified, see execute_one). DIL appears here only when the
			// B field addresses DIL's GPR ($F4), which describe_reg renders as "DIL/MEMSIZ". (MAME's
			// disassembler instead routes alu_src onto B for 1-op ops; that case never occurs in real
			// programs, so this only differs for synthetic 1-op + alu_src=Delay instructions.)
			out += k_alu_opcode[alu_opcode];
			out += ' ';
			out += describe_reg(b_reg, b_name);
			out += " >";
			out += describe_src_dst(a_reg, a_name, op_select.alu_dst);
		}
		else
		{
			out += k_alu_opcode[alu_opcode];
			out += ' ';
			out += describe_src_dst(a_reg, a_name, op_select.alu_src);
			out += ' ';
			out += describe_reg(b_reg, b_name);
			out += " >";
			out += describe_src_dst(a_reg, a_name, op_select.alu_dst);
		}

		out += "; ";
		if (mac_acc)
			out += "MAC + ";
		out += describe_src_dst(c_reg, c_name, op_select.mac_src);
		out += " * ";
		out += describe_reg(d_reg, d_name);
		out += " >";
		out += describe_src_dst(c_reg, c_name, op_select.mac_dst);

		char ram_buf[64];
		std::snprintf(ram_buf, sizeof(ram_buf), k_ram_desc[ram_control], gpr_value & 0x00ffffff);
		out += "; ";
		out += ram_buf;
		if (skippable)
			out += "; skippable";
		return out;
	};

	bool is_written[0x100] = {};
	bool is_read[0x100] = {};
	char names[0x100][16] = {};

	int addr = 0;
	for (; addr < 0xa0; ++addr)
	{
		const uint64_t instr = m_instr[addr];
		const uint8_t a_reg = static_cast<uint8_t>((instr >> 16) & 0xff);
		const uint8_t b_reg = static_cast<uint8_t>((instr >> 24) & 0xff);
		const uint8_t c_reg = static_cast<uint8_t>((instr >> 32) & 0xff);
		const uint8_t d_reg = static_cast<uint8_t>((instr >> 40) & 0xff);
		const uint8_t alu_op = static_cast<uint8_t>((instr >> 12) & 0x0f);
		if (alu_op == 0x0f)
			break;

		const uint8_t operand_select = static_cast<uint8_t>((instr >> 8) & 0x0f);
		const OpSelect &op_select = kOperandSelect[operand_select];

		if (op_select.mac_src == SrcDstReg)
			is_read[c_reg] = true;
		is_read[d_reg] = true;
		if (op_select.mac_dst != SrcDstDelay)
			is_written[c_reg] = true;

		const uint8_t alu_operands = (alu_op <= 0x7) ? 2 : ((alu_op <= 0xe) ? 1 : 0);
		if (alu_operands == 1)
		{
			// 1-op ops always read the B field (Y bus); alu_src=Delay routes DIL onto the unused X/A bus.
			is_read[b_reg] = true;
		}
		else if (alu_operands == 2)
		{
			if (op_select.alu_src == SrcDstReg)
				is_read[a_reg] = true;
			is_read[b_reg] = true;
		}

		// Keep parity with MAME's list_program behavior.
		if (op_select.mac_dst != SrcDstDelay)
			is_written[a_reg] = true;
	}

	int var_index = 1;
	int const_index = 1;
	for (int i = 0; i < 0xc0; ++i)
	{
		if (is_written[i])
			std::snprintf(names[i], sizeof(names[i]), "v_%03d", var_index++);
		else if (is_read[i])
			std::snprintf(names[i], sizeof(names[i]), "c_%03d", const_index++);
		else
			names[i][0] = '\0';
	}
	for (int i = 0xc0; i < 0x100; ++i)
		names[i][0] = '\0';

	for (addr = 0; addr < 0xa0; ++addr)
	{
		const uint64_t instr = m_instr[addr];
		const uint8_t a_reg = static_cast<uint8_t>((instr >> 16) & 0xff);
		const uint8_t b_reg = static_cast<uint8_t>((instr >> 24) & 0xff);
		const uint8_t c_reg = static_cast<uint8_t>((instr >> 32) & 0xff);
		const uint8_t d_reg = static_cast<uint8_t>((instr >> 40) & 0xff);
		const std::string desc = describe_instr(instr, static_cast<uint32_t>(m_gpr[addr]), names[a_reg], names[b_reg],
												names[c_reg], names[d_reg]);

		const int32_t signed_gpr = static_cast<int32_t>(sign_extend(m_gpr[addr] & 0x00ffffff, 24));
		std::fprintf(out, "%02x: %012llx %06x (%8d) %s\n", addr,
					 static_cast<unsigned long long>(instr & 0xffffffffffffULL),
					 static_cast<unsigned>(m_gpr[addr] & 0x00ffffff), signed_gpr, desc.c_str());
	}

	for (; addr < 0xc0; ++addr)
	{
		const int32_t signed_gpr = static_cast<int32_t>(sign_extend(m_gpr[addr] & 0x00ffffff, 24));
		std::fprintf(out, "%02x: %06x (%d)\n", addr, static_cast<unsigned>(m_gpr[addr] & 0x00ffffff), signed_gpr);
	}
}
