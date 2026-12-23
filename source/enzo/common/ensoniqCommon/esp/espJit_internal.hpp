#pragma once

#include "espJit.hpp"

#if CHIPS_JIT_ASMJIT
#include <asmjit/core.h>

namespace espJit
{
	// Emits the function uint32_t(void *registers, uint32_t block, uint32_t budget).
	bool emit(asmjit::CodeHolder &_code, const Program &_program, const asmjit::CpuFeatures &_features);

	inline bool contains(const Program &_program, const std::initializer_list<Op> _ops)
	{
		for (const Block &block : _program.blocks)
			for (const Node &node : block.nodes)
				if (node.live && std::find(_ops.begin(), _ops.end(), node.op) != _ops.end())
					return true;
		return false;
	}

	// Comparisons that only decide one Select or the end of the block are done there, straight into the flags.
	inline std::vector<bool> fusedComparisons(const Block &_block)
	{
		std::vector<bool> result(_block.nodes.size());
		auto fuse = [&](const NodeId _condition) {
			const Node &node = _block.nodes[_condition];
			if (node.uses == 1 && (node.op == Op::LessU || node.op == Op::LessS || node.op == Op::IsZero || node.op == Op::IsNotZero))
				result[_condition] = true;
		};
		for (const Node &node : _block.nodes)
			if (node.live && (node.op == Op::Select || node.op == Op::SelectX))
				fuse(node.a);
		if (_block.condition != NoNode)
			fuse(_block.condition);
		return result;
	}

	// The window is all of the memory: no address is outside of it.
	inline bool coversAll(const MemoryWindow &_window, const uint32_t _addressMask) { return _window.base == 0 && _window.words > _addressMask; }
} // namespace espJit
#endif
