#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include "sysex.h"

namespace candyVerbLib
{
	// The plugin's view of the unit: one value per function, where the firmware has one APR field shared by
	// two or three functions depending on the algorithm (pre-delay is the delay time in algorithm 10, and so on).
	// Each function keeps its own value, and toApr() picks the ones the current algorithm uses. Values are raw
	// APR units; the analog settings at the end never reach the firmware.
	enum class Param : uint8_t
	{
		Algorithm, // 0..10 = algorithms 1..11
		ReverbType, // 0..21, algorithms 2-6
		NonlinearOutput, // 0..2, algorithms 7-9 and 11
		DelayOutput, // 0..2, algorithm 10
		OutputLevel,
		LowGain,
		MiddleGain,
		HighGain,
		MiddleFrequency,
		MiddleQ,
		ChorusFeedback,
		ChorusRate,
		ChorusDepth,
		PreDelay, // reverb and nonlinear
		ReverbTime,
		HfDamp,
		NonlinearTime,
		GateTime,
		DelayTime,
		DelayFeedback,
		DelayHfDamp,
		InputLevel, // 0..100: INPUT knob; 34 keeps a fully dry signal at its level
		Balance, // 0..100: DIRECT < BALANCE > EFFECT knob
		Count
	};
	constexpr size_t ParamCount = size_t(Param::Count);

	struct ParamRange
	{
		uint16_t min, max, def;
	};
	const ParamRange& paramRange(Param _param);

	enum class Family
	{
		Chorus, // algorithm 1
		Reverb, // 2-6
		Nonlinear, // 7-9, 11
		Delay // 10
	};
	Family family(unsigned _algorithm);
	// Raw APR algorithm field: the firmware splits 0..255 into eleven ranges (ROM table 33e6).
	unsigned algorithmFromRaw(uint8_t _raw);
	uint8_t algorithmToRaw(unsigned _algorithm); // the middle of the range, clear of both neighbours

	class Patch
	{
	public:
		Patch();
		uint16_t operator[](Param _param) const { return m_values[size_t(_param)]; }
		bool set(Param _param, int _value); // clamps; true if the value changed
		sysex::Parameters toApr() const;
		// Takes the values the firmware holds into the functions the APR's algorithm uses. Returns the
		// parameters that changed.
		std::vector<Param> fromApr(const sysex::Parameters& _apr);
		// Takes a memory of the unit: fromApr() with the functions its algorithm leaves unused back at their defaults,
		// so a memory always gives the same patch. The analog settings stay; the unit does not store them either.
		void recall(const sysex::Parameters& _memory);
		bool operator==(const Patch&) const = default;

	private:
		std::array<uint16_t, ParamCount> m_values{};
	};

	// Host program names for the factory memories 1-99 (Rom::factoryMemory): the remarks of Roland's factory sound
	// chart, spelling included ("Pan Richochet", "Test Parametar"), numbered as on the unit.
	std::string_view factoryMemoryName(size_t _memory);

	// Emulator-only SysEx between the editor and the device: f0 7d 35 <command> ... f7, 7-bit clean.
	namespace remote
	{
		constexpr uint8_t Manufacturer = 0x7d, Product = 0x35;
		enum class Command : uint8_t
		{
			SetParam = 0x01, // <param> <value hi> <value lo>
			RequestPatch = 0x02,
			Patch = 0x03, // <value hi> <value lo> per parameter, in Param order
			InputMeter = 0x04 // <lit LEDs 0..6>, device to editor
		};
		struct SetParam
		{
			Param param;
			uint16_t value;
		};
		struct RequestPatch
		{
		};
		struct InputMeter
		{
			uint8_t leds; // 0..6, from -20 to +6
		};
		using Message = std::variant<SetParam, RequestPatch, Patch, InputMeter>;

		sysex::Bytes makeSetParam(Param _param, uint16_t _value);
		sysex::Bytes makeRequestPatch();
		sysex::Bytes makePatch(const Patch& _patch);
		sysex::Bytes makeInputMeter(uint8_t _leds);
		std::optional<Message> parse(std::span<const uint8_t> _message);
	} // namespace remote
} // namespace candyVerbLib
