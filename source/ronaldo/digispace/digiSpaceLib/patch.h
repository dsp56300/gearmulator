#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace digiSpaceLib
{
	// The plugin's view of the unit. The mode plus the five knobs determine every DSP upload: recalling any
	// memory of a mode and then setting the knobs gives the same state as its panel settings.
	enum class Param : uint8_t
	{
		Mode, // 0..4 = SECHO-1, SECHO-2, SECHO-3, RECHO-1, RECHO-2
		Warmth, // the five knobs as their pots' ADC readings, 0..1023; the firmware displays knobDisplay()
		EchoLevel,
		RepeatRate,
		Intensity,
		Reverb,
		InputLevel, // 0..100: level trim ahead of LINE IN (not on the unit); 34 leaves the level alone
		Balance, // 0..100: direct/effect balance (the unit's DIRECT switch: 50 is on, 100 is CANCEL)
		Count
	};
	constexpr size_t ParamCount = size_t(Param::Count);
	constexpr size_t KnobCount = 5;
	constexpr size_t ModeCount = 5;
	constexpr uint16_t KnobMax = 1023;

	struct ParamRange
	{
		uint16_t min, max, def;
	};
	const ParamRange& paramRange(Param _param);
	// The ADC channel a knob (Param::Warmth + n) is wired to.
	unsigned knobChannel(size_t _knob);
	// The firmware's knob handlers return early in some modes.
	bool knobActive(size_t _knob, unsigned _mode);
	// The 0..99 value the firmware shows for an ADC reading (31e5), and the smallest reading that shows it.
	constexpr uint16_t knobDisplay(const unsigned _adc) { return uint16_t((_adc > KnobMax ? KnobMax : _adc) * 25 / 256); }
	constexpr uint16_t knobAdc(const unsigned _display) { return uint16_t(((_display > 99 ? 99 : _display) * 256 + 24) / 25); }
	// First SECHO tap for a REPEAT RATE reading at the nominal 32 kHz clock; WARMTH still modulates that clock.
	uint16_t repeatDelaySamples(unsigned _adc);

	class Patch
	{
	public:
		Patch();
		uint16_t operator[](Param _param) const { return m_values[size_t(_param)]; }
		bool set(Param _param, int _value); // clamps; true if the value changed
		bool operator==(const Patch&) const = default;

	private:
		std::array<uint16_t, ParamCount> m_values{};
	};

	// Emulator-only SysEx between the editor and the device: f0 7d 33 <command> ... f7. The RE-3 itself has no
	// SysEx; the device translates these into the knob and program change inputs the firmware reads.
	namespace remote
	{
		using Bytes = std::vector<uint8_t>;
		constexpr uint8_t Manufacturer = 0x7d, Product = 0x33;
		enum class Command : uint8_t
		{
			SetParam = 0x01, // <param> <value hi> <value lo>
			RequestPatch = 0x02,
			LegacyPatch = 0x03, // as Patch, with the knobs as their 0..99 display values (saved before 0x05)
			InputMeter = 0x04, // <lit LEDs 0..6>, device to editor
			Patch = 0x05 // <value hi> <value lo> per parameter, in Param order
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
			uint8_t leds; // 0..6, from -6 to +12
		};
		using Message = std::variant<SetParam, RequestPatch, Patch, InputMeter>;

		Bytes makeSetParam(Param _param, uint16_t _value);
		Bytes makeRequestPatch();
		Bytes makePatch(const Patch& _patch);
		Bytes makeInputMeter(uint8_t _leds);
		std::optional<Message> parse(std::span<const uint8_t> _message);
	} // namespace remote
} // namespace digiSpaceLib
