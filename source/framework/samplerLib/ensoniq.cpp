#include "ensoniq.h"

#include <algorithm>
#include <utility>

namespace samplerLib::ensoniq
{
	namespace
	{
		constexpr size_t g_programSize = 530;
		constexpr size_t g_presetSize = 48;

		void splitBank(std::vector<Patch>& _patches, const bool _presets, const uint8_t* _data, const size_t _count)
		{
			const auto size = _presets ? g_presetSize : g_programSize;
			// Banks of 60 have the bytes of two patches, 30 apart, in turns: they go to two RAM chips
			const bool interleaved = _count == 60;
			for (size_t i = 0; i < _count; ++i)
			{
				Patch p;
				p.isPreset = _presets;
				p.data.resize(size);
				for (size_t b = 0; b < size; ++b)
					p.data[b] = interleaved ? _data[i % 30 * size * 2 + b * 2 + i / 30] : _data[i * size + b];
				_patches.push_back(std::move(p));
			}
		}
	}

	std::vector<Patch> readPatches(const EnsoniqFs::Entry& _entry, const Data& _data)
	{
		using Type = EnsoniqFs::Type;
		std::vector<Patch> patches;
		const auto programs = [&](const size_t _count)
		{
			if (_data.size() >= _count * g_programSize)
				splitBank(patches, false, _data.data(), _count);
		};
		const auto presets = [&](const size_t _count)
		{
			if (_data.size() >= _count * g_presetSize)
				splitBank(patches, true, _data.data(), _count);
		};
		switch (_entry.type)
		{
		case Type::VfxOneProgram:		programs(1); break;
		case Type::VfxSixPrograms:		programs(6); break;
		case Type::VfxThirtyPrograms:	programs(30); break;
		case Type::VfxSixtyPrograms:	programs(60); break;
		case Type::VfxOnePreset:		presets(1); break;
		case Type::VfxTenPresets:		presets(10); break;
		case Type::VfxTwentyPresets:	presets(20); break;
		case Type::VfxThirtySequences:
		case Type::VfxSixtySequences:
			{
				const auto stored = _entry.info & 0x30;
				const size_t count = stored == 0x10 ? 30 : stored == 0x20 ? 60 : 0;
				const auto bytes = count * g_programSize;
				const size_t offset = _entry.type == Type::VfxSixtySequences ? 0x2e00 : _data.size() - std::min(bytes, _data.size());
				if (count && offset + bytes <= _data.size())
					splitBank(patches, false, &_data[offset], count);
			}
			break;
		default:
			break;
		}
		return patches;
	}
}
