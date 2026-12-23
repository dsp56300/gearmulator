#include "ensoniqFs.h"

#include <set>
#include <utility>

namespace samplerLib
{
	std::optional<EnsoniqFs> EnsoniqFs::open(Data _image)
	{
		if (_image.size() < BlockSize * 8)
			return {};

		EnsoniqFs fs;
		fs.m_image = std::move(_image);
		for (fs.m_missingBlocks = 0; fs.m_missingBlocks <= 1; ++fs.m_missingBlocks)
		{
			const auto* id = fs.block(1);
			const auto* os = fs.block(2);
			if (id[38] == 'I' && id[39] == 'D' && os[28] == 'O' && os[29] == 'S')
				return fs;
		}
		return {};
	}

	const uint8_t* EnsoniqFs::block(const uint32_t _block) const
	{
		if (_block < m_missingBlocks || _block - m_missingBlocks >= blockCount())
			return nullptr;
		return m_image.data() + static_cast<size_t>(_block - m_missingBlocks) * BlockSize;
	}

	std::vector<EnsoniqFs::Entry> EnsoniqFs::directory(const uint32_t _firstBlock) const
	{
		const auto* data = block(_firstBlock);
		if (!data || !block(_firstBlock + 1))
			return {};

		std::vector<Entry> entries;
		for (uint32_t i = 0; i < EntryCount; ++i)
		{
			const auto* p = data + i * EntrySize;
			if (!p[1])
				continue;
			Entry e;
			e.info = p[0];
			e.type = static_cast<Type>(p[1]);
			e.sizeBlocks = be16(p + 14);
			e.firstBlock = be32(p + 18);
			e.sizeBytes = be24(p + 23);
			entries.push_back(e);
		}
		return entries;
	}

	std::optional<Data> EnsoniqFs::read(const Entry& _entry) const
	{
		if (!_entry.sizeBlocks)
			return {};

		Data data;
		data.reserve(static_cast<size_t>(_entry.sizeBlocks) * BlockSize);
		std::set<uint32_t> visited;
		auto current = _entry.firstBlock;
		for (uint32_t i = 0; i < _entry.sizeBlocks; ++i)
		{
			// A loop in the chain would otherwise be read over and over.
			if (current < RootBlock || !visited.insert(current).second)
				return {};
			const auto* b = block(current);
			const auto* fat = block(FatBlock + current / FatEntriesPerBlock);
			if (!b || !fat)
				return {};
			data.insert(data.end(), b, b + BlockSize);
			current = be24(fat + current % FatEntriesPerBlock * 3);
		}
		if (_entry.sizeBytes && _entry.sizeBytes <= data.size())
			data.resize(_entry.sizeBytes);
		return data;
	}
}
