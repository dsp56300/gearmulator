#pragma once

#include <cstdint>

namespace espJit
{
	// A range of the external memory that is an array of the host, one 32-bit word per address.
	struct MemoryWindow
	{
		uint32_t base = 0;
		uint32_t words = 0;
		int32_t *data = nullptr;
		bool writable = true;

		bool operator==(const MemoryWindow &) const = default;
	};
} // namespace espJit
