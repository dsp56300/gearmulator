#pragma once

#include "espIr.hpp"

#include "jitHost.h"

#include <cstdint>
#include <memory>

namespace espJit
{
	// How many instructions a register value stays in a host register after its last use. An older one is read
	// from memory again, which is cheaper than what the register allocator does with too many values.
	extern const uint32_t g_reuseWindow;

	// The code generator of this host (custom_chips/jitHost.h): espJit_arm64.cpp, espJit_x64.cpp, or none.
	// The lowerings have dealt with the chips, so all there is to a back end is one case per operation.
	class Code
	{
	public:
		static constexpr chips::JitCompile Compile = CHIPS_JIT_ASMJIT ? chips::JitCompile::Worker : chips::JitCompile::None;
		static constexpr bool Available = Compile != chips::JitCompile::None;

		Code();
		~Code();

		Code(const Code &) = delete;
		Code &operator=(const Code &) = delete;

		// Replaces the code. Can run on a worker while the audio thread runs the interpreter.
		bool compile(const Program &_program);

		// Runs blocks from _block on until one leads to Return or is longer than what is left of the budget.
		// Returns what is left.
		uint32_t run(void *_registers, const uint32_t _block, const uint32_t _budget) const { return m_entry(_registers, _block, _budget); }

	private:
		using Entry = uint32_t (*)(void *, uint32_t, uint32_t);
		struct Impl;

		std::unique_ptr<Impl> m_impl;
		Entry m_entry = nullptr;
	};
} // namespace espJit
