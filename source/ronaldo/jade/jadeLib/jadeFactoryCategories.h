#pragma once

#include <cstdint>

// Thanks to PythonBlue for the factory patch category table.
// Factory assignments supplied in patchmanagerdb.json; all 256 patch hashes
// verified against Jade's JD-990 v1.05 decoder. These are user-supplied tags,
// not category data from the JD-990 firmware. IDs use the SR-JV/XV category set.
// Source SHA-256: 3a1ae64adf704ac236bd5a672b2233017b8ebc6659cee5784726f105b1f77344

namespace jadeLib
{
	constexpr uint8_t FactoryPatchCategories[][64] =
	{
		// Internal (programs 0..63)
		{
			28, 28, 1, 13, 22, 28, 22, 4, 26, 28, 2, 20, 3, 4, 22, 29,
			26, 28, 27, 20, 10, 29, 23, 4, 24, 29, 14, 16, 12, 26, 18, 26,
			26, 28, 1, 21, 5, 27, 22, 17, 26, 26, 2, 13, 11, 35, 24, 35,
			26, 26, 31, 13, 32, 28, 22, 35, 26, 26, 1, 12, 5, 28, 24, 14,
		},
		// Preset A (programs 0..63)
		{
			28, 29, 30, 28, 29, 28, 28, 29, 1, 1, 2, 2, 2, 2, 2, 2,
			6, 6, 6, 6, 6, 6, 6, 6, 31, 31, 3, 3, 9, 9, 10, 9,
			9, 9, 10, 10, 32, 10, 9, 11, 12, 12, 12, 12, 12, 12, 13, 13,
			13, 13, 13, 13, 13, 13, 13, 13, 5, 5, 5, 27, 4, 4, 32, 5,
		},
		// Preset B (programs 0..63)
		{
			4, 4, 4, 4, 4, 4, 4, 4, 19, 19, 19, 19, 19, 20, 19, 19,
			19, 19, 19, 21, 21, 18, 18, 18, 23, 22, 28, 22, 23, 27, 22, 22,
			14, 14, 14, 14, 30, 30, 30, 30, 28, 28, 29, 2, 27, 27, 6, 29,
			28, 32, 29, 28, 29, 29, 27, 28, 26, 26, 26, 26, 26, 26, 35, 35,
		},
		// Demo (programs 0..63)
		{
			26, 22, 11, 11, 10, 12, 24, 25, 26, 26, 28, 28, 28, 29, 23, 4,
			18, 35, 28, 27, 1, 32, 23, 29, 29, 9, 4, 18, 24, 5, 26, 14,
			30, 28, 30, 23, 22, 12, 8, 26, 26, 13, 14, 18, 29, 19, 4, 17,
			21, 13, 9, 30, 12, 16, 35, 22, 22, 12, 1, 10, 19, 16, 19, 12,
		},
	};
}
