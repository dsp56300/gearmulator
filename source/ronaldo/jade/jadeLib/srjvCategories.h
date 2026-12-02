#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace jadeLib::srjv
{
	struct CardInfo;
	using PatchCategories = std::map<std::string, uint8_t>;

	PatchCategories readPatchCategories(const std::vector<uint8_t>& _logical, const CardInfo& _info);
	uint8_t patchCategory(const PatchCategories& _categories, std::string_view _name);
	const char* categoryName(uint8_t _category);
}
