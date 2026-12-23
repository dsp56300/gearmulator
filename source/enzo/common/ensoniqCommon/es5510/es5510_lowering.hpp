#pragma once

#include "es5510_state.hpp"

#include "esp/espIr.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace es5510
{
	// One pass of a program, PC 0 to END, on es5510::Registers and without the bookkeeping of the halt. Nothing
	// if the program has no END, or uses I/O space while the device listens to it (_ioCallbacks): generated
	// code does not call out.
	// _reuseWindow: a register value read or written this many instructions ago is still taken from the host
	// register that holds it, an older one is read from memory again.
	std::optional<espJit::Program> lower(const std::array<uint64_t, ProgramWords> &_program, bool _ioCallbacks, uint32_t _reuseWindow);
} // namespace es5510
