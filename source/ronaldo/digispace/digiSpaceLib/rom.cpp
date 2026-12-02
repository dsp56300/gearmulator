#include "rom.h"
#include "candyVerbLib/laneRom.h"
#include "baseLib/filesystem.h"
#include "synthLib/romLoader.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace digiSpaceLib
{
	namespace
	{
		constexpr std::array<candyVerbLib::laneRom::Known, 1> Known{{
			{baseLib::MD5("cb0ae9be386bb2925ce9f031f640b13d"), baseLib::MD5("c5a7b2161558ef800c1cb69fbee37dd6"),
			 baseLib::MD5("2b94e58769bd45cf3564182faaf98f13")}, // 1.0.0
		}};
	} // namespace

	Rom::Rom(const std::string& _path)
	{
		std::optional<candyVerbLib::laneRom::Found> lanes;
		std::string combined = _path;
		if (baseLib::filesystem::isDirectory(_path))
		{
			const auto dir = baseLib::filesystem::validatePath(_path);
			combined = dir + "re3_combined_1.0.0.bin";
			if (!baseLib::filesystem::exists(combined))
			{
				lanes = candyVerbLib::laneRom::find(synthLib::RomLoader::findFiles(dir, {}, LaneSize, Size), Known);
				if (!lanes)
					throw std::runtime_error("No RE-3 firmware in " + dir);
			}
		}
		else if (baseLib::filesystem::getFileSize(_path) == LaneSize)
		{
			lanes = candyVerbLib::laneRom::loadLane(_path, Known);
			if (!lanes)
				throw std::runtime_error("Not an RE-3 EPROM with its other lane next to it: " + _path);
		}
		if (lanes)
		{
			m_data = lanes->data;
			return;
		}
		std::vector<uint8_t> bytes;
		if (baseLib::filesystem::getFileSize(combined) != Size || !baseLib::filesystem::readFile(bytes, combined) ||
			bytes.size() != Size)
			throw std::runtime_error("RE-3 firmware must be a 32 KiB image or a 16 KiB lane: " + combined);
		std::copy(bytes.begin(), bytes.end(), m_data.begin());
	}

	Rom::Rom(const std::span<const uint8_t> _data)
	{
		if (_data.size() != Size)
			throw std::runtime_error("RE-3 firmware must be a 32768-byte image");
		std::copy(_data.begin(), _data.end(), m_data.begin());
	}

	bool Rom::isDigiSpace() const
	{
		static constexpr char banner[] = "< RE-3 >";
		return std::search(m_data.begin(), m_data.end(), banner, banner + sizeof(banner) - 1) != m_data.end();
	}

	std::optional<Patch> Rom::factoryMemory(const size_t _index) const
	{
		if (_index >= FactoryMemoryCount || !isDigiSpace())
			return std::nullopt;
		// Factory reset copies these 25 records to c002, 44 bytes each. They contain
		// DSP coefficients/taps rather than panel positions: find the ADC reading that
		// produces the nearest one.
		const auto word = [&](unsigned _word)
		{
			const auto address = 0xcc4 + _index * 44 + _word * 2;
			return uint16_t(m_data[address] | (m_data[address + 1] << 8));
		};
		const auto nearest = [](double _target, const auto& _value)
		{
			int best = 0;
			double error = std::numeric_limits<double>::max();
			for (int i = 0; i <= KnobMax; ++i)
			{
				const double next = std::abs(_value(i) - _target);
				if (next < error)
				{
					error = next;
					best = i;
				}
			}
			return best;
		};
		const auto coefficient = [](uint16_t _word)
		{
			constexpr double divisor[] = {128, 512, 2048, 2097152};
			return (int(_word & 0x7ff) - int(_word & 0x800)) / divisor[(_word >> 12) & 3];
		};
		const auto level = [&](unsigned _word)
		{
			return nearest(coefficient(word(_word)), [](int _adc) { return _adc / 1024.0; });
		};
		Patch patch;
		patch.set(Param::Mode, int(_index / 5));
		// WARMTH is stored as its 0..99 value; the reverb word is 100 + ADC x 25 / 64 (332c), 0 in a memory = off.
		patch.set(Param::Warmth, knobAdc(word(18)));
		patch.set(Param::EchoLevel, level(0));
		patch.set(Param::Intensity, level(2));
		patch.set(Param::Reverb, word(17) ? nearest(word(17), [](int _adc) { return 100 + _adc * 25 / 64; }) : 0);
		patch.set(Param::RepeatRate, nearest(0x3fff - word(5) - 1,
			[](int _adc) { return repeatDelaySamples(unsigned(_adc)); }));
		return patch;
	}

	std::optional<Rom::Found> Rom::find()
	{
		const auto found = candyVerbLib::laneRom::find(Known);
		if (!found)
			return std::nullopt;
		return Found{{found->data.begin(), found->data.end()}, found->name};
	}
} // namespace digiSpaceLib
