#include "rom.h"
#include "laneRom.h"
#include "baseLib/filesystem.h"
#include "synthLib/romLoader.h"
#include <algorithm>
#include <stdexcept>

namespace candyVerbLib
{
	namespace
	{
		// 29 records in the battery-RAM layout (c27a); 1ef6 copies them over memories 1-29.
		constexpr size_t FactoryMemories = 0x49bc;

		// Memories 30-99 as the unit left the factory: written into battery RAM there, not in the ROM. From Roland's
		// "Example Settings" chart, each value the first raw one the firmware displays as the chart quotes, blanks 0,
		// as in the ROM records.
		// APR order: reverb selection, output level, Q, frequency, low, middle, high, chorus feedback, rate, depth,
		// algorithm, pre-delay, reverb time, HF damp.
		using Record = std::array<uint8_t, sysex::ParameterCount>;
		constexpr std::array<Record, sysex::MemoryCount - sysex::FactoryMemoryCount> chartMemories{{
			{{  5,  60,   7, 104, 123, 133, 174,   0,   0,   0,   3,  70,  95,  76}}, // 30 Concert Hall #1
			{{  7,  60,   7, 104, 123, 133, 174,   0,   0,   0,   3,  37,  95,  76}}, // 31 Concert Hall #2
			{{ 10,  60,   7, 104, 123, 133, 174,   0,   0,   0,   3,  71, 124, 119}}, // 32 Long Hall
			{{ 10,  60,   7, 104, 123, 133, 174,   0,   0,   0,   3,  71, 191, 211}}, // 33 Almost Infinite
			{{  4,  60,   7, 104, 123, 133, 174,   0,   0,   0,   3,  86,  49,  76}}, // 34 Auditorium
			{{  3,  60,   2,   0,  92, 113, 153,   0,   0,   0,   3,  92,  89,  71}}, // 35 Plate #2
			{{  5,  60,   2,  43, 103,  92, 113,   0,   0,  81,  31, 190, 103,  71}}, // 36 Predelay Long Hall
			{{  2,  60,   2,   0, 123, 133, 153,   0,   0,   0, 143,   0,  66, 143}}, // 37 Small Panning Room
			{{  0,  60,   2,   0, 184, 133, 153,   0,   0,   0, 143,   0,  46, 170}}, // 38 Small #1 Bright Room
			{{ 18,  60,  10,  66, 103, 103, 113,   0,   0,   0,   3,   0,  39,   0}}, // 39 Large #1 Bright Room
			{{ 16,  60,  10,  66, 103, 103, 113,   0,   0,   0,   3,   0,  11,   0}}, // 40 Tiled Room
			{{  6,  60,  10,  66,  82,  92, 113,   0,   0,   0,   3,   0,  39,   0}}, // 41 Bright Dome
			{{  4,  60,  10,  66,  82,  92, 113,   0,   0,   0,   3,   0,  15,  76}}, // 42 Kitchen #1
			{{  6,  60,   2,   0, 113, 123, 123,   0,   0,   0,   3,   0,   7,  76}}, // 43 Kitchen #2
			{{  1,  60,   2,  61, 123, 143, 123,   0,   0,   0, 143,   0, 255, 103}}, // 44 Pan Gate #1
			{{  0,  60,   2,  81, 113, 143, 103,   0,   0,   0, 143,   0, 255, 122}}, // 45 Long Gate
			{{  1,  60,   2,  61, 113, 143, 123,   0,   0,   0, 143,  84, 255, 156}}, // 46 Pan Gate #2
			{{  0,  60,   2,  35, 113, 133, 103,   0,   0,   0, 254,  41, 255,  78}}, // 47 Dense Gate #1
			{{  0,  60,   2,  61, 113, 143, 143,   0,  79, 255, 171,  41, 255,  50}}, // 48 Modulated Gate
			{{  2,  60,   2,  61, 113, 143, 143,   0,  79, 255, 171,  41, 255, 102}}, // 49 Modulated Pan Gate
			{{  0,  60,   2,  41, 133, 153, 143,   0,   0,   0, 143,  41,  70, 160}}, // 50 Non linear Rm
			{{  2,  60,   2,   0, 123, 123, 123,   0,   0,   0, 227,  59,  28,   0}}, // 51 Pan Slaps #1
			{{  2,  60,   2,   0, 123, 123, 123,   0,   0,   0, 227, 154,   1,   0}}, // 52 Panning Delay #1
			{{  1,  67,   2,   0, 123, 123, 123,   0,   0,   0, 227,  99,  48,  95}}, // 53 Echo #1
			{{  2,  60,   2,   0, 123, 123, 123,   0,   0,   0, 227,  82, 205, 254}}, // 54 Stereo Filtered Delay
			{{  1,  39,   2,  59, 143, 245, 153,   0,   0,   0, 227,  40,   0,   0}}, // 55 EQ'd Slap
			{{  1,  60,   2,   0, 123, 123, 123,   0,   0,   0, 227, 255,  84,  47}}, // 56 1 Second Pan Echo
			{{  0,  60,   2,   0, 103, 103, 174,   0,  54,  88,   0,   0,   0,   0}}, // 57 Chorus 2
			{{  0,  74,   2,  47, 103, 235, 113,   0, 255, 145,   0,   0,   0,   0}}, // 58 Tremolo Leslie
			{{  0,  84,   2,  69,  11, 174, 123,   0,   0, 161,   0,   0,   0,   0}}, // 59 Harmonized Honky Tonk
			{{  0,  60,  12,  66, 103, 113, 113,  64, 178, 130,   0,   0,   0,   0}}, // 60 Chorus 3
			{{  0,  60,   2,   0, 103, 103, 153, 118,   0,  40,   0,   0,   0,   0}}, // 61 Flange #2
			{{  2,  60,   2,   0, 103, 103, 153, 118,   0,  40, 227,  47,   0,  76}}, // 62 Flange + Double
			{{  2,  60,   2,   0, 103, 103, 153,   0, 116, 115, 227,  41,   0,  76}}, // 63 Chorus + Double #1
			{{  4,  60,   2,   0, 133, 133, 123, 182,   0,   0,  59,   0,  11,   6}}, // 64 Flange Small Room 1
			{{  4,  60,   2,   0, 133, 133, 153,   0, 104, 114,  87,  50, 100,   6}}, // 65 Chorus + Long Hall 1
			{{  7,  69,   2,   0, 133, 133, 164,   0,  74, 142, 115,  52,  89,   6}}, // 66 Chorused Long Hall
			{{ 14,  60,   2,  56, 103,   0, 103,   0, 255, 145,  59,   0,  39,  76}}, // 67 Tremolo Room
			{{ 19,  60,  13,  64,  82,  92,  92, 210,  70,  33,  87,  37,  95,  76}}, // 68 Flange + Big Room
			{{  6,  60,   2,   0, 103, 164, 153,   0,  70, 105,  87, 103,  85,  44}}, // 69 Chorus + Long Hall 2
			{{ 21,  60,   2,   0, 103, 164, 153,   0,  70, 105,  59,  79,  83,  22}}, // 70 Harmonized Large Room
			{{  2,  88,   2,   0, 103, 164, 153,   0,  70, 105, 199,   0,  78, 115}}, // 71 Chorused Pan Gate
			{{  2,  68,   2,   0, 103, 123, 153, 107,  21,  48, 199,   0, 255, 126}}, // 72 Flanged Pan Gate
			{{  1,  60,   2,   0, 123, 123, 123, 218,  48, 255, 199,   0,   0, 204}}, // 73 Regeneration Reverse Pan
			{{  1,  65,   9,  65, 103,  82,  92, 194,  41,  42, 199,   0, 255, 220}}, // 74 Flanged Non Linear Pan
			{{  0,  51,   2,  20, 113, 133,  92,   0,  70, 101, 199,   0, 242, 122}}, // 75 Chorused Gate
			{{  2,  60,   2,   0, 123, 133, 153,   0,  60,  95, 199,   0,  66, 143}}, // 76 Chorused #1 Non linear room
			{{  0,  60,   2,  41, 133, 153, 153,   0,   0,  86, 199,  41,  70, 160}}, // 77 Chorused #2 Non linear room
			{{  0,  60,  15,  75, 133, 113, 113,   0,   0,   0, 254,   0,   0, 255}}, // 78 Reverse Bounce 1
			{{  1,  60,  15,  75, 133, 113, 113,   0,   0,   0, 254,   0, 255, 255}}, // 79 Panning Bounce Gate
			{{  0,  60,  15,  75, 133, 113, 113,   0,   0,   0, 254,   0,   0, 125}}, // 80 Reverse Bounce 2
			{{  0,  60,   2,   0, 184, 133, 123,   0,   0,   0, 143,   0,   0, 255}}, // 81 Inverse Room 1
			{{  0,  60,   2,   0, 184, 133, 153,   0,   0,   0, 143,   0,   0, 157}}, // 82 Inverse Room 2
			{{  1,  69,   2,  48, 143, 245, 153,   0,   0,   0, 143,   0,   0, 126}}, // 83 Panning Inverse Room 1
			{{  1,  60,   2,   0, 103, 133, 153,   0,   0,   0, 143, 157,   0, 142}}, // 84 Panning Inverse Room 2
			{{  2,   9,  12,  69, 103, 103, 103,   0,  60, 123, 227,  98,  28,   0}}, // 85 Chorus & Panning Delay 1
			{{  2,  60,  12,  66, 123, 113, 103,   0,   0, 105, 227,  59,  28,   0}}, // 86 Chorus & Stereo Slaps
			{{  1,  67,   2,   0, 123, 123, 123,   0, 255, 125, 227,  30,  48,  47}}, // 87 Vibrato & Echo
			{{  1,  67,   2,   0, 123, 123, 123,   0,  21,  78, 227,  94,  71,  95}}, // 88 Slow Chorus Echo
			{{  2,  60,  10,  66, 123, 113, 113,  63,  41, 111, 227, 255,  84,   0}}, // 89 Thick Chorus & 1 sec Pan Echoes
			{{  1,  60,  10,  66, 123, 113, 113, 146,   0,  42, 227, 255,  84,  47}}, // 90 Flanging & 2 sec Echo
			{{  2,  60,  10,  66, 123, 113, 113,   0,  54, 100, 227, 125,  40,   0}}, // 91 Chorus & 120 BPM Pan Echo
			{{  2,  60,   2,   0, 123, 123, 123,   0,  70,   0, 227,  16,  15,   0}}, // 92 Metallic Tank #1
			{{  2,  60,   2,   0, 123, 123, 123, 211,   0,  37, 227,  20, 180,   0}}, // 93 Metallic Tank #2
			{{  1,  60,   4,  57, 123,  82,  82,   0,   0,   0,   3,   0,  67,   0}}, // 94 Special Room #2
			{{  0,  60,   4,  41, 123,  92, 164,   0,   0,   0,   3,   0, 158,  17}}, // 95 Special #1
			{{  0,  60,   4,  41, 123,  92, 164,   0,   0,   0,   3,  99, 160, 144}}, // 96 Phased Long room
			{{  0,  60,   5,  36,  92,  82, 143,   0, 130, 144, 115, 106, 160, 144}}, // 97 Delay Flanged & Phased long room
			{{  0,  60,   5,  36,  92,  82, 153,   0, 255, 138,  31,  36,  35,   0}}, // 98 Modulated Phased room
			{{  0,  60,   2,   0, 123, 123, 123,   0,   0,   0, 227,   0,   0,   0}}, // 99 Test Parametar
		}};

		constexpr laneRom::Known Stock16{baseLib::MD5("27906a3f2f78fbb648670ca76db0f25c"),
			baseLib::MD5("e6329bc90ccb9e411b069b3ac2d368da"), baseLib::MD5("39a7fc1a7d02360a6d81fee69bc802d1")};
		constexpr std::array<laneRom::Known, 1> Known{Stock16};
	}

	Rom::Rom(const std::string& _path)
	{
		std::optional<laneRom::Found> lanes;
		std::string combined = _path;
		if (baseLib::filesystem::isDirectory(_path))
		{
			const auto dir = baseLib::filesystem::validatePath(_path);
			combined = dir + "dep5_combined_1.6.bin";
			if (!baseLib::filesystem::exists(combined))
			{
				lanes = laneRom::find(synthLib::RomLoader::findFiles(dir, {}, LaneSize, Size), Known);
				if (!lanes)
					throw std::runtime_error("No DEP-5 firmware 1.6 in " + dir);
			}
		}
		else if (baseLib::filesystem::getFileSize(_path) == LaneSize)
		{
			lanes = laneRom::loadLane(_path, Known);
			if (!lanes)
				throw std::runtime_error("Not a DEP-5 1.6 EPROM with its other lane next to it: " + _path);
		}
		if (lanes)
		{
			m_data = lanes->data;
			return;
		}
		std::vector<uint8_t> bytes; // any 32 KiB image, a debug ROM for one
		if (baseLib::filesystem::getFileSize(combined) != Size || !baseLib::filesystem::readFile(bytes, combined) ||
			bytes.size() != Size)
			throw std::runtime_error("DEP-5 firmware must be a 32 KiB combined ROM or a 16 KiB lane: " + combined);
		std::copy(bytes.begin(), bytes.end(), m_data.begin());
	}

	Rom::Rom(const std::span<const uint8_t> _data)
	{
		if (_data.size() != Size)
			throw std::runtime_error("DEP-5 firmware must be a 32768-byte combined ROM");
		std::copy(_data.begin(), _data.end(), m_data.begin());
	}

	std::optional<sysex::Parameters> Rom::factoryMemory(const size_t _memory) const
	{
		if (_memory >= sysex::MemoryCount)
			return std::nullopt;
		if (_memory >= sysex::FactoryMemoryCount)
			return sysex::Parameters{chartMemories[_memory - sysex::FactoryMemoryCount]};
		const auto* record = m_data.data() + FactoryMemories + _memory * sysex::ParameterCount;
		sysex::Parameters result;
		for (const auto& field : sysex::parameters())
			result.values[size_t(field.id)] = record[field.ramOffset];
		return result;
	}

	std::optional<Rom::Found> Rom::find()
	{
		const auto found = laneRom::find(Known);
		if (!found)
			return std::nullopt;
		return Found{{found->data.begin(), found->data.end()}, found->name};
	}
} // namespace candyVerbLib
