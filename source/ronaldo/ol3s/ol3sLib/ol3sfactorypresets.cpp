#include "ol3sfactorypresets.h"

#include <algorithm>

namespace boss
{
	namespace ol3s
	{
		namespace
		{
			constexpr size_t kRecordSize = 0x8E;
			constexpr size_t kRecordNameOffset = 0x82;
			constexpr size_t kDescriptorCount = kAlgorithmCount;
			constexpr size_t kDescriptorBytes = kDescriptorCount * 2;
			constexpr size_t kMaxPayloadSize = 256;

			enum class DescriptorType : uint8_t
			{
				Byte = 0,
				Word14 = 1,
				ByteAsWord14 = 2,
				WordContinuation = 3,
				ByteContinuation = 4,
				SoundChange = 0xFF,
			};

			struct DescriptorSet
			{
				std::array<size_t, kDescriptorCount> offsets{};
				std::array<uint32_t, kDescriptorCount> payloadSizes{};
			};

			FactoryPresets::ParameterLayout createParameterLayout(const uint8_t* _rom,
				const DescriptorSet& _descriptors, const size_t _algorithm)
			{
				FactoryPresets::ParameterLayout result;
				const auto descriptorOffset = _descriptors.offsets[_algorithm];
				const auto payloadSize = _descriptors.payloadSizes[_algorithm];
				for (uint32_t address = 0; address < payloadSize; ++address)
				{
					const auto type = static_cast<DescriptorType>(_rom[descriptorOffset + address * 2]);
					const auto recordOffset = _rom[descriptorOffset + address * 2 + 1];
					ParameterEncoding encoding;
					switch (type)
					{
					case DescriptorType::Byte:         encoding = ParameterEncoding::Byte; break;
					case DescriptorType::Word14:       encoding = ParameterEncoding::Word14; break;
					case DescriptorType::ByteAsWord14: encoding = ParameterEncoding::ByteAsWord14; break;
					default: continue;
					}
					result.push_back({address, recordOffset, encoding});
				}
				return result;
			}

			bool fail(std::string* _error, const char* _message)
			{
				if (_error != nullptr)
					*_error = _message;
				return false;
			}

			bool validateDescriptorStream(const uint8_t* _rom, size_t _size, size_t _offset, size_t _expectedEnd,
										  uint32_t& _payloadSize)
			{
				if (_offset + 6 > _size)
					return false;
				if (_rom[_offset] != 0 || _rom[_offset + 1] != 0 || _rom[_offset + 2] != 0 || _rom[_offset + 3] != 1)
					return false;

				DescriptorType previous = DescriptorType::SoundChange;
				uint8_t previousRecordOffset = 0;
				for (uint32_t address = 0; address <= kMaxPayloadSize; ++address)
				{
					const size_t pos = _offset + static_cast<size_t>(address) * 2;
					if (pos + 2 > _size)
						return false;

					const auto type = static_cast<DescriptorType>(_rom[pos]);
					const uint8_t recordOffset = _rom[pos + 1];
					if (type == DescriptorType::SoundChange)
					{
						if (recordOffset != 0 || address < kPatchNameMaxChars)
							return false;
						for (size_t i = 0; i < kPatchNameMaxChars; ++i)
						{
							const size_t nameDescriptor = _offset + (address - kPatchNameMaxChars + i) * 2;
							if (_rom[nameDescriptor] != static_cast<uint8_t>(DescriptorType::Byte) ||
								_rom[nameDescriptor + 1] != kRecordNameOffset + i)
								return false;
						}
						const size_t end = pos + 2;
						if (_expectedEnd != 0 && end != _expectedEnd)
							return false;
						_payloadSize = address;
						return true;
					}

					if (recordOffset >= kRecordSize)
						return false;

					switch (type)
					{
					case DescriptorType::Byte:
						break;
					case DescriptorType::Word14:
						if (recordOffset + 1 >= kRecordSize)
							return false;
						break;
					case DescriptorType::ByteAsWord14:
						break;
					case DescriptorType::WordContinuation:
						if (previous != DescriptorType::Word14 || recordOffset != previousRecordOffset)
							return false;
						break;
					case DescriptorType::ByteContinuation:
						if (previous != DescriptorType::ByteAsWord14 || recordOffset != previousRecordOffset)
							return false;
						break;
					default:
						return false;
					}

					previous = type;
					previousRecordOffset = recordOffset;
				}
				return false;
			}

			bool parseDescriptorTable(const uint8_t* _rom, size_t _size, size_t _tableOffset, DescriptorSet& _result)
			{
				if (_tableOffset + kDescriptorBytes > _size)
					return false;

				const size_t page = _tableOffset & ~static_cast<size_t>(0xFFFF);
				for (size_t i = 0; i < kDescriptorCount; ++i)
				{
					const size_t pos = _tableOffset + i * 2;
					const uint16_t pointer = static_cast<uint16_t>((_rom[pos] << 8) | _rom[pos + 1]);
					_result.offsets[i] = page + pointer;
					if (_result.offsets[i] >= _size)
						return false;
					if (i != 0 && _result.offsets[i] <= _result.offsets[i - 1])
						return false;
				}

				for (size_t i = 0; i < kDescriptorCount; ++i)
				{
					const size_t expectedEnd = i + 1 < kDescriptorCount ? _result.offsets[i + 1] : 0;
					if (!validateDescriptorStream(_rom, _size, _result.offsets[i], expectedEnd,
												  _result.payloadSizes[i]))
						return false;
				}
				return true;
			}

			bool findDescriptorTable(const uint8_t* _rom, size_t _size, DescriptorSet& _result)
			{
				for (size_t offset = 0; offset + kDescriptorBytes <= _size; offset += 2)
				{
					DescriptorSet candidate;
					if (parseDescriptorTable(_rom, _size, offset, candidate))
					{
						_result = candidate;
						return true;
					}
				}
				return false;
			}

			bool convertRecord(const uint8_t* _rom, size_t _size, const DescriptorSet& _descriptors,
							   size_t _recordOffset, Buffer& _data)
			{
				if (_recordOffset + kRecordSize > _size)
					return false;

				const uint8_t algorithm = _rom[_recordOffset];
				if (algorithm >= kAlgorithmCount)
					return false;

				const auto descriptorOffset = _descriptors.offsets[algorithm];
				const auto payloadSize = _descriptors.payloadSizes[algorithm];
				_data.clear();
				_data.reserve(payloadSize);

				for (uint32_t address = 0; address < payloadSize; ++address)
				{
					const size_t descriptor = descriptorOffset + static_cast<size_t>(address) * 2;
					const auto type = static_cast<DescriptorType>(_rom[descriptor]);
					const uint8_t recordOffset = _rom[descriptor + 1];
					const uint8_t* source = _rom + _recordOffset + recordOffset;

					switch (type)
					{
					case DescriptorType::Byte:
						if (*source >= 0x80)
							return false;
						_data.push_back(*source);
						break;
					case DescriptorType::Word14:
						{
							const uint16_t value = static_cast<uint16_t>((source[0] << 8) | source[1]);
							_data.push_back(static_cast<uint8_t>((value >> 7) & 0x7F));
							_data.push_back(static_cast<uint8_t>(value & 0x7F));
							break;
						}
					case DescriptorType::ByteAsWord14:
						_data.push_back(static_cast<uint8_t>(*source >> 7));
						_data.push_back(static_cast<uint8_t>(*source & 0x7F));
						break;
					case DescriptorType::WordContinuation:
					case DescriptorType::ByteContinuation:
						break;
					default:
						return false;
					}
				}

				return _data.size() == payloadSize && !_data.empty() && _data.front() == algorithm;
			}

			bool isFactoryRecord(const uint8_t* _rom, size_t _size, const DescriptorSet& _descriptors, size_t _offset)
			{
				if (_offset + kRecordSize > _size || _rom[_offset] >= kAlgorithmCount)
					return false;
				for (size_t i = 0; i < kPatchNameMaxChars; ++i)
				{
					const uint8_t c = _rom[_offset + kRecordNameOffset + i];
					if (c < 0x20 || c > 0x7F)
						return false;
				}
				Buffer data;
				return convertRecord(_rom, _size, _descriptors, _offset, data);
			}

			bool findFactoryBanks(const uint8_t* _rom, size_t _size, const DescriptorSet& _descriptors,
								  size_t& _fixedOffset, size_t& _fixedCount,
								  size_t& _guitarOffset, size_t& _standardOffset)
			{
				size_t bestOffset = 0;
				size_t bestCount = 0;
				for (size_t offset = 0; offset + kRecordSize <= _size; ++offset)
				{
					if (!isFactoryRecord(_rom, _size, _descriptors, offset))
						continue;

					size_t count = 1;
					while (offset + (count + 1) * kRecordSize <= _size &&
						   isFactoryRecord(_rom, _size, _descriptors, offset + count * kRecordSize))
						++count;

					if (count > bestCount)
					{
						bestOffset = offset;
						bestCount = count;
					}
					if (count > 1)
						offset += (count - 1) * kRecordSize;
				}

				if (bestCount < FactoryPresets::PresetCount * 2)
					return false;

				// Firmware v1.01 places 45 per-algorithm initialization records
				// immediately before the two banks: the run is [fixed][guitar]
				// [standard]. The factory-reset selector at 0x010702 chooses guitar
				// first and standard second; the leading records are the
				// fixed-algorithm presets.
				_fixedCount = bestCount - FactoryPresets::PresetCount * 2;
				_fixedOffset = bestOffset;
				_guitarOffset = bestOffset + _fixedCount * kRecordSize;
				_standardOffset = _guitarOffset + FactoryPresets::PresetCount * kRecordSize;
				return true;
			}

			bool extractBank(const uint8_t* _rom, size_t _size, const DescriptorSet& _descriptors, size_t _offset,
							 size_t _count, FactoryPresets::Bank& _bank)
			{
				_bank.assign(_count, FactoryPreset{});
				for (size_t i = 0; i < _bank.size(); ++i)
				{
					const size_t recordOffset = _offset + i * kRecordSize;
					auto& preset = _bank[i];
					if (!convertRecord(_rom, _size, _descriptors, recordOffset, preset.data))
						return false;
					preset.algorithm = static_cast<Algorithm>(_rom[recordOffset]);
					preset.name.assign(reinterpret_cast<const char*>(_rom + recordOffset + kRecordNameOffset),
									   kPatchNameMaxChars);
					while (!preset.name.empty() && preset.name.back() == ' ')
						preset.name.pop_back();
				}
				return true;
			}
		} // namespace

		std::optional<FactoryPresets> FactoryPresets::extract(const Rom& _rom, std::string* _error)
		{
			return extract(_rom.getData().data(), _rom.getData().size(), _error);
		}

		std::optional<FactoryPresets> FactoryPresets::extract(const uint8_t* _rom, size_t _size, std::string* _error)
		{
			if (_rom == nullptr || _size == 0)
			{
				fail(_error, "empty SE-70 ROM");
				return std::nullopt;
			}

			DescriptorSet descriptors;
			if (!findDescriptorTable(_rom, _size, descriptors))
			{
				fail(_error, "SE-70 factory SysEx descriptor table not found");
				return std::nullopt;
			}

			size_t fixedOffset = 0;
			size_t fixedCount = 0;
			size_t guitarOffset = 0;
			size_t standardOffset = 0;
			if (!findFactoryBanks(_rom, _size, descriptors, fixedOffset, fixedCount, guitarOffset, standardOffset))
			{
				fail(_error, "SE-70 standard/guitar factory preset banks not found");
				return std::nullopt;
			}

			FactoryPresets result;
			if (!extractBank(_rom, _size, descriptors, standardOffset, FactoryPresets::PresetCount, result.m_standard) ||
				!extractBank(_rom, _size, descriptors, guitarOffset, FactoryPresets::PresetCount, result.m_guitar))
			{
				fail(_error, "invalid SE-70 factory preset record");
				return std::nullopt;
			}
			// The leading fixed-algorithm records are best-effort: if any fails to
			// convert, just expose the ones up to that point rather than failing.
			result.m_fixed.reserve(fixedCount);
			for (size_t i = 0; i < fixedCount; ++i)
			{
				FactoryPresets::Bank one;
				if (!extractBank(_rom, _size, descriptors, fixedOffset + i * kRecordSize, 1, one))
					break;
				result.m_fixed.push_back(std::move(one.front()));
			}
			result.m_scrOffsets = descriptors.payloadSizes;
			for (size_t algorithm = 0; algorithm < kAlgorithmCount; ++algorithm)
				result.m_parameterLayouts[algorithm] = createParameterLayout(_rom, descriptors, algorithm);
			if (_error != nullptr)
				_error->clear();
			return result;
		}

		const FactoryPresets::Bank& FactoryPresets::getBank(FactoryBank _bank) const
		{
			switch (_bank)
			{
			case FactoryBank::Guitar: return m_guitar;
			case FactoryBank::Fixed:  return m_fixed;
			case FactoryBank::Standard:
			default:                  return m_standard;
			}
		}

		const FactoryPreset& FactoryPresets::getPreset(FactoryBank _bank, uint8_t _index) const
		{
			const auto& bank = getBank(_bank);
			static const FactoryPreset empty;
			if (bank.empty())
				return empty;
			return bank[std::min<size_t>(_index, bank.size() - 1)];
		}

		uint32_t FactoryPresets::getSoundChangeRequestOffset(Algorithm _algorithm) const
		{
			const auto index = static_cast<size_t>(_algorithm);
			return index < m_scrOffsets.size() ? m_scrOffsets[index] : 0;
		}

		const FactoryPresets::ParameterLayout& FactoryPresets::getParameterLayout(Algorithm _algorithm) const
		{
			static const ParameterLayout empty;
			const auto index = static_cast<size_t>(_algorithm);
			return index < m_parameterLayouts.size() ? m_parameterLayouts[index] : empty;
		}

	} // namespace ol3s
} // namespace boss
