#include "laneRom.h"

#include <algorithm>

#include "baseLib/filesystem.h"
#include "synthLib/romLoader.h"

namespace candyVerbLib::laneRom
{
	namespace
	{
		struct File
		{
			std::string path;
			std::vector<uint8_t> data;
			baseLib::MD5 hash;
		};

		std::vector<File> read(const std::vector<std::string>& _paths)
		{
			std::vector<File> files;
			for (const auto& path : _paths)
			{
				File file{path, {}, {}};
				if (!baseLib::filesystem::readFile(file.data, path) ||
					(file.data.size() != Size && file.data.size() != LaneSize))
					continue;
				file.hash = baseLib::MD5(file.data);
				files.push_back(std::move(file));
			}
			return files;
		}

		const File* withHash(const std::vector<File>& _files, const baseLib::MD5& _hash)
		{
			for (const auto& file : _files)
			{
				if (file.hash == _hash)
					return &file;
			}
			return nullptr;
		}

		Found combine(const File& _a, const File& _b)
		{
			return {interleave(_a.data, _b.data), baseLib::filesystem::getFilenameWithoutPath(_a.path)};
		}
	} // namespace

	Image interleave(const std::span<const uint8_t> _even, const std::span<const uint8_t> _odd)
	{
		Image image{};
		for (size_t i = 0; i < LaneSize && i < _even.size() && i < _odd.size(); ++i)
		{
			image[2 * i] = _even[i];
			image[2 * i + 1] = _odd[i];
		}
		return image;
	}

	std::optional<Found> find(const std::vector<std::string>& _files, const std::span<const Known> _known)
	{
		const auto files = read(_files);
		for (const auto& known : _known)
		{
			if (const auto* combined = withHash(files, known.combined))
			{
				Found found{{}, baseLib::filesystem::getFilenameWithoutPath(combined->path)};
				std::copy(combined->data.begin(), combined->data.end(), found.data.begin());
				return found;
			}
			const auto* a = withHash(files, known.laneA);
			const auto* b = withHash(files, known.laneB);
			if (a && b)
				return combine(*a, *b);
		}
		return std::nullopt;
	}

	std::optional<Found> find(const std::span<const Known> _known)
	{
		return find(synthLib::RomLoader::findFiles({}, LaneSize, Size), _known);
	}

	std::optional<Found> loadLane(const std::string& _path, const std::span<const Known> _known)
	{
		const auto lane = read({_path});
		if (lane.empty() || lane.front().data.size() != LaneSize)
			return std::nullopt;
		const auto dir = _path.find_first_of("/\\") == std::string::npos ? std::string(".")
																			: baseLib::filesystem::getPath(_path);
		for (const auto& known : _known)
		{
			const bool isA = lane.front().hash == known.laneA;
			if (!isA && lane.front().hash != known.laneB)
				continue;
			const auto others = read(synthLib::RomLoader::findFiles(dir, {}, LaneSize, LaneSize));
			const auto* other = withHash(others, isA ? known.laneB : known.laneA);
			if (!other)
				return std::nullopt;
			return isA ? combine(lane.front(), *other) : combine(*other, lane.front());
		}
		return std::nullopt;
	}
} // namespace candyVerbLib::laneRom
