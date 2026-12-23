#include "novaControlPresets.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "jucePluginLib/controller.h"

#include "novaLib/novadumplayout.h"
#include "novaLib/novamiditypes.h"
#include "novaLib/novaparam.h"
#include "novaLib/novaparams.h"
#include "novaLib/novastate.h"

#include "synthLib/midiTypes.h"

namespace novaJucePlugin
{
	namespace
	{
		// Nova Control's parameter names and ours. A # stands for 1 up to the count: the oscillators, envelopes, LFOs
		// and ring modulators share their names but the number. Not listed, and left at the init program's values:
		// what belongs to a part of a performance or to the MIDI setup, and the few names that do not tell which of
		// our parameters they are (Unison, Unison mode, Program mode, OSC mode, FX Pass to effects, Arp gate time,
		// Arp fill in, Arp velocity, ATouch->F.Width amt, ATouch->Width LFO2 amt).
		struct Name
		{
			const char* novaControl;
			const char* ours;
			int count;
		};

		constexpr Name g_names[] =
		{
			{"OSC# Mix Level",				"Osc#MixLevel",						3},
			{"OSC# Octave",					"Osc#Octave",						3},
			{"OSC# Semitone",				"Osc#Semitone",						3},
			{"OSC# Fine Tune",				"Osc#FineTune",						3},
			{"OSC# Formant Width",			"Osc#SyncFormantWidth",				3},
			{"OSC# Sync Skew",				"Osc#SyncSkew",						3},
			{"OSC# Sync Key Follow",		"Osc#KeySync",						3},
			{"OSC# Soften",					"Osc#Soften",						3},
			{"OSC# Width",					"Osc#PulseWidth",					3},
			{"OSC# MWheel LFO1 Amt",		"Osc#WhLFO1Intensity",				3},
			{"OSC# Pitch Bend Range",		"Osc#BendRange",					3},
			{"OSC# Sync Level",				"Osc#Sync",							3},
			{"OSC# Pitch Level",			"Osc#ManKnobPitch",					3},
			{"OSC# Shape",					"Osc#Type",							3},
			{"OSC# LFO1->Mix",				"Osc#ModKnobLFO1Mix",				3},
			{"OSC# LFO2->Mix",				"Osc#ModKnobLFO2Mix",				3},
			{"OSC# Env2->Mix",				"Osc#MixEnv2",						3},
			{"OSC# Env3->Mix",				"Osc#ModKnobEnv3Mix",				3},
			{"OSC# MWh->Mix",				"Osc#ModKnobWhMix",					3},
			{"OSC# LFO1->Pitch",			"Osc#PitchLFO1",					3},
			{"OSC# LFO2->Pitch",			"Osc#ModKnobLFO2Pitch",				3},
			{"OSC# Env2->Pitch",			"Osc#PitchEnv2",					3},
			{"OSC# Env3->Pitch",			"Osc#PitchEnv3",					3},
			{"OSC# MWh->Pitch",				"Osc#ModKnobWhPitch",				3},
			{"OSC# LFO1->Width",			"Osc#WidthLFO1",					3},
			{"OSC# LFO2->Width",			"Osc#WidthLFO2",					3},
			{"OSC# Env2->Width",			"Osc#WidthEnv2",					3},
			{"OSC# Env3->Width",			"Osc#ModKnobEnv3Width",				3},
			{"OSC# MWh->Width",				"Osc#ModKnobWhWidth",				3},
			{"OSC# LFO1->Sync",				"Osc#SyncLFO1",						3},
			{"OSC# LFO2->Sync",				"Osc#ModKnobLFO2Sync",				3},
			{"OSC# Env2->Sync",				"Osc#SyncEnv2",						3},
			{"OSC# Env3->Sync",				"Osc#ModKnobEnv3Sync",				3},
			{"OSC# MWh->Sync",				"Osc#ModKnobWhSync",				3},
			{"OSC# LFO1->Soften",			"Osc#ModKnobLFO1Hardness",			3},
			{"OSC# LFO2->Soften",			"Osc#ModKnobLFO2Hardness",			3},
			{"OSC# Env2->Soften",			"Osc#SoftenEnv2",					3},
			{"OSC# Env3->Soften",			"Osc#ModKnobEnv3Hardness",			3},
			{"OSC# MWh->Soften",			"Osc#ModKnobWhHardness",			3},
			{"ATouch->OSC# LFO1 amt",		"Osc#AftertouchLFO1Intensity",		3},

			{"Noise Mix Level",				"NoiseMixLevel",					1},
			{"Noise Soften",				"NoiseSoften",						1},
			{"Noise LFO1->Mix",				"NoiseModKnobLFO1Mix",				1},
			{"Noise LFO2->Mix",				"NoiseModKnobLFO2Mix",				1},
			{"Noise Env2->Mix",				"NoiseMixEnv2",						1},
			{"Noise Env3->Mix",				"NoiseModKnobEnv3Mix",				1},
			{"Noise MWh->Mix",				"NoiseModKnobWhMix",				1},
			{"Noise LFO1->Soften",			"NoiseModKnobLFO1Hardness",			1},
			{"Noise LFO2->Soften",			"NoiseModKnobLFO2Hardness",			1},
			{"Noise Env2->Soften",			"NoiseModKnobEnv2Hardness",			1},
			{"Noise Env3->Soften",			"NoiseModKnobEnv3Hardness",			1},
			{"Noise MWh->Soften",			"NoiseModKnobWhHardness",			1},

			{"OSC #*3 Mix Level",			"RingMod#x3MixLevel",				2},
			{"#*3 LFO1->Mix",				"ModKnobLFO1Mix#x3",				2},
			{"#*3 LFO2->Mix",				"ModKnobLFO2Mix#x3",				2},
			{"#*3 Env2->Mix",				"ModKnobEnv2Mix#x3",				2},
			{"#*3 Env3->Mix",				"ModKnobEnv3Mix#x3",				2},
			{"#*3 MWh->Mix",				"ModKnobWhMix#x3",					2},

			{"Part volume",					"PartProgramVolume",				1},

			{"Filter CutOff",				"FilterCutoffFreq",					1},
			{"Filter Resonance",			"FilterResonance",					1},
			{"Filter Overdrive",			"FilterOverdrive",					1},
			{"Special Type F.Width",		"SpecialFilterWidth",				1},
			{"Filter key tracking",			"FilterTracking",					1},
			{"Filter Q.Norm amount",		"FilterQNormalise",					1},
			{"Filter width",				"FilterSlope",						1},
			{"Filter type",					"FilterType",						1},
			{"CutOff LFO1 mod",				"FilterFreqLFO1",					1},
			{"CutOff LFO2 mod",				"FilterFreqLFO2",					1},
			{"CutOff Env2 mod",				"FilterFreqEnv2",					1},
			{"CutOff Env3 mod",				"FilterFreqEnv3",					1},
			{"CutOff MWh mod",				"FilterModKnobWhFrequency",			1},
			{"CutOff MWh LFO2 mod",			"FilterFrequencyWhLFO2Intensity",	1},
			{"Reso LFO1 mod",				"FilterResLFO1",					1},
			{"Reso LFO2 mod",				"FilterResLFO2",					1},
			{"Reso Env2 mod",				"FilterResEnv2",					1},
			{"Reso Env3 mod",				"FilterResEnv3",					1},
			{"Reso MWh mod",				"FilterModKnobWhResonance",			1},
			{"Reso MWh LFO2 mod",			"FilterResonanceWhLFO2Intensity",	1},
			{"ATouch->CutOff amt",			"FilterAftertouchFrequency",		1},
			{"ATouch->CutOff LFO2 amt",		"FilterFrequencyAftertouchLFO2Intensity", 1},

			{"Env# attack",					"Env#Attack",						3},
			{"Env# decay",					"Env#Decay",						3},
			{"Env# sustain",				"Env#Sustain",						3},
			{"Env# release",				"Env#Release",						3},
			{"Env# velocity",				"Env#Velocity",						3},
			{"Env2 delay",					"Env2Delay",						1},
			{"Env3 delay",					"Env3Delay",						1},
			{"Env1 MWh amt",				"Env1Wh",							1},
			{"Env1 ATouch amt",				"Env1Aftertouch",					1},
			{"Env1-3 triggering",			"EnvsTriggering",					1},
			{"Constant gate",				"ConstantGate",						1},
			{"DCO/VCO mode",				"VCODrift",							1},

			{"LFO# Speed",					"LFO#Speed",						2},
			{"LFO# Delay",					"LFO#Delay",						2},
			{"LFO# MWh speed mod",			"LFO#SpeedWhDepth",					2},
			{"LFO# Offset amount",			"LFO#Offset",						2},
			{"LFO# Env3 speed mod",			"LFO#SpeedEnv3",					2},
			{"LFO# AT speed mod",			"LFO#SpeedAftertouchDepth",			2},
			{"LFO# Shape",					"LFO#Type",							2},
			{"LFO# Triggering",				"LFO#Trigger",						2},
			{"LFO# Delay trigger",			"LFO#DelayTrigger",					2},
			{"LFO# Sync",					"LFO#Sync",							2},
			{"LFO# Range",					"LFO#Range",						2},

			{"Delay send",					"DelaySendLevel",					1},
			{"Delay wheel amt",				"DelayModWheelDepth",				1},
			{"Delay HF damp",				"DelayHFDamp",						1},
			{"Delay stereo width",			"DelayWidth",						1},
			{"Delay time",					"DelayTime",						1},
			{"Delay sync",					"DelaySync",						1},
			{"Delay ratio",					"DelayRatio",						1},
			{"Delay feedback",				"DelayFeedback",					1},
			{"Chorus send",					"ChorusSendLevel",					1},
			{"Chorus wheel amt",			"ChorusModWheelDepth",				1},
			{"Chorus mod depth",			"ChorusModDepth",					1},
			{"Chorus feedback",				"ChorusFeedback",					1},
			{"Chorus speed",				"ChorusSpeed",						1},
			{"Chorus type",					"ChorusType",						1},
			{"Reverb send",					"ReverbSendLevel",					1},
			{"Reverb wheel amt",			"ReverbModWheelDepth",				1},
			{"Reverb decay",				"ReverbDecay",						1},
			{"Reverb HF damp",				"ReverbHFDamp",						1},
			{"Reverb type",					"ReverbType",						1},
			{"FX Comb frequency",			"CombFilterFrequency",				1},
			{"FX Comb boost",				"CombFilterBoost",					1},
			{"FX EQ Bass",					"EQBass",							1},
			{"FX EQ Treble",				"EQTreble",							1},
			{"FX Distortion MWh amt",		"DistortionModWheelDepth",			1},
			{"FX Distortion amt",			"DistortionLevel",					1},
			{"Pan effect depth",			"PanningDepth",						1},
			{"FX pan speed",				"PanningSpeed",						1},
			{"FX pan type",					"PanType",							1},
			{"Pan",							"Pan",								1},
			{"FX Config morph",				"EffectsConfigMorphAmount",			1},
			{"FX Config",					"FxOrder",							1},
			{"FX dry level",				"EffectsDryLevel",					1},

			{"Glide type",					"GlideType",						1},
			{"Potra type",					"PortamentoType",					1},
			{"Porta mode",					"PortamentoGlide",					1},
			{"Poly mode",					"PolyMode",							1},
			{"Portamento time",				"PortamentoTime",					1},

			{"Arp",							"ArpEnabled",						1},
			{"Arp speed (bpm)",				"ArpSpeed",							1},
			{"Arp latch",					"ArpLatch",							1},
			{"Arp latch type",				"ArpLatchType",						1},
			{"Arp constant pitch",			"ArpConstantPitch",					1},
			{"Arp output ranging",			"ArpOutputRanging",					1},
			{"Arp sync",					"ArpSync",							1},
			{"Arp octave range",			"ArpOctaveRange",					1},
			{"Arp quantize",				"ArpQuantize",						1},
			{"Arp key reset",				"ArpKeysync",						1},
			{"Arp pattern bank",			"ArpPatternBank",					1},
			{"Arp pattern no.",				"ArpPatternSelect",					1},
			{"Arp realtime transpose",		"ArpRealtimeTranspose",				1},
		};

		// Where a program starts that sets nothing: the parameters whose neutral value is not the default of their
		// description. A # stands for 1 up to the count, as above
		struct StartValue
		{
			const char* name;
			uint8_t value;
			int count;
		};

		constexpr StartValue g_startValues[] =
		{
			// signed amounts, 64 is none
			{"Osc#SyncSkew",				64,		3},
			{"FilterOverdriveCurve",		64,		1},
			{"SpecialFilterWidth",			64,		1},
			{"Env#Velocity",				64,		3},
			{"Env#KeyTracking",				64,		3},
			{"Env#LevelTrack",				64,		3},
			{"KbdTranspose",				64,		1},
			{"ChorusLFOWave",				64,		1},
			{"ChorusInertia",				64,		1},
			{"ChorusFeedback",				64,		1},
			{"ChorusModWheelDepth",			64,		1},
			{"DistortionOutputLevel",		64,		1},
			{"CombFilterFrequency",			64,		1},
			{"CombFilterBoost",				64,		1},
			{"CombFilterDepth",				64,		1},
			{"CombFilterSpread",			64,		1},
			{"ReverbModWheelDepth",			64,		1},
			{"DelayModWheelDepth",			64,		1},
			{"EQBass",						64,		1},
			{"EQTreble",					64,		1},

			// all of it: an envelope that holds its sustain level, effects as wide as they get
			{"Osc#SyncFormantWidth",		127,	3},
			{"Env#SustainTime",				127,	3},
			{"ChorusStereoWidth",			127,	1},
			{"DelayWidth",					127,	1},

			// notes, 60 is the middle C
			{"Env#LevelNote",				60,		3},
			{"DrumMapDetune",				60,		1},
			{"ArpTransAreaLo",				36,		1},
			{"ArpTransAreaHi",				60,		1},
			{"ArpTransAreaTune",			76,		1},

			{"Osc#Type",					1,		3},	// saw
			{"Polyphony",					2,		1},	// poly
			{"ArpEnabled",					1,		1},	// off
			{"ArpFillInNoteOrdering",		1,		1},
			{"DistortionGainCompensation",	112,	1},
			{"ReverbEarlyRefLevel",			6,		1},
			{"ChorusSpeed2",				60,		1},
			{"CombFilterSpeed",				30,		1},
		};

		std::string replaceHash(std::string _s, const int _number)
		{
			std::replace(_s.begin(), _s.end(), '#', static_cast<char>('0' + _number));
			return _s;
		}

		const std::map<std::string, std::string>& getNames()
		{
			static const std::map<std::string, std::string> names = []
			{
				std::map<std::string, std::string> m;
				for(const auto& n : g_names)
				{
					for(int i = 1; i <= n.count; ++i)
					{
						m.emplace(replaceHash(n.novaControl, i), replaceHash(n.ours, i));
					}
				}
				return m;
			}();
			return names;
		}

		std::vector<std::string> split(const std::string& _s, const char _delimiter)
		{
			std::vector<std::string> out;
			size_t start = 0;
			while(true)
			{
				const auto end = _s.find(_delimiter, start);
				out.push_back(_s.substr(start, end == std::string::npos ? std::string::npos : end - start));
				if(end == std::string::npos)
					return out;
				start = end + 1;
			}
		}

		// As the editor sends a value, see Controller::sendParameterChange: Reverb Type shares its controller with Early Ref
		// Level, and the two Delay Ratios with one tap off have no controller
		void applyValue(nova::State& _state, const uint32_t _paramIndex, const std::string& _name, const uint8_t _value)
		{
			if(_name == "ReverbType" || _name == "ReverbEarlyRefLevel")
			{
				const auto old = _state.readFxByte(0, 269);
				const auto byte = _name == "ReverbType" ? (old & 0x07) | (_value & 0x0f) << 3 : (old & 0x78) | (_value & 0x07);
				_state.applyControlChange(0, static_cast<uint8_t>(nova::MidiController::ReverbTypeEarlyRefLevel), static_cast<uint8_t>(byte));
				return;
			}
			if(_name == "DelayRatio" && _value >= 11)
			{
				_state.modifyAndGetDump(nova::DumpTarget::ProgMain, 0, 281, 0xff, 0, _value == 11 ? 107 : 108);
				return;
			}

			const auto& param = nova::getSingleParam(_paramIndex - 1);
			if(!param.isValid())
			{
				// no controller, it is in the dump only
				size_t count = 0;
				const auto* fields = nova::getProgramLayout(count);
				for(size_t i = 0; i < count; ++i)
				{
					const auto& f = fields[i];
					if(_name == f.name)
						_state.modifyAndGetDump(f.target, 0, f.offset, f.mask, f.shift, _value);
				}
				return;
			}

			std::vector<synthLib::SMidiEvent> events;
			param.toEvents(events, _value);
			for(const auto& e : events)
				_state.applyControlChange(e.a & 0x0f, e.b, e.c);
		}

		// The program the values of a file are applied to
		nova::State createInitProgram(const pluginLib::Controller& _controller)
		{
			nova::State state;

			const auto addDump = [&state](const nova::SysexMessageType _type, const size_t _size)
			{
				synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor);
				ev.sysex =
				{
					0xf0, nova::Sysex::ManufacturerA, nova::Sysex::ManufacturerB, nova::Sysex::ManufacturerC, nova::Sysex::NovaFamily,
					static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00, static_cast<uint8_t>(_type),
					static_cast<uint8_t>(nova::SysexBuffer::AutoDetect)
				};
				ev.sysex.resize(_size, 0);
				ev.sysex.back() = 0xf7;
				state.receive(ev);
			};
			addDump(nova::SysexMessageType::ProgramDumpToBuffer, nova::Sysex::ProgramMainSysexSize);
			addDump(nova::SysexMessageType::ProgramDumpExtended, nova::Sysex::ProgramExtSysexSize);

			const auto& descriptions = _controller.getParameterDescriptions().getDescriptions();
			for(uint32_t i = 1; i <= nova::getSingleParamCount() && i < descriptions.size(); ++i)
				applyValue(state, i, descriptions[i].name, static_cast<uint8_t>(descriptions[i].defaultValue));

			for(const auto& v : g_startValues)
			{
				for(int i = 1; i <= v.count; ++i)
				{
					const auto name = replaceHash(v.name, i);
					const auto index = _controller.getParameterIndexByName(name);
					if(index != pluginLib::Controller::InvalidParameterIndex && index >= 1)
						applyValue(state, index, name, v.value);
				}
			}

			return state;
		}

		// "0.559055": the files are written with a decimal point whatever the locale, so they are read without one
		bool parseUnit(const std::string& _s, double& _value)
		{
			double value = 0.0;
			double scale = 1.0;
			bool fraction = false;
			bool digits = false;
			for(const auto c : _s)
			{
				if(c == '.' && !fraction)
				{
					fraction = true;
				}
				else if(c >= '0' && c <= '9')
				{
					digits = true;
					if(fraction)
						scale *= 0.1;
					value = fraction ? value + (c - '0') * scale : value * 10.0 + (c - '0');
				}
				else if(c != ' ')
				{
					return false;
				}
			}
			_value = value;
			return digits && value <= 1.0;
		}
	}

	bool parseNovaControlPresets(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data,
		const pluginLib::Controller& _controller)
	{
		constexpr char header[] = "Preset Table Format";

		std::string text(_data.begin(), _data.end());
		if(text.compare(0, 3, "\xef\xbb\xbf") == 0)
			text.erase(0, 3);
		if(text.compare(0, sizeof(header) - 1, header) != 0)
			return false;

		auto lines = split(text, '\n');
		for(auto& l : lines)
		{
			if(!l.empty() && l.back() == '\r')
				l.pop_back();
		}

		// The program names head the columns after the name and the type of the parameters
		size_t row = 0;
		while(row < lines.size() && lines[row].compare(0, 10, "Parameter\t") != 0)
			++row;
		if(row >= lines.size())
			return false;

		const auto programNames = split(lines[row], '\t');
		const auto& names = getNames();
		const auto init = createInitProgram(_controller);
		bool found = false;

		for(size_t column = 2; column < programNames.size(); ++column)
		{
			// The values are applied to an init program as the editor's edits are, which knows how each of them is
			// stored in a program
			auto state = init;
			std::set<std::string> done;

			for(size_t r = row + 1; r < lines.size(); ++r)
			{
				const auto cells = split(lines[r], '\t');
				if(column >= cells.size())
					continue;

				// A name that comes twice names something else the second time
				if(!done.insert(cells[0]).second)
					continue;

				const auto it = names.find(cells[0]);
				double value;
				if(it == names.end() || !parseUnit(cells[column], value))
					continue;

				const auto index = _controller.getParameterIndexByName(it->second);
				if(index == pluginLib::Controller::InvalidParameterIndex || index < 1 || index > nova::getSingleParamCount())
					continue;

				// Every value is a step of the parameter's range. One that is not belongs to a parameter of another
				// range, which is not this one
				const auto& range = _controller.getParameterDescriptions().getDescriptions()[index].range;
				const double steps = value * range.getLength();
				const auto step = std::lround(steps);
				if(std::fabs(steps - static_cast<double>(step)) > 0.02)
					continue;
				const auto v = static_cast<uint8_t>(range.getStart() + step);

				applyValue(state, index, it->second, v);
			}

			auto dump = state.createProgramDump(0);
			if(dump.size() < nova::Sysex::ProgramMainSysexSize)
				continue;

			// The mark of the current program format, a program without it would have some of its values converted. See
			// Rom::appendProgramDumps
			dump[nova::Sysex::ProgramDataStart + 238] |= 0x40;
			dump[nova::Sysex::ProgramDataStart + 249] |= 0x04;
			// No parameter either, and a program without these bits is silent
			dump[nova::Sysex::ProgramDataStart + 275] |= 0x24;

			nova::writeName(dump.data(), dump.size(), nova::Sysex::ProgramDataStart, programNames[column]);

			_results.emplace_back(dump.begin(), dump.end());
			found = true;
		}

		return found;
	}
}
