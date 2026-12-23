#pragma once

#include "es5510_state.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

// The default multiplier includes the measured 4 KiB low-product correction
// table. Define ES5510_MULTIPLIER_CORRECTION_TABLE=0 for a smaller scalar
// 24x24 multiplier. Both modes use the silicon-matched guarded accumulator and
// saturation behavior.
#ifndef ES5510_MULTIPLIER_CORRECTION_TABLE
#define ES5510_MULTIPLIER_CORRECTION_TABLE 1
#endif

class ES5510 : private es5510::Registers
{
public:
	// The interpreter is the best-known silicon model. The generated code uses a plain multiplier, which leaves
	// out the correction table and with it an occasional last bit; everything else is the same.
	enum class Backend : uint8_t
	{
		Auto, // generated code; Bridge while a changed program compiles on a worker thread, or when it cannot be
		Interpreter, // the silicon model
		Jit, // as Auto, but compiling on the calling thread. For tests and measurements
		Bridge, // the interpreter with the multiplier of the generated code, bit-identical to it
	};

	ES5510();
	~ES5510();

	ES5510(const ES5510 &) = delete;
	ES5510 &operator=(const ES5510 &) = delete;
	ES5510(ES5510 &&) noexcept;
	ES5510 &operator=(ES5510 &&) noexcept;

	void reset();

	uint8_t host_r(uint16_t offset);
	void host_w(uint16_t offset, uint8_t data);

	int16_t ser_r(int offset) const;
	void ser_w(int offset, int16_t data);
	// Without them I/O space reads as 0. With them, programs that use I/O space run on the interpreter.
	void set_io_read_callback(std::function<int32_t(uint32_t)> cb);
	void set_io_write_callback(std::function<void(uint32_t, int32_t)> cb);

	void set_halt(bool halt) { m_halt_asserted = halt; }
	bool get_halt() const { return m_halt_asserted; }

	// Can be changed between any two passes. Starts a thread for Auto, so not from the audio thread.
	void set_backend(Backend backend);
	Backend get_backend() const { return m_backend; }
	// What ran the last pass: Jit, Bridge or Interpreter
	Backend get_active_backend() const { return m_active_backend; }
	static bool jit_available();
	// Programs compiled so far
	uint64_t jit_compile_count() const;

	void run_once();
	// Execute complete END-delimited passes with HALT deasserted and return at
	// PC0 without clearing the RAM pipeline or DOL FIFO. This models normal
	// free-running silicon while still allowing the caller to update serial
	// inputs at each program boundary.
	void run_continuous(int passes = 1);
	// Dump the loaded program + GPR state in disassembled form. Defaults to
	// stdout; pass an open FILE* to capture the snapshot to a file.
	void list_program(std::FILE *out = stdout) const;

	// Append one fixed 808-byte binary record of the full ESP runtime state (call once
	// per program pass / output sample). Layout:
	//   192 x int32 GPRs ; 8 x int16 SER (0l,0r,1l,1r,2l,2r,3l,3r — [6]/[7] = L/R out) ;
	//   int32 dol[0],dol[1],dol_count ; int32 dil ; int64 machl.
	// No-op if out is null. (Binary; parse with parse_state_dump.py.)
	void dump_state(std::FILE *out) const;

private:
	using State = es5510::State;
	using OpSrcDst = es5510::OpSrcDst;
	using RamControlAccess = es5510::RamControlAccess;
	using RamCycle = es5510::RamCycle;
	using OpSelect = es5510::OpSelect;
	using RamControl = es5510::RamControl;
	using Alu = es5510::Alu;
	using MulAcc = es5510::MulAcc;
	using Ram = es5510::Ram;
	using DecodedInstruction = es5510::DecodedInstruction;

	static constexpr auto SrcDstReg = es5510::SrcDstReg;
	static constexpr auto SrcDstDelay = es5510::SrcDstDelay;
	static constexpr auto SrcDstBoth = es5510::SrcDstBoth;
	static constexpr auto RamControlDelay = es5510::RamControlDelay;
	static constexpr auto RamControlTableA = es5510::RamControlTableA;
	static constexpr auto RamControlTableB = es5510::RamControlTableB;
	static constexpr auto RamControlIO = es5510::RamControlIO;
	static constexpr auto RamCycleRead = es5510::RamCycleRead;
	static constexpr auto RamCycleWrite = es5510::RamCycleWrite;
	static constexpr auto RamCycleDumpFifo = es5510::RamCycleDumpFifo;
	static constexpr const auto &kOperandSelect = es5510::kOperandSelect;

	static constexpr uint32_t DRAM_SIZE = es5510::DramWords;
	static constexpr uint32_t DRAM_MASK = es5510::DramMask;

	static constexpr uint8_t FLAG_N = es5510::FlagN;
	static constexpr uint8_t FLAG_C = es5510::FlagC;
	static constexpr uint8_t FLAG_V = es5510::FlagV;
	static constexpr uint8_t FLAG_LT = es5510::FlagLt;
	static constexpr uint8_t FLAG_Z = es5510::FlagZ;
	static constexpr uint8_t FLAG_NOT = es5510::FlagNot;
	static constexpr uint8_t FLAG_MASK = es5510::FlagMask;

	bool m_halt_asserted = true;
	uint8_t m_pc = 0;
	State m_state = State::Halted;

	// The pending MAC was already committed (END path) - don't re-process it.
	bool m_mac_writtenback = true;
	// Halted at END, or never started: nothing in the pipeline, so generated code can run the next pass
	bool m_at_pass_start = true;

	std::array<uint64_t, es5510::ProgramWords> m_instr{};
	std::array<DecodedInstruction, es5510::ProgramWords> m_decoded{}; // of m_instr
	std::unique_ptr<int16_t[]> m_dram; // m_dram_data

	struct JitDispatcher;
	Backend m_backend = Backend::Interpreter;
	Backend m_active_backend = Backend::Interpreter;
	bool m_program_dirty = true; // changed since the dispatcher looked last
	std::unique_ptr<JitDispatcher> m_jit;

	int32_t m_dol_latch = 0;
	int32_t m_dil_latch = 0;
	uint32_t m_dadr_latch = 0;
	int32_t m_gpr_latch = 0;
	uint64_t m_instr_latch = 0;
	uint8_t m_ram_sel = 0;
	uint8_t m_host_control = 0;
	uint8_t m_host_serial = 0;

	Alu m_alu{};
	MulAcc m_mulacc{};
	Ram m_ram{};
	Ram m_ram_p{};
	Ram m_ram_pp{};
	std::function<int32_t(uint32_t)> m_io_read_cb;
	std::function<void(uint32_t, int32_t)> m_io_write_cb;

	int16_t dram_r(int addr) const { return m_dram_data[static_cast<uint32_t>(addr) & DRAM_MASK]; }
	void dram_w(int addr, int16_t data) { m_dram_data[static_cast<uint32_t>(addr) & DRAM_MASK] = data; }

	void write_instruction(uint8_t _address, uint64_t _instruction);
	bool jit_ready();
	bool accurate_multiplier() const;
	void execute_one(bool _accurate_multiplier);
	void execute_one(const DecodedInstruction &_instruction, bool _accurate_multiplier);
	void apply_ram_op(const Ram &_ram, bool _pop_existing_dol = true);

	int32_t read_reg(uint8_t reg) const;
	void write_reg(uint8_t reg, int32_t value);
	void write_to_dol(int32_t value);

	void commit_pending_mac(bool _accurate_multiplier);
	void alu_operation_end(bool _accurate_multiplier);
	int32_t alu_operation(uint8_t op, int32_t a, int32_t b, uint8_t &flags) const;

	static uint8_t set_flag_to(uint8_t flags, uint8_t flag, bool set);
	static bool is_flag_set(uint8_t flags, uint8_t flag);
	static int32_t add24(int32_t a, int32_t b, uint8_t &flags);
	static int32_t sub24(int32_t a, int32_t b, uint8_t &flags);
	static int32_t saturate24(int32_t value, uint8_t &flags, bool negative);
	static int32_t asl24(int32_t value, int shift, uint8_t &flags);
	static int8_t count_low_ones(int32_t x);
	static int64_t sign_extend(int64_t value, int bits);
};
