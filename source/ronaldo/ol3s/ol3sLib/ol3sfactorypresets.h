#pragma once

#include "rom.h"
#include "ol3ssysex.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace boss
{
	namespace ol3s
	{
		enum class FactoryBank : uint8_t
		{
			Standard,
			Guitar,
			// The 45 per-algorithm initialization records the firmware stores
			// immediately before the two 100-patch banks — one fixed-algorithm
			// preset per algorithm.
			Fixed,
		};

		struct FactoryPreset
		{
			Algorithm algorithm = Algorithm::Hall;
			std::string name;
			Buffer data;
		};

		enum class ParameterEncoding : uint8_t
		{
			Byte,
			Word14,
			ByteAsWord14,
		};

		struct ParameterField
		{
			uint32_t address = 0;
			uint8_t recordOffset = 0;
			ParameterEncoding encoding = ParameterEncoding::Byte;

			uint8_t wireSize() const { return encoding == ParameterEncoding::Byte ? 1 : 2; }
		};

		// Factory presets are stored in the firmware as fixed-size native records,
		// not as MIDI data. The firmware carries a second, algorithm-specific table
		// which maps those records to the variable-length DT1 payload. This class
		// discovers both structures in the ROM and performs the same conversion as
		// firmware v1.01's dump routine.
		class FactoryPresets
		{
		public:
			static constexpr size_t PresetCount = kPatchCount;

			// Banks are variable-length: the Standard/Guitar banks hold
			// PresetCount patches each, while the Fixed bank holds one record per
			// algorithm (kAlgorithmCount).
			using Bank = std::vector<FactoryPreset>;
			using ParameterLayout = std::vector<ParameterField>;

			static std::optional<FactoryPresets> extract(const Rom& _rom, std::string* _error = nullptr);
			static std::optional<FactoryPresets> extract(const uint8_t* _rom, size_t _size,
														 std::string* _error = nullptr);

			const Bank& getBank(FactoryBank _bank) const;
			const FactoryPreset& getPreset(FactoryBank _bank, uint8_t _index) const;

			// SCR is the first address after the stored payload. It is algorithm
			// dependent and uses the SE-70's linear 7-bit address arithmetic.
			uint32_t getSoundChangeRequestOffset(Algorithm _algorithm) const;
			const ParameterLayout& getParameterLayout(Algorithm _algorithm) const;

		private:
			Bank m_standard;
			Bank m_guitar;
			Bank m_fixed;
			std::array<uint32_t, kAlgorithmCount> m_scrOffsets{};
			std::array<ParameterLayout, kAlgorithmCount> m_parameterLayouts;
		};
	} // namespace ol3s
} // namespace boss
