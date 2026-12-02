#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace candyVerbLib::sysex
{
	using Bytes = std::vector<uint8_t>;
	constexpr uint8_t Format = 0x52, Pgr = 0x34, Apr = 0x35, Bld = 0x37;
	constexpr size_t ParameterCount = 14, AprDataSize = 24, MemoryCount = 99, ProgramCount = 128;
	constexpr size_t FactoryMemoryCount = 29; // memories 1-29: the firmware's factory reset copies them from ROM
	using AprData = std::array<uint8_t, AprDataSize>;
	using ProgramMap = std::array<uint8_t, ProgramCount>;

	// APR order. Shared knobs retain their raw value even when an algorithm does not use them.
	enum class ParameterId : uint8_t
	{
		ReverbSelection,
		OutputLevel,
		MiddleQ,
		MiddleFrequency,
		LowGain,
		MiddleGain,
		HighGain,
		ChorusFeedback,
		ChorusRate,
		ChorusDepth,
		Algorithm,
		PreDelay,
		ReverbTime,
		HfDamp,
		Count
	};
	static_assert(size_t(ParameterId::Count) == ParameterCount);
	struct Parameter
	{
		ParameterId id;
		std::string_view name;
		std::string_view alternativeName; // Delay/non-linear algorithms reuse these values.
		uint8_t payloadOffset, payloadSize, ramOffset, maximum;
	};
	const std::array<Parameter, ParameterCount>& parameters();
	const Parameter* parameter(ParameterId _id);
	const Parameter* parameter(std::string_view _name);

	struct Parameters
	{
		std::array<uint8_t, ParameterCount> values{};
		uint8_t operator[](ParameterId _id) const;
		// Raw MIDI units: first four fields are 7-bit; remaining fields are 8-bit.
		// Display values differ; firmware further clamps selection/level/Q/time by algorithm.
		bool set(ParameterId _id, unsigned _value);
		bool operator==(const Parameters&) const = default;
	};

	bool encodeParameters(const Parameters& _parameters, AprData& _data);
	std::optional<Parameters> decodeParameters(std::span<const uint8_t> _data);

	enum class MemoryAction : uint8_t
	{
		Recall = 1,
		Store = 2
	};
	struct ProgramNumber
	{
		uint8_t memory = 0; // 0..98, displayed as 1..99
		MemoryAction action = MemoryAction::Recall;
		bool operator==(const ProgramNumber&) const = default;
	};
	struct Message
	{
		uint8_t channel = 0; // 0..15, displayed as 1..16
		std::variant<Parameters, ProgramNumber, ProgramMap> data;
		bool operator==(const Message&) const = default;
	};

	// Early Roland protocol: operation precedes channel, no address/checksum or RQ1/DT1.
	Bytes makeApr(const Parameters& _parameters, uint8_t _channel = 0);
	// Exact framed messages. Reject malformed headers, lengths, non-nibbles, and invalid memory indices.
	std::optional<Message> parse(std::span<const uint8_t> _message);
} // namespace candyVerbLib::sysex
