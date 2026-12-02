#include "sysex.h"

#include <algorithm>
#include <type_traits>

namespace candyVerbLib::sysex
{
	const std::array<Parameter, ParameterCount>& parameters()
	{
		// RAM offsets within the firmware's 14-byte record at c003 (ROM 1.6, handler 1dc5).
		static constexpr std::array<Parameter, ParameterCount> fields{
			{{ParameterId::ReverbSelection, "reverbSelection", "", 0, 1, 1, 127},
			 {ParameterId::OutputLevel, "outputLevel", "", 1, 1, 2, 127},
			 {ParameterId::MiddleQ, "middleQ", "", 2, 1, 9, 127},
			 {ParameterId::MiddleFrequency, "middleFrequency", "", 3, 1, 10, 127},
			 {ParameterId::LowGain, "lowGain", "", 4, 2, 3, 255},
			 {ParameterId::MiddleGain, "middleGain", "", 6, 2, 4, 255},
			 {ParameterId::HighGain, "highGain", "", 8, 2, 5, 255},
			 {ParameterId::ChorusFeedback, "chorusFeedback", "", 10, 2, 11, 255},
			 {ParameterId::ChorusRate, "chorusRate", "modulationRate", 12, 2, 12, 255},
			 {ParameterId::ChorusDepth, "chorusDepth", "modulationDepth", 14, 2, 13, 255},
			 {ParameterId::Algorithm, "algorithm", "", 16, 2, 0, 255},
			 {ParameterId::PreDelay, "preDelay", "delayTime", 18, 2, 7, 255},
			 {ParameterId::ReverbTime, "reverbTime", "delayFeedback", 20, 2, 6, 255},
			 {ParameterId::HfDamp, "hfDamp", "gateTime", 22, 2, 8, 255}}};
		return fields;
	}

	const Parameter* parameter(ParameterId _id)
	{
		const auto index = size_t(_id);
		return index < parameters().size() ? &parameters()[index] : nullptr;
	}

	const Parameter* parameter(std::string_view _name)
	{
		if (_name.empty())
			return nullptr;
		for (const auto& field : parameters())
			if (_name == field.name || _name == field.alternativeName)
				return &field;
		return nullptr;
	}

	uint8_t Parameters::operator[](ParameterId _id) const { return parameter(_id) ? values[size_t(_id)] : 0; }

	bool Parameters::set(ParameterId _id, unsigned _value)
	{
		const auto* field = parameter(_id);
		if (!field || _value > field->maximum)
			return false;
		values[size_t(_id)] = uint8_t(_value);
		return true;
	}

	bool encodeParameters(const Parameters& _parameters, AprData& _data)
	{
		AprData result{};
		for (const auto& field : parameters())
		{
			const auto value = _parameters[field.id];
			if (value > field.maximum)
				return false;
			result[field.payloadOffset] = field.payloadSize == 1 ? value : uint8_t(value & 15);
			if (field.payloadSize == 2)
				result[field.payloadOffset + 1] = value >> 4;
		}
		_data = result;
		return true;
	}

	std::optional<Parameters> decodeParameters(std::span<const uint8_t> _data)
	{
		if (_data.size() != AprDataSize)
			return std::nullopt;
		Parameters result;
		for (const auto& field : parameters())
		{
			const auto lower = _data[field.payloadOffset];
			unsigned value = lower;
			if (field.payloadSize == 2)
			{
				const auto upper = _data[field.payloadOffset + 1];
				if (lower > 15 || upper > 15)
					return std::nullopt;
				value |= unsigned(upper) << 4;
			}
			if (!result.set(field.id, value))
				return std::nullopt;
		}
		return result;
	}

	Bytes makeApr(const Parameters& _parameters, uint8_t _channel)
	{
		AprData data;
		if (_channel > 15 || !encodeParameters(_parameters, data))
			return {};
		Bytes result{0xf0, 0x41, Apr, _channel, Format, 0x20, 1};
		result.insert(result.end(), data.begin(), data.end());
		result.push_back(0xf7);
		return result;
	}

	std::optional<Message> parse(std::span<const uint8_t> _message)
	{
		if (_message.size() < 8 || _message[0] != 0xf0 || _message[1] != 0x41 || _message[3] > 15 ||
			_message[4] != Format || _message.back() != 0xf7 ||
			std::any_of(_message.begin() + 1, _message.end() - 1, [](uint8_t v) { return v > 127; }))
			return std::nullopt;
		const auto channel = _message[3];
		switch (_message[2])
		{
		case Apr:
			if (_message.size() == 32 && _message[5] == 0x20 && _message[6] == 1)
				if (const auto data = decodeParameters(_message.subspan(7, AprDataSize)))
					return Message{channel, *data};
			break;
		case Pgr:
			if (_message.size() == 11 && _message[5] == 0x20 && _message[6] == 0 && _message[7] == 0 &&
				_message[8] < MemoryCount && (_message[9] == 1 || _message[9] == 2))
				return Message{channel, ProgramNumber{_message[8], MemoryAction(_message[9])}};
			break;
		case Bld:
			if (_message.size() == 138 && _message[5] == 0x30 && _message[6] == 1 && _message[7] == 0 &&
				_message[8] == 0 &&
				std::all_of(_message.begin() + 9, _message.end() - 1, [](uint8_t v) { return v < MemoryCount; }))
			{
				ProgramMap map;
				std::copy_n(_message.begin() + 9, ProgramCount, map.begin());
				return Message{channel, map};
			}
			break;
		}
		return std::nullopt;
	}

} // namespace candyVerbLib::sysex
