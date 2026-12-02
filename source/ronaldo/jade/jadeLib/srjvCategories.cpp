#include "srjvCategories.h"

#include "srjvCard.h"
#include "srjvCategoryTables.h"

#include <cstring>
#include <iterator>

namespace jadeLib::srjv
{
	namespace
	{
		std::string normalizedName(std::string_view _name)
		{
			while (!_name.empty() && _name.front() == ' ')
				_name.remove_prefix(1);
			while (!_name.empty() && _name.back() == ' ')
				_name.remove_suffix(1);
			std::string result(_name);
			for (auto& c : result)
				if (c >= 'a' && c <= 'z')
					c -= 'a' - 'A';
			return result;
		}
	}

	PatchCategories readPatchCategories(const std::vector<uint8_t>& _logical, const CardInfo& _info)
	{
		PatchCategories result;
		const bool jv1080 = _info.jv1080PatchCount != 0;
		const uint32_t count = jv1080 ? _info.jv1080PatchCount : _info.jv80PatchCount;
		const size_t offset = jv1080 ? _info.jv1080PatchTable : _info.jv80PatchTable;
		const size_t stride = jv1080 ? 401 : 362;
		if (!count || _logical.size() < 0x100 || offset > _logical.size() ||
			count > (_logical.size() - offset) / stride)
			return result;

		const uint8_t* fallback = nullptr;
		for (const auto& board : categoryTables::Boards)
		{
			if (board.model == (jv1080 ? 5 : 2) && board.count == count &&
				std::memcmp(_logical.data() + 0x20, board.code, 3) == 0)
			{
				fallback = board.categories;
				break;
			}
		}
		if (!jv1080 && !fallback)
			return result;

		for (uint32_t i = 0; i < count; ++i)
		{
			const uint8_t* record = _logical.data() + offset + i * stride;
			std::string name;
			for (uint32_t c = 0; c < 12; ++c)
			{
				const uint32_t bit = c * 7;
				const auto value = jv1080 ?
					((record[bit / 8] | (record[bit / 8 + 1] << 8)) >> (bit % 8)) & 0x7f : record[c];
				if (value < 0x20 || value >= 0x7f)
					break;
				name += static_cast<char>(value);
			}
			if (name.size() != 12)
				continue;

			// JV-1080 record: category is the seven-bit field at stream bit 373.
			uint8_t category = jv1080 ? ((record[46] | (record[47] << 8)) >> 5) & 0x7f : 0;
			if (!category && fallback)
				category = fallback[i];
			if (category >= std::size(categoryTables::Names))
				category = 0;

			const auto key = normalizedName(name);
			if (key.empty())
				continue;
			const auto [it, inserted] = result.emplace(key, category);
			// Repeated names are usable only when every record agrees.
			if (!inserted && it->second != category)
				it->second = 0;
		}
		return result;
	}

	uint8_t patchCategory(const PatchCategories& _categories, const std::string_view _name)
	{
		const auto it = _categories.find(normalizedName(_name));
		return it == _categories.end() ? 0 : it->second;
	}

	const char* categoryName(const uint8_t _category)
	{
		return _category && _category < std::size(categoryTables::Names) ? categoryTables::Names[_category] : "";
	}
}
