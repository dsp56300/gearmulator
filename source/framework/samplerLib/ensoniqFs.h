#pragma once

#include "types.h"

#include <cstddef>
#include <optional>

namespace samplerLib
{
	// The file system of the floppies of the VFX-SD and SD-1.
	//
	// 512 byte blocks, big endian:
	//   1     ID block: "ID" at 38
	//   2     OS block: free blocks at 0, "OS" at 28
	//   3-4   root directory, 39 entries of 26 bytes
	//   5...  FAT, 170 24 bit entries per block: 0 free, 1 last of its file, 2 bad
	// Some floppy dumps lack the first block, which shifts everything by one.
	class EnsoniqFs
	{
	public:
		static constexpr uint32_t BlockSize = 512;
		static constexpr uint32_t RootBlock = 3;
		static constexpr uint32_t FatBlock = 5;
		static constexpr uint32_t FatEntriesPerBlock = 170;
		static constexpr uint32_t EntrySize = 26;
		static constexpr uint32_t EntryCount = 39;

		enum class Type : uint8_t
		{
			Unused = 0x00,
			Directory = 0x02,
			VfxOneProgram = 0x0a,
			VfxSixPrograms = 0x0b,
			VfxThirtyPrograms = 0x0c,
			VfxSixtyPrograms = 0x0d,
			VfxOnePreset = 0x0e,
			VfxTenPresets = 0x0f,
			VfxTwentyPresets = 0x10,
			VfxThirtySequences = 0x12,
			VfxSixtySequences = 0x13,
			VfxSystemExclusive = 0x14,
		};

		struct Entry
		{
			uint8_t info = 0;
			Type type = Type::Unused;
			uint16_t sizeBlocks = 0;
			uint32_t firstBlock = 0;
			uint32_t sizeBytes = 0;
		};

		// Of the raw sectors of a disk
		static std::optional<EnsoniqFs> open(Data _image);

		uint32_t blockCount() const { return static_cast<uint32_t>(m_image.size() / BlockSize); }

		// All used entries of a directory. An unreadable directory has none.
		std::vector<Entry> directory(uint32_t _firstBlock = RootBlock) const;

		// The contents of a file, following the FAT; cut to the byte size where there is one.
		std::optional<Data> read(const Entry& _entry) const;

	private:
		// nullptr if it is not on the disk
		const uint8_t* block(uint32_t _block) const;

		Data m_image;
		uint32_t m_missingBlocks = 0;
	};
}
