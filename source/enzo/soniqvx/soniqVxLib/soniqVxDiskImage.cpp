#include "soniqVxDiskImage.h"

#include "ensoniqCommon/floppy_image.hpp"
#include "samplerLib/ensoniq.h"
#include "samplerLib/ensoniqFs.h"
#include "synthLib/midiToSysex.h"
#include "soniqVxSysex.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace soniqVxLib::disk
{
	namespace
	{
		using samplerLib::EnsoniqFs;
		using FileType = EnsoniqFs::Type;

		constexpr size_t g_blockSize = EnsoniqFs::BlockSize;
		constexpr uint32_t g_blockCount = 1600;

		class Parser
		{
		public:
			explicit Parser(std::vector<synthLib::SysexBuffer> &results) :
				m_results(results), m_seen(results.begin(), results.end())
			{
			}

			ExtractResult parse(const synthLib::SysexBuffer &imageData)
			{
				const bool looksLikeImage = imageData.size() == g_blockSize * g_blockCount ||
					(imageData.size() >= g_blockSize && imageData[0] == 0x0d && imageData[1] == 0x0a);

				std::string error;
				ensoniq::FloppyImage image;
				if (!image.load(std::vector<uint8_t>(imageData.begin(), imageData.end()), error))
					return looksLikeImage ? ExtractResult::Invalid : ExtractResult::NotRecognized;

				const auto fs = EnsoniqFs::open(image.data());
				if (!fs)
					return ExtractResult::NotRecognized;
				if (fs->blockCount() != g_blockCount)
					return ExtractResult::Invalid;

				// These machines keep their files in subdirectories only
				std::map<uint32_t, std::vector<EnsoniqFs::Entry>> directories;
				for (const auto &entry : fs->directory())
				{
					if (entry.type == FileType::Directory)
						directories.emplace(entry.firstBlock, fs->directory(entry.firstBlock));
				}
				if (directories.empty())
					return ExtractResult::Invalid;

				const auto isProgramFile = [](const EnsoniqFs::Entry &e)
				{
					return e.type >= FileType::VfxOneProgram && e.type <= FileType::VfxSixtyPrograms;
				};
				const auto isPresetFile = [](const EnsoniqFs::Entry &e)
				{
					return e.type >= FileType::VfxOnePreset && e.type <= FileType::VfxTwentyPresets;
				};
				const auto hasEmbeddedPrograms = [](const EnsoniqFs::Entry &e)
				{
					const auto stored = e.info & 0x30;
					return (e.type == FileType::VfxThirtySequences || e.type == FileType::VfxSixtySequences) &&
						(stored == 0x10 || stored == 0x20);
				};

				const auto append = [&](const auto &wanted, const auto &add)
				{
					for (const auto &[block, entries] : directories)
					{
						for (const auto &entry : entries)
						{
							if (!wanted(entry))
								continue;
							const auto data = fs->read(entry);
							if (!data || data->size() != entry.sizeBytes || !add(entry, *data))
								return false;
						}
					}
					return true;
				};
				const auto addPatches = [this](const EnsoniqFs::Entry &entry, const std::vector<uint8_t> &data)
				{
					const auto patches = samplerLib::ensoniq::readPatches(entry, data);
					for (const auto &patch : patches)
					{
						appendUnique(patch.isPreset ? sysex::encodePresetDump(patch.data)
							: sysex::encodeProgramDump(patch.data));
					}
					return !patches.empty();
				};
				const auto addSysex = [this](const EnsoniqFs::Entry &, const std::vector<uint8_t> &data)
				{
					appendSystemExclusiveFile(data);
					return true;
				};
				const auto isSysex = [](const EnsoniqFs::Entry &e) { return e.type == FileType::VfxSystemExclusive; };

				if (!append(isProgramFile, addPatches) || !append(isPresetFile, addPatches) ||
					!append(hasEmbeddedPrograms, addPatches) || !append(isSysex, addSysex))
					return ExtractResult::Invalid;
				return ExtractResult::Success;
			}

		private:
			void appendSystemExclusiveFile(const std::vector<uint8_t> &data)
			{
				std::vector<synthLib::SysexBuffer> messages;
				const synthLib::SysexBuffer sysexData(data.begin(), data.end());
				synthLib::MidiToSysex::extractSysexFromData(messages, sysexData);
				for (const auto &message : messages)
				{
					std::vector<synthLib::SysexBuffer> split;
					if (soniqVxLib::sysex::splitBulkDump(split, message))
					{
						for (auto &single : split)
							appendUnique(std::move(single));
					}
					else if (soniqVxLib::sysex::isFrame(message))
					{
						appendUnique(message);
					}
				}
			}

			void appendUnique(synthLib::SysexBuffer sysex)
			{
				if (sysex.empty() || !m_seen.insert(sysex).second)
					return;
				m_results.emplace_back(std::move(sysex));
			}

			std::vector<synthLib::SysexBuffer> &m_results;
			std::set<synthLib::SysexBuffer> m_seen;
		};
	} // namespace

	ExtractResult extractPatchSysex(std::vector<synthLib::SysexBuffer> &results, const synthLib::SysexBuffer &imageData)
	{
		Parser parser(results);
		return parser.parse(imageData);
	}
} // namespace soniqVxLib::disk
