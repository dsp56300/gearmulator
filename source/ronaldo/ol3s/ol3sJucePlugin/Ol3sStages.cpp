#include "Ol3sStages.h"

#include <array>
#include <cstddef>

namespace ol3sJucePlugin
{
	namespace
	{
		using Stages = std::vector<Ol3sStage>;

		const std::array<Stages, boss::ol3s::kAlgorithmCount> g_stages =
		{{
			/*  0 Hall              */ {{"EQ", 0, 0, 0x0C}},
			/*  1 Room 1            */ {{"EQ", 0, 0, 0x0C}},
			/*  2 Room 2            */ {{"EQ", 0, 0, 0x0C}},
			/*  3 Plate             */ {{"EQ", 0, 0, 0x0C}},
			/*  4 Stereo Reverb     */ {{"EQ", 0, 0, 0x0C}},
			/*  5 Gate Reverb       */ {{"EQ", 0, 0, 0x0C}},
			/*  6 Ambience          */ {{"EQ", 0, 0, 0x0C}},
			/*  7 Simple Delay      */ {{"EQ", 0, 0, 0x0C}},
			/*  8 Mono Delay        */ {{"EQ", 0, 0, 0x0C}},
			/*  9 Modulation Delay  */ {{"EQ", 0, 0, 0x0C}},
			/* 10 Stereo Delay      */ {{"EQ L", 0, 0, 0x32}, {"EQ R", 0, 1, 0x33}},
			/* 11 20 Tap Delay      */ {{"EQ", 0, 0, 0x0C}},
			/* 12 Stereo Chorus     */ {{"EQ", 0, 0, 0x0C}},
			/* 13 Band Chorus       */ {{"EQ", 0, 0, 0x0C}},
			/* 14 Wave Chorus       */ {{"EQ", 0, 0, 0x0C}},
			/* 15 Super Chorus      */ {{"EQ", 0, 0, 0x0C}},
			/* 16 Pitch Shift       */ {{"EQ", 0, 0, 0x0C}},
			/* 17 St. Pitch Shift   */ {{"EQ", 0, 0, 0x0C}},
			/* 18 Stereo Phaser     */ {{"Delay", 0, 0, 0x06}, {"EQ", 0, 1, 0x0C}},
			/* 19 Stereo Flanger    */ {{"EQ", 0, 0, 0x0C}},
			/* 20 Vocoder 1         */ {{"Vocoder", 0, 0, 0x2E}, {"EQ", 0, 1, 0x0C}, {"Delay", 0, 2, 0x06},
			                            {"Chorus", 0, 3, 0x07}, {"Reverb", 0, 4, 0x03}},
			/* 21 Vocoder 2         */ {{"Vocoder", 0, 0, 0x2E}, {"Chorus", 0, 1, 0x07}, {"Reverb", 0, 2, 0x03}},
			/* 22 Keyboard Multi    */ {{"Ring Mod", 0, 0, 0x30}, {"EQ", 0, 1, 0x0C}, {"Pitch Shift", 0, 2, 0x10},
			                            {"Phaser", 0, 3, 0x12}, {"Delay", 0, 4, 0x06}, {"Chorus", 0, 5, 0x07},
			                            {"Reverb", 0, 6, 0x03}},
			/* 23 Rotary Multi      */ {{"OD/Dist", 0, 0, 0x0B}, {"EQ", 0, 1, 0x0C}, {"Rotary", 0, 2, 0x31},
			                            {"Reverb", 0, 3, 0x03}},
			/* 24 Rhodes Multi      */ {{"EQ", 0, 0, 0x0C}, {"Enhancer", 0, 1, 0x0D}, {"Phaser", 0, 2, 0x12},
			                            {"Delay", 0, 3, 0x06}, {"Chorus", 0, 4, 0x07}, {"Pan/Trem", 0, 5, 0x14},
			                            {"Reverb", 0, 6, 0x03}},
			/* 25 Guitar Multi 1    */ {{"Slow Gear", 0, 0, 0x08}, {"Comp/Limiter", 0, 1, 0x09},
			                            {"Auto Wah", 0, 2, 0x0A}, {"OD/Dist", 0, 3, 0x0B}, {"EQ", 0, 4, 0x0C},
			                            {"Enhancer", 0, 5, 0x0D}, {"Amp Sim", 0, 6, 0x0E}, {"Pitch Shift", 0, 7, 0x10},
			                            {"Vibrato", 1, 0, 0x11}, {"Phaser", 1, 1, 0x12}, {"Flanger", 1, 2, 0x13},
			                            {"Delay", 1, 3, 0x06}, {"Chorus", 1, 4, 0x07}, {"Pan/Trem", 1, 5, 0x14},
			                            {"Reverb", 1, 6, 0x03}},
			/* 26 Guitar Multi 2    */ {{"Feedbacker", 0, 0, 0x1C}, {"Comp/Limiter", 0, 1, 0x09},
			                            {"Pitch Shift 1", 0, 2, 0x1A}, {"Pre EQ", 0, 3, 0x19}, {"OD/Dist", 0, 4, 0x0B},
			                            {"EQ", 0, 5, 0x0C}, {"Amp Sim", 0, 6, 0x0E}, {"Pitch Shift 2", 0, 7, 0x1B},
			                            {"Delay", 1, 0, 0x06}, {"Chorus", 1, 1, 0x07}, {"Reverb", 1, 2, 0x03}},
			/* 27 Guitar Multi 3    */ {{"Comp/Limiter", 0, 0, 0x09}, {"Auto Wah", 0, 1, 0x0A},
			                            {"OD/Dist", 0, 2, 0x0B}, {"EQ", 0, 3, 0x0C}, {"Amp Sim", 0, 4, 0x0E},
			                            {"Delay", 0, 5, 0x06}, {"Chorus", 0, 6, 0x07}, {"Reverb", 0, 7, 0x03}},
			/* 28 Guitar Multi 4    */ {{"CH1 Comp/Limiter", 0, 0, 0x1E}, {"CH1 EQ", 0, 1, 0x1F},
			                            {"CH1 Amp Sim", 0, 2, 0x20}, {"CH1 Delay", 0, 3, 0x22},
			                            {"CH1 Chorus", 0, 4, 0x23}, {"CH1 Reverb", 0, 5, 0x24},
			                            {"CH2 OD/Dist", 0, 6, 0x25}, {"CH2 EQ", 0, 7, 0x26},
			                            {"CH2 Amp Sim", 1, 0, 0x27}, {"CH2 Delay", 1, 1, 0x29},
			                            {"CH2 Chorus", 1, 2, 0x2A}, {"CH2 Reverb", 1, 3, 0x2B}},
			/* 29 Bass Multi        */ {{"Slow Gear", 0, 0, 0x08}, {"Comp/Limiter", 0, 1, 0x09},
			                            {"Auto Wah", 0, 2, 0x0A}, {"OD/Dist", 0, 3, 0x0B}, {"EQ", 0, 4, 0x0C},
			                            {"Enhancer", 0, 5, 0x0D}, {"Amp Sim", 0, 6, 0x2F}, {"Pitch Shift", 0, 7, 0x10},
			                            {"Vibrato", 1, 0, 0x11}, {"Phaser", 1, 1, 0x12}, {"Flanger", 1, 2, 0x13},
			                            {"Delay", 1, 3, 0x06}, {"Chorus", 1, 4, 0x07}, {"Pan/Trem", 1, 5, 0x14},
			                            {"Reverb", 1, 6, 0x03}},
			/* 30 Vocal Multi       */ {{"Limiter", 0, 0, 0x2C}, {"De-esser", 0, 1, 0x2D}, {"EQ", 0, 2, 0x0C},
			                            {"Enhancer", 0, 3, 0x0D}, {"Pitch Shift", 0, 4, 0x10}, {"Delay", 0, 5, 0x06},
			                            {"Chorus", 0, 6, 0x07}, {"Reverb", 0, 7, 0x03}},
			/* 31 Guitar Synth      */ {{"Synth", 0, 0, 0x15}, {"Synth EQ", 0, 1, 0x16}, {"Comp/Limiter", 0, 2, 0x09},
			                            {"OD/Dist", 0, 3, 0x0B}, {"EQ", 0, 4, 0x0C}, {"Amp Sim", 0, 5, 0x0E},
			                            {"Delay", 0, 6, 0x06}, {"Chorus", 0, 7, 0x07}, {"Reverb", 1, 0, 0x03}},
			/* 32 Bass Synth        */ {{"Synth", 0, 0, 0x4C}, {"Synth EQ", 0, 1, 0x16}, {"Comp/Limiter", 0, 2, 0x09},
			                            {"OD/Dist", 0, 3, 0x0B}, {"EQ", 0, 4, 0x0C}, {"Amp Sim", 0, 5, 0x2F},
			                            {"Delay", 0, 6, 0x06}, {"Chorus", 0, 7, 0x07}, {"Reverb", 1, 0, 0x03}},
			/* 33 2ch Mixer         */ {{"CH1 EQ", 0, 0, 0x1F}, {"CH2 EQ", 0, 1, 0x26}, {"Delay", 0, 2, 0x06},
			                            {"Chorus", 0, 3, 0x07}, {"Reverb", 0, 4, 0x03}},
			/* 34 Hum Canceler      */ {{"Hum Canceler", 0, 0, 0x34}, {"Noise Supp", 0, 1, 0x0F}},
			/* 35 Vocal Canceler    */ {{"Vocal Canceler", 0, 0, 0x35}, {"EQ", 0, 1, 0x0C}, {"Key Change", 0, 2, 0x36}},
			/* 36 Sampler 1         */ {},
			/* 37 Sampler 2         */ {},
			/* 38 Repeat Play       */ {},
			/* 39 Hall + Room       */ {{"Hall", 0, 0, 0x43}, {"Room", 0, 1, 0x44}},
			/* 40 Reverb + Delay    */ {{"Reverb", 0, 0, 0x03}, {"Delay", 0, 1, 0x06}},
			/* 41 Reverb + Chorus   */ {{"Reverb", 0, 0, 0x03}, {"Chorus", 0, 1, 0x07}},
			/* 42 Reverb + P.Shift  */ {{"Reverb", 0, 0, 0x03}, {"Pitch Shift", 0, 1, 0x10}},
			/* 43 Reverb + Gate Rev */ {{"Reverb", 0, 0, 0x03}, {"Gate Reverb", 0, 1, 0x04}},
			/* 44 Delay + Chorus    */ {{"Delay", 0, 0, 0x06}, {"Chorus", 0, 1, 0x07}},
		}};
	}

	const std::vector<Ol3sStage>& getAlgorithmStages(const boss::ol3s::Algorithm _algorithm)
	{
		static const Stages g_empty;
		const auto index = static_cast<std::size_t>(_algorithm);
		return index < g_stages.size() ? g_stages[index] : g_empty;
	}
}
