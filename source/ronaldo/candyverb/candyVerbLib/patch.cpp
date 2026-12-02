#include "patch.h"

#include <algorithm>

namespace candyVerbLib
{
	using sysex::ParameterId;

	namespace
	{
		constexpr std::array<uint8_t, 11> algorithmStarts{0, 3, 31, 59, 87, 115, 143, 171, 199, 227, 254};

		constexpr std::array<ParamRange, ParamCount> ranges{{
			{0, 10, 1}, // Algorithm
			{0, 21, 2}, // ReverbType: P1
			{0, 2, 0}, // NonlinearOutput
			{0, 2, 0}, // DelayOutput
			{0, 99, 80}, // OutputLevel: the firmware clamps the 7-bit field to 99
			{0, 255, 128}, // LowGain
			{0, 255, 128}, // MiddleGain
			{0, 255, 128}, // HighGain
			{0, 127, 64}, // MiddleFrequency
			{2, 90, 20}, // MiddleQ: the firmware clamps to 2..90
			{0, 255, 128}, // ChorusFeedback
			{0, 255, 128}, // ChorusRate
			{0, 255, 128}, // ChorusDepth
			{0, 255, 64}, // PreDelay
			{0, 255, 128}, // ReverbTime
			{0, 255, 128}, // HfDamp
			{0, 255, 160}, // NonlinearTime
			{0, 255, 128}, // GateTime
			{0, 255, 128}, // DelayTime
			{0, 255, 128}, // DelayFeedback
			{0, 255, 128}, // DelayHfDamp
			{0, 100, 34}, // InputLevel: unity through the dry path (Device's stream reference)
			{0, 100, 50}, // Balance
		}};

		// The APR fields whose meaning depends on the algorithm, and the function each one carries.
		struct Roles
		{
			Param type, preDelay, time, damp;
		};
		std::optional<Roles> roles(const Family _family)
		{
			switch (_family)
			{
			case Family::Reverb: return Roles{Param::ReverbType, Param::PreDelay, Param::ReverbTime, Param::HfDamp};
			case Family::Nonlinear:
				return Roles{Param::NonlinearOutput, Param::PreDelay, Param::NonlinearTime, Param::GateTime};
			case Family::Delay:
				return Roles{Param::DelayOutput, Param::DelayTime, Param::DelayFeedback, Param::DelayHfDamp};
			default: return std::nullopt; // algorithm 1 uses none of them
			}
		}

		// Fields with one meaning in every algorithm.
		constexpr std::array<std::pair<ParameterId, Param>, 9> fixedFields{{
			{ParameterId::OutputLevel, Param::OutputLevel},
			{ParameterId::LowGain, Param::LowGain},
			{ParameterId::MiddleGain, Param::MiddleGain},
			{ParameterId::HighGain, Param::HighGain},
			{ParameterId::MiddleFrequency, Param::MiddleFrequency},
			{ParameterId::MiddleQ, Param::MiddleQ},
			{ParameterId::ChorusFeedback, Param::ChorusFeedback},
			{ParameterId::ChorusRate, Param::ChorusRate},
			{ParameterId::ChorusDepth, Param::ChorusDepth},
		}};

		constexpr std::array<std::string_view, sysex::MemoryCount> factoryNames{{
			"01 Natural Reverb",
			"02 Concert Hall",
			"03 Cathedral",
			"04 Bright Room",
			"05 Space",
			"06 Plate",
			"07 Total Balance",
			"08 Hard Gate",
			"09 Reverse Gate",
			"10 Pan Richochet",
			"11 Panning Bounce",
			"12 Chorus",
			"13 Flange",
			"14 Pan Slaps",
			"15 Chorus Reverb 1",
			"16 Chorus Reverb 2",
			"17 Flanged Non Linear",
			"18 Bi Phaser",
			"19 Spinners",
			"20 Flanged Infinite",
			"21 Rise & Fall",
			"22 Sublimation",
			"23 Sax",
			"24 Snare",
			"25 Piano",
			"26 Guitar",
			"27 Muted Guitar",
			"28 Bass",
			"29 Voice",
			"30 Concert Hall #1",
			"31 Concert Hall #2",
			"32 Long Hall",
			"33 Almost Infinite",
			"34 Auditorium",
			"35 Plate #2",
			"36 Predelay Long Hall",
			"37 Small Panning Room",
			"38 Small #1 Bright Room",
			"39 Large #1 Bright Room",
			"40 Tiled Room",
			"41 Bright Dome",
			"42 Kitchen #1",
			"43 Kitchen #2",
			"44 Pan Gate #1",
			"45 Long Gate",
			"46 Pan Gate #2",
			"47 Dense Gate #1",
			"48 Modulated Gate",
			"49 Modulated Pan Gate",
			"50 Non linear Rm",
			"51 Pan Slaps #1",
			"52 Panning Delay #1",
			"53 Echo #1",
			"54 Stereo Filtered Delay",
			"55 EQ'd Slap",
			"56 1 Second Pan Echo",
			"57 Chorus 2",
			"58 Tremolo Leslie",
			"59 Harmonized Honky Tonk",
			"60 Chorus 3",
			"61 Flange #2",
			"62 Flange + Double",
			"63 Chorus + Double #1",
			"64 Flange Small Room 1",
			"65 Chorus + Long Hall 1",
			"66 Chorused Long Hall",
			"67 Tremolo Room",
			"68 Flange + Big Room",
			"69 Chorus + Long Hall 2",
			"70 Harmonized Large Room",
			"71 Chorused Pan Gate",
			"72 Flanged Pan Gate",
			"73 Regeneration Reverse Pan",
			"74 Flanged Non Linear Pan",
			"75 Chorused Gate",
			"76 Chorused #1 Non linear room",
			"77 Chorused #2 Non linear room",
			"78 Reverse Bounce 1",
			"79 Panning Bounce Gate",
			"80 Reverse Bounce 2",
			"81 Inverse Room 1",
			"82 Inverse Room 2",
			"83 Panning Inverse Room 1",
			"84 Panning Inverse Room 2",
			"85 Chorus & Panning Delay 1",
			"86 Chorus & Stereo Slaps",
			"87 Vibrato & Echo",
			"88 Slow Chorus Echo",
			"89 Thick Chorus & 1 sec Pan Echoes",
			"90 Flanging & 2 sec Echo",
			"91 Chorus & 120 BPM Pan Echo",
			"92 Metallic Tank #1",
			"93 Metallic Tank #2",
			"94 Special Room #2",
			"95 Special #1",
			"96 Phased Long room",
			"97 Delay Flanged & Phased long room",
			"98 Modulated Phased room",
			"99 Test Parametar",
		}};
	} // namespace

	const ParamRange& paramRange(const Param _param) { return ranges[size_t(_param)]; }

	Family family(const unsigned _algorithm)
	{
		if (_algorithm == 0)
			return Family::Chorus;
		if (_algorithm <= 5)
			return Family::Reverb;
		return _algorithm == 9 ? Family::Delay : Family::Nonlinear;
	}

	unsigned algorithmFromRaw(const uint8_t _raw)
	{
		unsigned i = 0;
		while (i + 1 < algorithmStarts.size() && _raw >= algorithmStarts[i + 1])
			++i;
		return i;
	}

	uint8_t algorithmToRaw(const unsigned _algorithm)
	{
		const auto i = std::min<size_t>(_algorithm, algorithmStarts.size() - 1);
		const unsigned end = i + 1 < algorithmStarts.size() ? algorithmStarts[i + 1] - 1u : 255u;
		return uint8_t((algorithmStarts[i] + end) / 2);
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

	sysex::Parameters Patch::toApr() const
	{
		sysex::Parameters apr;
		const auto algorithm = (*this)[Param::Algorithm];
		apr.set(ParameterId::Algorithm, algorithmToRaw(algorithm));
		for (const auto& [field, param] : fixedFields)
			apr.set(field, (*this)[param]);
		// Algorithm 1 ignores the four shared fields; send the reverb set so a later switch starts there.
		const auto r = roles(family(algorithm)).value_or(Roles{Param::ReverbType, Param::PreDelay, Param::ReverbTime, Param::HfDamp});
		apr.set(ParameterId::ReverbSelection, (*this)[r.type]);
		apr.set(ParameterId::PreDelay, (*this)[r.preDelay]);
		apr.set(ParameterId::ReverbTime, (*this)[r.time]);
		apr.set(ParameterId::HfDamp, (*this)[r.damp]);
		return apr;
	}

	std::vector<Param> Patch::fromApr(const sysex::Parameters& _apr)
	{
		std::vector<Param> changed;
		const auto take = [&](const Param _param, const unsigned _value)
		{
			if (set(_param, int(_value)))
				changed.push_back(_param);
		};
		const auto algorithm = algorithmFromRaw(_apr[ParameterId::Algorithm]);
		take(Param::Algorithm, algorithm);
		for (const auto& [field, param] : fixedFields)
			take(param, _apr[field]);
		if (const auto r = roles(family(algorithm)))
		{
			take(r->type, _apr[ParameterId::ReverbSelection]);
			take(r->preDelay, _apr[ParameterId::PreDelay]);
			take(r->time, _apr[ParameterId::ReverbTime]);
			take(r->damp, _apr[ParameterId::HfDamp]);
		}
		return changed;
	}

	void Patch::recall(const sysex::Parameters& _memory)
	{
		for (size_t i = 0; i < size_t(Param::InputLevel); ++i)
			m_values[i] = ranges[i].def;
		fromApr(_memory);
	}

	std::string_view factoryMemoryName(const size_t _memory)
	{
		return _memory < factoryNames.size() ? factoryNames[_memory] : std::string_view{};
	}

	namespace remote
	{
		namespace
		{
			sysex::Bytes header(const Command _command)
			{
				return {0xf0, Manufacturer, Product, uint8_t(_command)};
			}
		} // namespace

		sysex::Bytes makeSetParam(const Param _param, const uint16_t _value)
		{
			auto result = header(Command::SetParam);
			result.insert(result.end(), {uint8_t(_param), uint8_t((_value >> 7) & 0x7f), uint8_t(_value & 0x7f), 0xf7});
			return result;
		}

		sysex::Bytes makeRequestPatch()
		{
			auto result = header(Command::RequestPatch);
			result.push_back(0xf7);
			return result;
		}

		sysex::Bytes makePatch(const Patch& _patch)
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

		sysex::Bytes makeInputMeter(const uint8_t _leds)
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
				if (_message.size() == 5 + 2 * ParamCount)
				{
					Patch patch;
					for (size_t i = 0; i < ParamCount; ++i)
						patch.set(Param(i), value(4 + 2 * i));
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
} // namespace candyVerbLib
