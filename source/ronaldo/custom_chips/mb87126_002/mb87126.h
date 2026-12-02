#pragma once

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace mb87126_002Lib
{
	// The MB87126-002 reverb chip of the DEP-5 and the RE-3. A frame has 160 steps;
	// `Rn` / `Wn` name the DRAM read / write of step n.
	class MB87126
	{
	public:
		using SampleFrame = std::pair<int32_t, int32_t>;

		static constexpr uint32_t ParameterCount = 160;
		static constexpr uint32_t DramWords = 1 << 16;

		// adc: the converter's signed 16-bit result times 256 (busWord). chorusReturn: the chorus
		// chip's return words as the bus carries them at steps 15 and 159 (its output minus one).
		struct Inputs
		{
			int32_t adc = 0;
			std::array<int32_t, 2> chorusReturn{};
		};

		MB87126();

		void reset();
		// The delay memory silent; the parameters, registers and the position in the frame stay
		void clearMemory();

		// SCK rising edge, SXD LSB first: complemented selector and LE16 DC;
		// complemented 12-bit DD mantissa, two range bits and two protocol bits.
		bool writeSerialPins(bool _clock, bool _data);
		void setControlPins(bool _inck, bool _ercl)
		{
			m_inck = _inck;
			m_ercl = _ercl;
		}
		const std::array<uint8_t, 5>& serialCommand() const { return m_serial; }

		void writeParameter(uint8_t _selector, uint16_t _delayOperand, uint16_t _coefficient);

		uint16_t delayOperand(const uint8_t _selector) const
		{
			return _selector < ParameterCount ? m_dc[_selector] : 0;
		}
		uint16_t coefficient(const uint8_t _selector) const { return _selector < ParameterCount ? m_dd[_selector] : 0; }

		static constexpr int32_t busWord(const int32_t _value16) { return _value16 * 256; }

		// One frame: the line outputs (L = DAC A, R = DAC B) as the DAC's top 16 bits.
		SampleFrame processFrame(const Inputs& _inputs);
		// The chorus send of the last frame: bits 23-8 of the saturated send product.
		int32_t chorusSend() const { return m_chorusSend; }

		// The multiplier: a 24-bit operand times a DD word (signed 12-bit mantissa, 2-bit range),
		// rounded (floor, +1 for negative products) but not saturated, as the accumulator adds it.
		static int64_t term(int32_t _operand, uint16_t _dd);
		static int32_t clip24(int64_t _value);
		static int64_t wrap28(int64_t _value);
		static int32_t outputWord(int64_t _product) { return clip24(_product) >> 8; }

	private:
		std::array<uint8_t, 5> m_serial{};
		uint8_t m_serialBits = 0;
		bool m_serialClock = true, m_inck = true, m_ercl = true;

		std::array<uint16_t, ParameterCount> m_dc{};
		std::array<uint16_t, ParameterCount> m_dd{};

		std::vector<int32_t> m_dram;
		uint32_t m_base = 0;

		// What crosses the frame edge: the two wet sums (they run until step 5 of the next frame),
		// the bus words of steps 157-159 they and the chorus A chain use, and the SAR register.
		int64_t m_wetA = 0, m_wetB = 0;
		int32_t m_r157 = 0, m_r158 = 0, m_bus159 = 0;
		int32_t m_sar = 1;
		int32_t m_chorusSend = 0;
	};
} // namespace mb87126_002Lib
