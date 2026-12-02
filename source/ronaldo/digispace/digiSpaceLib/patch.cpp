#include "patch.h"

#include <algorithm>

namespace digiSpaceLib
{
	uint16_t repeatDelaySamples(const unsigned _adc)
	{
		// Firmware 3141/3400: ADC is quantized to eight bits, capped at 250,
		// inverted against 255, then scaled by 37.5 samples (integer truncation).
		return uint16_t((255 - std::min(std::min<unsigned>(_adc, KnobMax) >> 2, 250u)) * 75 / 2);
	}

	namespace
	{
		constexpr std::array<ParamRange, ParamCount> ranges{{
			{0, 4, 0}, // Mode
			{0, KnobMax, knobAdc(20)}, // Warmth
			{0, KnobMax, knobAdc(35)}, // EchoLevel
			{0, KnobMax, knobAdc(33)}, // RepeatRate
			{0, KnobMax, knobAdc(39)}, // Intensity
			{0, KnobMax, knobAdc(19)}, // Reverb: the factory panel settings of SECHO-1
			{0, 100, 34}, // InputLevel: unity through the dry path (Device's stream reference)
			{0, 100, 50}, // Balance
		}};
		// ADC channels: warmth 6, echo level 5, repeat rate 0, intensity 1, reverb 2.
		constexpr std::array<unsigned, KnobCount> channels{6, 5, 0, 1, 2};
	} // namespace

	const ParamRange& paramRange(const Param _param) { return ranges[size_t(_param)]; }

	unsigned knobChannel(const size_t _knob) { return channels[std::min(_knob, KnobCount - 1)]; }

	bool knobActive(const size_t _knob, const unsigned _mode)
	{
		const auto channel = knobChannel(_knob);
		if (_mode == 3 || _mode == 4) // RECHO: repeat rate, intensity and echo level are fixed
			return channel != 0 && channel != 1 && channel != 5;
		return _mode != 2 || channel != 2; // SECHO-3: no reverb
	}

	Patch::Patch()
	{
		for (size_t i = 0; i < ParamCount; ++i)
			m_values[i] = ranges[i].def;
	}

	bool Patch::set(const Param _param, const int _value)
	{
		if (_param >= Param::Count)
			return false;
		const auto& r = ranges[size_t(_param)];
		const auto value = uint16_t(std::clamp<int>(_value, r.min, r.max));
		if (m_values[size_t(_param)] == value)
			return false;
		m_values[size_t(_param)] = value;
		return true;
	}

	namespace remote
	{
		namespace
		{
			Bytes header(const Command _command) { return {0xf0, Manufacturer, Product, uint8_t(_command)}; }
		} // namespace

		Bytes makeSetParam(const Param _param, const uint16_t _value)
		{
			auto result = header(Command::SetParam);
			result.insert(result.end(), {uint8_t(_param), uint8_t((_value >> 7) & 0x7f), uint8_t(_value & 0x7f), 0xf7});
			return result;
		}

		Bytes makeRequestPatch()
		{
			auto result = header(Command::RequestPatch);
			result.push_back(0xf7);
			return result;
		}

		Bytes makePatch(const Patch& _patch)
		{
			auto result = header(Command::Patch);
			for (size_t i = 0; i < ParamCount; ++i)
			{
				const auto value = _patch[Param(i)];
				result.push_back(uint8_t((value >> 7) & 0x7f));
				result.push_back(uint8_t(value & 0x7f));
			}
			result.push_back(0xf7);
			return result;
		}

		Bytes makeInputMeter(const uint8_t _leds)
		{
			auto result = header(Command::InputMeter);
			result.insert(result.end(), {uint8_t(std::min<uint8_t>(_leds, 6)), 0xf7});
			return result;
		}

		std::optional<Message> parse(const std::span<const uint8_t> _message)
		{
			if (_message.size() < 5 || _message[0] != 0xf0 || _message[1] != Manufacturer || _message[2] != Product ||
				_message.back() != 0xf7 ||
				std::any_of(_message.begin() + 1, _message.end() - 1, [](const uint8_t _b) { return _b > 0x7f; }))
				return std::nullopt;
			const auto value = [&](const size_t _offset) { return uint16_t(_message[_offset] << 7 | _message[_offset + 1]); };
			switch (Command(_message[3]))
			{
			case Command::SetParam:
				if (_message.size() == 8 && _message[4] < ParamCount)
					return SetParam{Param(_message[4]), value(5)};
				break;
			case Command::RequestPatch:
				if (_message.size() == 5)
					return RequestPatch{};
				break;
			case Command::Patch:
			case Command::LegacyPatch:
				if (_message.size() == 5 + 2 * ParamCount)
				{
					const bool legacy = Command(_message[3]) == Command::LegacyPatch;
					Patch patch;
					for (size_t i = 0; i < ParamCount; ++i)
					{
						const auto param = Param(i);
						const bool knob = param >= Param::Warmth && param < Param::InputLevel;
						patch.set(param, legacy && knob ? knobAdc(value(4 + 2 * i)) : value(4 + 2 * i));
					}
					return patch;
				}
				break;
			case Command::InputMeter:
				if (_message.size() == 6 && _message[4] <= 6)
					return InputMeter{_message[4]};
				break;
			}
			return std::nullopt;
		}
	} // namespace remote
} // namespace digiSpaceLib
