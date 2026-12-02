#include "ol3sassigntargets.h"

#include <algorithm>
#include <cstring>

namespace boss
{
	namespace ol3s
	{
		namespace
		{
			// Every list starts with this LCD line, which is how the tables are found.
			constexpr char kNotAssign[] = "      Not Assign";
			static_assert(sizeof(kNotAssign) - 1 == AssignTargets::NameLength);

			// One 16-bit pointer per algorithm, relative to the 64 KiB page the
			// pointer table sits in, then one more that marks the end of the last
			// list (it points at the "  Not Assignable" line that follows it).
			constexpr size_t kPointerCount = kAlgorithmCount + 1;

			uint16_t readWord(const uint8_t* _p)
			{
				return static_cast<uint16_t>((_p[0] << 8) | _p[1]);
			}

			bool isNotAssign(const uint8_t* _rom, const size_t _size, const size_t _offset)
			{
				return _offset + AssignTargets::NameLength <= _size &&
					std::memcmp(_rom + _offset, kNotAssign, AssignTargets::NameLength) == 0;
			}

			bool isLcdText(const uint8_t* _p)
			{
				return std::all_of(_p, _p + AssignTargets::NameLength, [](const uint8_t _c)
				{
					return _c >= 0x20 && _c < 0x7F;
				});
			}

			// Firmware v1.01 tables behind the Assign Min/Max pages, at H8
			// addresses; their pointers are offsets into the table's own page.
			// Per algorithm and target: (record offset - 2, type) pairs, the
			// display routine, and - for record targets - the maximum, from a
			// per-algorithm table of 4-byte entries indexed by record offset - 2.
			constexpr size_t kTypeTable = 0x45D32;
			constexpr size_t kHandlerTable = 0x7F328;
			constexpr size_t kMaxTable = 0x127D6;

			enum TargetType : uint8_t
			{
				TypeByte = 0, TypeWord = 1,			// a record byte / 14-bit word
				TypeBitFirst = 2, TypeBitLast = 9,	// a stage on/off bit
				TypeMasterLevel = 10, TypeEffectOnOff, TypeMetronomeOnOff, TypeMetronomeLevel, TypeTunerOnOff,
				TypePitch2400, TypePitch1200, TypeTrigger,
				TypeNotAssign = 0x63,
			};

			struct Handler { uint16_t address; AssignValueFormat format; };
			constexpr Handler kHandlers[] =
			{
				{0x2E54, AssignValueFormat::Number},
				{0x2EBD, AssignValueFormat::Pan},
				{0x300E, AssignValueFormat::Cents2400},
				{0x301F, AssignValueFormat::Cents1200},
				{0x3393, AssignValueFormat::OffOn},
				{0x3636, AssignValueFormat::SlowFast},
				{0x369A, AssignValueFormat::None},
			};

			size_t pageOf(const size_t _address)
			{
				return _address & ~static_cast<size_t>(0xFFFF);
			}

			bool readPointerTable(const uint8_t* _rom, const size_t _size, const size_t _offset,
				std::array<size_t, kPointerCount>& _targets)
			{
				const size_t page = _offset & ~static_cast<size_t>(0xFFFF);

				for (size_t i = 0; i < kAlgorithmCount; ++i)
				{
					_targets[i] = page + readWord(_rom + _offset + i * 2);
					if (!isNotAssign(_rom, _size, _targets[i]))
						return false;
				}

				const auto end = page + readWord(_rom + _offset + kAlgorithmCount * 2);
				const auto lastStart = *std::max_element(_targets.begin(), _targets.begin() + kAlgorithmCount);
				if (end <= lastStart || end > _size)
					return false;
				_targets[kAlgorithmCount] = end;
				return true;
			}
		}

		std::optional<AssignTargets> AssignTargets::extract(const Rom& _rom)
		{
			return extract(_rom.getData().data(), _rom.getData().size());
		}

		std::optional<AssignTargets> AssignTargets::extract(const uint8_t* _rom, const size_t _size)
		{
			if (!_rom || _size < kPointerCount * 2)
				return std::nullopt;

			std::array<size_t, kPointerCount> starts{};
			bool found = false;
			for (size_t offset = 0; offset + kPointerCount * 2 <= _size && !found; offset += 2)
				found = readPointerTable(_rom, _size, offset, starts);
			if (!found)
				return std::nullopt;

			// A list runs up to the next list (or the end marker), so lists that
			// algorithms share still get their full length.
			std::vector<size_t> boundaries(starts.begin(), starts.end());
			std::sort(boundaries.begin(), boundaries.end());
			boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());

			AssignTargets result;
			for (size_t a = 0; a < kAlgorithmCount; ++a)
			{
				const auto start = starts[a];
				const auto end = *std::upper_bound(boundaries.begin(), boundaries.end(), start);
				if ((end - start) % NameLength != 0)
					return std::nullopt;

				auto& targets = result.m_targets[a];
				for (auto record = start; record < end; record += NameLength)
				{
					if (!isLcdText(_rom + record))
						return std::nullopt;
					targets.push_back({toLabel(reinterpret_cast<const char*>(_rom + record), NameLength)});
				}
			}

			result.m_hasRanges = result.readRanges(_rom, _size);
			return result;
		}

		bool AssignTargets::readRanges(const uint8_t* _rom, const size_t _size)
		{
			if (kTypeTable + kAlgorithmCount * 2 > _size || kHandlerTable + kAlgorithmCount * 2 > _size ||
				kMaxTable + kAlgorithmCount * 4 > _size)
				return false;

			auto ranged = m_targets;

			for (size_t a = 0; a < kAlgorithmCount; ++a)
			{
				auto& targets = ranged[a];
				const auto count = targets.size();
				const auto types = pageOf(kTypeTable) + readWord(_rom + kTypeTable + a * 2);
				const auto handlers = pageOf(kHandlerTable) + readWord(_rom + kHandlerTable + a * 2);
				const auto maxima = pageOf(kMaxTable) + readWord(_rom + kMaxTable + a * 4);
				if (types + count * 2 > _size || handlers + count * 2 > _size)
					return false;

				// every list starts with Not Assign and ends with the five unit-wide targets
				if (count < 6 || _rom[types + 1] != TypeNotAssign)
					return false;
				for (uint8_t k = 0; k < 5; ++k)
				{
					if (_rom[types + (count - 5 + k) * 2 + 1] != TypeMasterLevel + k)
						return false;
				}

				for (size_t t = 0; t < count; ++t)
				{
					const auto offset = _rom[types + t * 2];
					const auto type = _rom[types + t * 2 + 1];
					const auto address = readWord(_rom + handlers + t * 2);

					const auto handler = std::find_if(std::begin(kHandlers), std::end(kHandlers),
						[address](const Handler& _h) { return _h.address == address; });
					if (handler == std::end(kHandlers))
						return false;
					targets[t].format = handler->format;

					switch (type)
					{
					case TypeByte:
					case TypeWord:
						{
							const auto at = maxima + offset;
							if (at + 2 > _size)
								return false;
							targets[t].max = type == TypeByte ? _rom[at] : readWord(_rom + at);
							if (targets[t].max == 0 || targets[t].max > 0x3FFF)
								return false;
						}
						break;
					case TypeMasterLevel:
					case TypeMetronomeLevel:	targets[t].max = 100; break;
					case TypePitch2400:			targets[t].max = 4800; break;
					case TypePitch1200:			targets[t].max = 2400; break;
					case TypeNotAssign:			targets[t].max = 0; break;
					default:
						if (type > TypeTrigger)
							return false;
						targets[t].max = 1;	// stage bits, the unit-wide switches, triggers
						break;
					}
				}
			}

			m_targets = std::move(ranged);
			return true;
		}

		const std::vector<AssignTarget>& AssignTargets::getTargets(const Algorithm _algorithm) const
		{
			static const std::vector<AssignTarget> g_empty;
			const auto index = static_cast<size_t>(_algorithm);
			return index < m_targets.size() ? m_targets[index] : g_empty;
		}

		std::string AssignTargets::formatValue(const AssignTarget& _target, const int _value)
		{
			const auto signedText = [](const int _v)
			{
				return _v > 0 ? "+" + std::to_string(_v) : std::to_string(_v);
			};

			switch (_target.format)
			{
			case AssignValueFormat::Pan:		return "L" + std::to_string(100 - _value) + " R" + std::to_string(_value);
			case AssignValueFormat::Cents2400:	return signedText(_value - 2400);
			case AssignValueFormat::Cents1200:	return signedText(_value - 1200);
			case AssignValueFormat::OffOn:		return _value ? "On" : "Off";
			case AssignValueFormat::SlowFast:	return _value ? "Fast" : "Slow";
			case AssignValueFormat::None:		return "-";
			case AssignValueFormat::Number:		break;
			}
			return std::to_string(_value);
		}

		std::string AssignTargets::toLabel(const char* _lcd, const size_t _length)
		{
			std::string result;
			for (size_t i = 0; i < _length; ++i)
			{
				const char c = _lcd[i];
				if (c == ' ')
				{
					if (!result.empty() && result.back() != ' ')
						result += ' ';
					continue;
				}
				if (!result.empty() && result.back() == ':')
					result += ' ';
				result += c;
			}
			if (!result.empty() && result.back() == ' ')
				result.pop_back();
			return result;
		}
	}
}
