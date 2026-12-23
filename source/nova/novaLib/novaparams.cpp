#include "novaparams.h"

#include "novaparam.h"

namespace nova
{
	uint8_t bendRangeDumpBias(const std::string_view _name)
	{
		// See novaparams.h: OscN bend-range dump byte = paramValue + 52 (signed semitone, 0x40-centered),
		// not the packed-NRPN selector base. 66 is the +2 default.
		if(_name == "Osc1BendRange" || _name == "Osc2BendRange" || _name == "Osc3BendRange")
			return 52;
		return 0;
	}

	static constexpr Param g_invalidParam(MidiController::None);

	static constexpr Param g_singleParams[] =
	{
		// Osc1
		{"Osc1Type", PackedNRPN0::Osc1SquareWave, PackedNRPN0::Osc1DoubleSawWave},
		{"Osc1Octave", PackedNRPN0::Osc1OctaveMinus2, PackedNRPN0::Osc1OctavePlus2},
		{"Osc1Semitone", PackedNRPN0::Osc1SemitoneTuneMinus12, PackedNRPN0::Osc1SemitoneTunePlus12},
		{MidiController::Osc1FineTune},

		{MidiController::Osc1MixLevel},
		{MidiController::Osc1MixEnv2},
	    {NRPN::Osc1ModKnobEnv3Mix},
	    {NRPN::Osc1ModKnobLFO1Mix},
	    {NRPN::Osc1ModKnobLFO2Mix},
	    {NRPN::Osc1ModKnobWhMix},

		{MidiController::Osc1PitchEnv2},
		{MidiController::Osc1PitchEnv3},
		{MidiController::Osc1PitchLFO1},
	    {NRPN::Osc1ModKnobLFO2Pitch},
	    {NRPN::Osc1ModKnobWhPitch},
	    {NRPN::Osc1ManKnobPitch},

		{MidiController::Osc1PulseWidth},
		{MidiController::Osc1WidthEnv2},
		{MidiController::Osc1WidthLFO1},
		{MidiController::Osc1WidthLFO2},
		{NRPN::Osc1ModKnobEnv3Width},
	    {NRPN::Osc1ModKnobWhWidth},

	    {NRPN::Osc1ModKnobEnv3Sync},
	    {NRPN::Osc1ModKnobLFO2Sync},
	    {NRPN::Osc1ModKnobWhSync},

	    {NRPN::Osc1ModKnobEnv3Hardness},
	    {NRPN::Osc1ModKnobLFO1Hardness},
	    {NRPN::Osc1ModKnobLFO2Hardness},
	    {NRPN::Osc1ModKnobWhHardness},

		{NRPN::Osc1WhLFO1Intensity},
	    {NRPN::Osc1AftertouchLFO1Intensity},

		{MidiController::Osc1Sync},
	    {MidiController::Osc1SyncEnv2},
	    {MidiController::Osc1SyncLFO1},
		{NRPN::Osc1KeySync},
	    {NRPN::Osc1SyncSkew},
	    {NRPN::Osc1SyncFormantWidth},

		{MidiController::Osc1Soften},
		{MidiController::Osc1SoftenEnv2},

		{"Osc1BendRange", PackedNRPN84::Osc1PitchBendRangeMinus12, PackedNRPN84::Osc1PitchBendRange12},

		// Osc2
		{"Osc2Type", PackedNRPN0::Osc2SquareWave, PackedNRPN0::Osc2DoubleSawWave},
		{"Osc2Octave", PackedNRPN0::Osc2OctaveMinus2, PackedNRPN0::Osc2OctavePlus2},
		{"Osc2Semitone", PackedNRPN0::Osc2SemitoneTuneMinus12, PackedNRPN0::Osc2SemitoneTunePlus12},
		{MidiController::Osc2FineTune},

		{MidiController::Osc2MixLevel},
		{MidiController::Osc2MixEnv2},
	    {NRPN::Osc2ModKnobEnv3Mix},
	    {NRPN::Osc2ModKnobLFO1Mix},
	    {NRPN::Osc2ModKnobLFO2Mix},
	    {NRPN::Osc2ModKnobWhMix},

		{MidiController::Osc2PitchEnv2},
		{MidiController::Osc2PitchEnv3},
		{MidiController::Osc2PitchLFO1},
	    {NRPN::Osc2ModKnobLFO2Pitch},
	    {NRPN::Osc2ModKnobWhPitch},
	    {NRPN::Osc2ManKnobPitch},

		{MidiController::Osc2PulseWidth},
		{MidiController::Osc2WidthEnv2},
		{MidiController::Osc2WidthLFO1},
		{MidiController::Osc2WidthLFO2},
		{NRPN::Osc2ModKnobEnv3Width},
	    {NRPN::Osc2ModKnobWhWidth},

	    {NRPN::Osc2ModKnobEnv3Sync},
	    {NRPN::Osc2ModKnobLFO2Sync},
	    {NRPN::Osc2ModKnobWhSync},

	    {NRPN::Osc2ModKnobEnv3Hardness},
	    {NRPN::Osc2ModKnobLFO1Hardness},
	    {NRPN::Osc2ModKnobLFO2Hardness},
	    {NRPN::Osc2ModKnobWhHardness},

		{NRPN::Osc2WhLFO1Intensity},
	    {NRPN::Osc2AftertouchLFO1Intensity},

		{MidiController::Osc2Sync},
	    {MidiController::Osc2SyncEnv2},
	    {MidiController::Osc2SyncLFO1},
		{NRPN::Osc2KeySync},
	    {NRPN::Osc2SyncSkew},
	    {NRPN::Osc2SyncFormantWidth},

		{MidiController::Osc2Soften},
		{MidiController::Osc2SoftenEnv2},

		{"Osc2BendRange", PackedNRPN84::Osc2PitchBendRangeMinus12, PackedNRPN84::Osc2PitchBendRange12},

		// Osc3
		{"Osc3Type", PackedNRPN0::Osc3SquareWave, PackedNRPN0::Osc3DoubleSawWave},
		{"Osc3Octave", PackedNRPN0::Osc3OctaveMinus2, PackedNRPN0::Osc3OctavePlus2},
		{"Osc3Semitone", PackedNRPN0::Osc3SemitoneTuneMinus12, PackedNRPN0::Osc3SemitoneTunePlus12},
		{MidiController::Osc3FineTune},

		{MidiController::Osc3MixLevel},
		{MidiController::Osc3MixEnv2},
	    {NRPN::Osc3ModKnobEnv3Mix},
	    {NRPN::Osc3ModKnobLFO1Mix},
	    {NRPN::Osc3ModKnobLFO2Mix},
	    {NRPN::Osc3ModKnobWhMix},

		{MidiController::Osc3PitchEnv2},
		{MidiController::Osc3PitchEnv3},
		{MidiController::Osc3PitchLFO1},
	    {NRPN::Osc3ModKnobLFO2Pitch},
	    {NRPN::Osc3ModKnobWhPitch},
	    {NRPN::Osc3ManKnobPitch},

		{MidiController::Osc3PulseWidth},
		{MidiController::Osc3WidthEnv2},
		{MidiController::Osc3WidthLFO1},
		{MidiController::Osc3WidthLFO2},
		{NRPN::Osc3ModKnobEnv3Width},
	    {NRPN::Osc3ModKnobWhWidth},

	    {NRPN::Osc3ModKnobEnv3Sync},
	    {NRPN::Osc3ModKnobLFO2Sync},
	    {NRPN::Osc3ModKnobWhSync},

	    {NRPN::Osc3ModKnobEnv3Hardness},
	    {NRPN::Osc3ModKnobLFO1Hardness},
	    {NRPN::Osc3ModKnobLFO2Hardness},
	    {NRPN::Osc3ModKnobWhHardness},

		{NRPN::Osc3WhLFO1Intensity},
	    {NRPN::Osc3AftertouchLFO1Intensity},

		{MidiController::Osc3Sync},
	    {MidiController::Osc3SyncEnv2},
	    {MidiController::Osc3SyncLFO1},
		{NRPN::Osc3KeySync},
	    {NRPN::Osc3SyncSkew},
	    {NRPN::Osc3SyncFormantWidth},

		{MidiController::Osc3Soften},
		{MidiController::Osc3SoftenEnv2},

		{"Osc3BendRange", PackedNRPN84::Osc3PitchBendRangeMinus12, PackedNRPN84::Osc3PitchBendRange12},

		{NRPN::OSCsStartPhase},

		// Noise
		{MidiController::NoiseSoften},
		{MidiController::NoiseMixLevel},
		{MidiController::NoiseMixEnv2},
		{NRPN::NoiseModKnobEnv2Hardness},
	    {NRPN::NoiseModKnobEnv3Hardness},
	    {NRPN::NoiseModKnobLFO1Hardness},
	    {NRPN::NoiseModKnobLFO2Hardness},
	    {NRPN::NoiseModKnobWhHardness},
	    {NRPN::NoiseModKnobEnv3Mix},
	    {NRPN::NoiseModKnobLFO1Mix},
	    {NRPN::NoiseModKnobLFO2Mix},
	    {NRPN::NoiseModKnobWhMix},

		// Ring Mods
		{MidiController::RingMod1x3MixLevel}, {NRPN::ModKnobEnv2Mix1x3}, {NRPN::ModKnobEnv3Mix1x3}, {NRPN::ModKnobLFO1Mix1x3}, {NRPN::ModKnobLFO2Mix1x3}, {NRPN::ModKnobWhMix1x3},
		{MidiController::RingMod2x3MixLevel}, {NRPN::ModKnobEnv2Mix2x3}, {NRPN::ModKnobEnv3Mix2x3}, {NRPN::ModKnobLFO1Mix2x3}, {NRPN::ModKnobLFO2Mix2x3}, {NRPN::ModKnobWhMix2x3},
		{MidiController::None},		// FM1x3 - see FM2x3/FMNoise appended at list end (three FM on/off buttons sharing NRPN 7/120, sent in sendParameterChange)

		// Lfo1
		{MidiController::LFO1Speed},
		{MidiController::LFO1Delay},
		{MidiController::LFO1SpeedEnv3},
		{MidiController::LFO1Offset},

		{NRPN::LFO1SpeedAftertouchDepth},
		{NRPN::LFO1SpeedWhDepth},
		{NRPN::LFO1SoftenAmount},
		{NRPN::LFO1FadeMode},
		{NRPN::LFO1DelayMode},
		{"LFO1DelayTrigger", PackedNRPN0::LFO1DelayTriggerMulti, PackedNRPN0::LFO1DelayTriggerSingle},
		{"LFO1Type", PackedNRPN1::LFO1SquareWave, PackedNRPN1::LFO1SNWave},
		{"LFO1Trigger", PackedNRPN1::LFO1TriggeringFreewheel, PackedNRPN1::LFO1TriggeringKeysync},
		{"LFO1Range", PackedNRPN1::LFO1RangeSlow, PackedNRPN1::LFO1RangeFast},
		{"LFO1Sync", PackedNRPN110::LFO1SyncOff, PackedNRPN110::LFO1Sync8BarDotted},

		// Lfo2
		{MidiController::LFO2Speed},
		{MidiController::LFO2Delay},
		{MidiController::LFO2SpeedEnv3},
		{MidiController::LFO2Offset},

		{NRPN::LFO2SpeedAftertouchDepth},
		{NRPN::LFO2SpeedWhDepth},
		{NRPN::LFO2SoftenAmount},
		{NRPN::LFO2FadeMode},
		{NRPN::LFO2DelayMode},
		{"LFO2DelayTrigger", PackedNRPN0::LFO2DelayTriggerMulti, PackedNRPN0::LFO2DelayTriggerSingle},
		{"LFO2Type", PackedNRPN1::LFO2SquareWave, PackedNRPN1::LFO2SNWave},
		{"LFO2Trigger", PackedNRPN1::LFO2TriggeringFreewheel, PackedNRPN1::LFO2TriggeringKeysync},
		{"LFO2Range", PackedNRPN1::LFO2RangeSlow, PackedNRPN1::LFO2RangeFast},
		{"LFO2Sync", PackedNRPN110::LFO2SyncOff, PackedNRPN110::LFO2Sync8BarDotted},

		// Filter
		{MidiController::FilterTracking},
		{MidiController::FilterFreqLFO2},
		{MidiController::FilterFreqEnv3},
		{MidiController::FilterFreqLFO1},
		{MidiController::FilterResEnv2},
		{MidiController::FilterResLFO1},
		{MidiController::FilterResEnv3},
		{MidiController::FilterResLFO2},
		{MidiController::FilterOverdrive},
		{MidiController::FilterCutoffFreq},
		{MidiController::FilterResonance},
		{MidiController::FilterFreqEnv2},
		{NRPN::FilterModKnobWhFrequency},
		{NRPN::FilterModKnobWhResonance},
		{NRPN::FilterFrequencyWhLFO2Intensity},
		{NRPN::FilterResonanceWhLFO2Intensity},
		{NRPN::FilterFrequencyAftertouchLFO2Intensity},
		{NRPN::FilterResonanceAftertouchLFO2Intensity},
		{NRPN::FilterAftertouchFrequency},
		{NRPN::FilterAftertouchResonance},
		{NRPN::FilterQNormalise},
		{NRPN::SpecialFilterWidth},
		{NRPN::FilterOverdriveCurve},
		{NRPN::FilterOSCsBypass},
		{"FilterSlope", PackedNRPN1::Filter12dbSlope, PackedNRPN1::Filter24dbSlope},
		{"FilterType", PackedNRPN1::FilterLPFType, PackedNRPN1::FilterBPFPlusHPFType},

		// Env1
		{MidiController::Env1Attack},
		{MidiController::Env1Decay},
		{MidiController::Env1Sustain},
		{MidiController::Env1Release},
		{MidiController::Env1Velocity},
		{NRPN::Env1Wh},
		{NRPN::Env1Aftertouch},
		{NRPN::Env1KeyTracking},
		{NRPN::Env1ADRepeat},
		{NRPN::Env1SustainTime},
		{NRPN::Env1LevelTrack},
		{NRPN::Env1SustainRate},
		{NRPN::Env1LevelNote},

		// Env2
		{MidiController::Env2Attack},
		{MidiController::Env2Decay},
		{MidiController::Env2Sustain},
		{MidiController::Env2Release},
		{MidiController::Env2Velocity},
		{MidiController::Env2Delay},
		{NRPN::Env2KeyTracking},
		{NRPN::Env2ADRepeat},
		{NRPN::Env2SustainTime},
		{NRPN::Env2LevelTrack},
		{NRPN::Env2SustainRate},
		{NRPN::Env2LevelNote},

		// Env3
		{MidiController::Env3Attack},
		{MidiController::Env3Decay},
		{MidiController::Env3Sustain},
		{MidiController::Env3Release},
		{MidiController::Env3Velocity},
		{MidiController::Env3Delay},
		{NRPN::Env3KeyTracking},
		{NRPN::Env3ADRepeat},
		{NRPN::Env3SustainTime},
		{NRPN::Env3LevelTrack},
		{NRPN::Env3SustainRate},
		{NRPN::Env3LevelNote},

		// Envs
		{"EnvsTriggering", PackedNRPN1::EnvsTriggeringMultiMultiMulti, PackedNRPN1::EnvsTriggeringSingSingSing},

		// Arp
		{MidiController::ArpPatternSelect},
		{MidiController::ArpSpeed},
//		{MidiController::SustainArpLatch},	// only in performance mode
		{MidiController::ArpLatch},
		{NRPN::ArpGateTime},
		{"ArpSync", PackedNRPN110::ArpSync32ndTriplet, PackedNRPN110::ArpSync8BarDotted},
		{"ArpOutputRanging", PackedNRPN110::ArpOutputRangingOn, PackedNRPN110::ArpOutputRangingOff},
		{"ArpEnabled", PackedNRPN1::ArpegigatorOn, PackedNRPN1::ArpegigatorOff},
		{"ArpKeysync", PackedNRPN1::ArpKeysyncOn, PackedNRPN1::ArpKeysyncOff},
		{"ArpPatternBank", PackedNRPN1::ArpPatternBankMono, PackedNRPN1::ArpPatternBankUserU},
		{"ArpLatchType", PackedNRPN1::ArpLatchTypeConstant, PackedNRPN1::ArpLatchTypePattern},
		{"ArpQuantize", PackedNRPN1::ArpQuantizeOff, PackedNRPN1::ArpQuantizeMode4},
		{"ArpVelocity", PackedNRPN1::ArpVelocityPlayed, PackedNRPN1::ArpVelocityProgrammed},
		{"ArpMute", PackedNRPN1::ArpMuteOff, PackedNRPN1::ArpMuteOn},
		{"ArpRealtimeTranspose", PackedNRPN1::ArpRealtimeTransposeOn, PackedNRPN1::ArpRealtimeTransposeOff},
		{"ArpEditGate", PackedNRPN1::ArpEditGateNorm, PackedNRPN1::ArpEditGateGlide},
		{"ArpOutput", PackedNRPN1::ArpOutputProgramOnly, PackedNRPN1::ArpOutputMIDIOnly},
		{"ArpFillInNoteOrdering", PackedNRPN1::ArpFillInNoteOrderingOffUp, PackedNRPN1::ArpFillInNoteOrderingOnPlayed},
		{"ArpOctaveRange", PackedNRPN109::ArpOctaveRange1, PackedNRPN109::ArpOctaveRange4},
		{"ArpPartEditViaKlot", PackedNRPN113::ArpPartEditViaKlotOff, PackedNRPN113::ArpPartEditViaKlotGateOnly},
		{"ArpConstantPitch", PackedNRPN1::ArpConstantPitchOff, PackedNRPN1::ArpConstantPitchOn},

		// Amp
		{MidiController::Pan},
		{"PanType", PackedNRPN1::PanTypeAutopan, PackedNRPN1::PanTypeRL},
		{"PanEffects", PackedNRPN100::PanEffectsNo, PackedNRPN100::PanEffectsYes},
		{MidiController::MasterVolumeLevel},
		{MidiController::PartProgramVolume},
		{NRPN::PanningSpeed},
		{NRPN::PanningDepth},

		// Voice
		{NRPN::UnisonDetune},
		{"UnisonVoices", PackedNRPN100::UnisonOff, PackedNRPN100::Unison8Voice},
		{"PortamentoType", PackedNRPN0::PortamentoTypePortamento, PackedNRPN0::PortamentoTypeGlissando},
		{"PortamentoGlide", PackedNRPN0::PortamentoGlideLinear, PackedNRPN0::PortamentoGlideExponential},
		{"OscTriggerMode", PackedNRPN84::OscTriggerModePercussive, PackedNRPN84::OscTriggerModeEnsemble},
		{"PolyMode", PackedNRPN84::PolyModeMode1, PackedNRPN84::PolyModeMode2},
		{MidiController::PortamentoTime},
		{MidiController::DistortionLevel},
		{	NRPN::VCODrift},
		{NRPN::DrumMapDetune},
		{"GlideType", PackedNRPN1::GlideTypeNormalGlide, PackedNRPN1::GlideType12SemitonesUp},

		// FX
		{MidiController::EffectsConfigMorphAmount},
		{NRPN::EffectsDryLevel},
		{NRPN::EffectsBypass},

		// Chorus
		{MidiController::ChorusSpeed},
		{MidiController::ChorusModDepth},
		{MidiController::ChorusFeedback},
		{MidiController::ChorusSendLevel},
		{MidiController::ChorusModWheelDepth},
		{NRPN::ChorusDelay},
		{NRPN::ChorusLFOWave},
		{NRPN::ChorusSpeed2},
		{NRPN::ChorusInertia},
		{NRPN::ChorusStereoWidth},
		{NRPN::ChorusWheelMode},
		{NRPN::ExtraChorusTypes},
		{"ChorusType", PackedNRPN1::ChorusTypeQuadChorus, PackedNRPN1::ChorusTypePhaser},

		// Distortion
		{MidiController::DistortionModWheelDepth},
		{NRPN::DistortionOutputLevel},
		{NRPN::DistortionGainCompensation},
		{NRPN::DistortionCurve},

		// EQ
		{NRPN::EQBass}, {NRPN::EQTreble},

		// Comb Filter
		{NRPN::CombFilterFrequency},
		{NRPN::CombFilterBoost},
		{NRPN::CombFilterFrequencyWh},
		{NRPN::CombFilterSpeed},
		{NRPN::CombFilterDepth},
		{NRPN::CombFilterSpread},
		{NRPN::CombFilterBoostWh},

		// Reverb
		{MidiController::ReverbModWheelDepth},
		{MidiController::ReverbSendLevel},
		{MidiController::ReverbDecay},
		{MidiController::ReverbHFDamp},
		// ReverbEarlyRefLevel: byte 269 bits 0-2. No entry of its own: it shares CC100 with ReverbType (the
		// controller carries the WHOLE byte), so the controller composes the byte from both fields and sends
		// it, and State applies CC100 as one byte. A per-field entry here would make the generic CC path
		// write the field's value as the whole byte and wipe the twin.
		{MidiController::None},		// ReverbEarlyRefLevel

		// Delay
		{MidiController::DelaySendLevel},
		{MidiController::DelayTime},
		{MidiController::DelayFeedback},
		{MidiController::DelayHFDamp},
		{MidiController::DelayModWheelDepth},
		{NRPN::DelayWidth},
		{"DelaySync", PackedNRPN100::DelaySyncOff, PackedNRPN100::DelaySync8BarDotted},
		{"DelayRatio", PackedNRPN109::DelayRatio1to1, PackedNRPN109::DelayRatio0_25to1},

		// Vocoder
		{NRPN::VocoderBalance},
		{"VocSibilanceType", PackedNRPN113::VocSibilanceTypeHpass, PackedNRPN113::VocSibilanceTypeNoise},
		{"VocoderInputAudioInput", PackedNRPN113::VocoderInputAudioInput1, PackedNRPN113::VocoderInputAudioInput3},
		{"VocoderSibilanceLevel", PackedNRPN113::VocoderSibilanceLevel0, PackedNRPN113::VocoderSibilanceLevel15},
		{"VocoderWidth", PackedNRPN113::VocoderWidth0, PackedNRPN113::VocoderWidth15},
		{"VocoderInputPart", PackedNRPN113::VocoderInputPart1, PackedNRPN113::VocoderInputPart8},
		{"VocoderInsertPart", PackedNRPN113::VocoderInsertPart1, PackedNRPN113::VocoderInsertPart8},

		{"ConstantGate", PackedNRPN100::ConstantGateOff, PackedNRPN100::ConstantGateOn},
		{"DrumOneShot", PackedNRPN100::DrumOneShotOff, PackedNRPN100::DrumOneShotOn},

		// Dump-only (no real-time CC/NRPN)
		{MidiController::None},		// ProgramCategory
		{MidiController::None},		// KbdTranspose
		{MidiController::None},		// ArpTransAreaHi
		{MidiController::None},		// ArpTransAreaLo
		{MidiController::None},		// ArpTransAreaTune
		{MidiController::None},		// Osc1DigitalWave
		{MidiController::None},		// Osc2DigitalWave
		{MidiController::None},		// Osc3DigitalWave
		{MidiController::None},		// VocoderDigitalMod
		{MidiController::None},		// SourceSelect (UI state)
		{MidiController::None},		// OscModSelect (UI state)
		{MidiController::None},		// FilterModSelect (UI state)
		{MidiController::None},		// MiscSelect (UI state)
		{MidiController::None},		// FxDigitalRouting
		// Program's own Mono/Poly (program byte 238). Shares PackedNRPN113 with the performance per-part
		// PartPolyphony - the device routes it by mode (program byte vs perf byte), and the cache applies it
		// program-mode-only (see novastate buildApplyMaps) so the two never cross-write.
		{"Polyphony", PackedNRPN113::PartPolyphonyOff, PackedNRPN113::PartPolyphonyProg},

		// ReverbType: byte 269 bits 3-6. Shares CC100 with ReverbEarlyRefLevel - see there for why it has no
		// entry. Appended at the end so existing single-parameter positions are unchanged.
		{MidiController::None},		// ReverbType

		// FxOrder: single-mode twin of the performance EffectsConfig (program byte 284, shares NRPN
		// PackedNRPN113). The JSON marks it version:1 and appends it at the very END of the single list, so
		// this entry MUST be last too. g_singleParams is positionally aligned to the JSON single order (see
		// buildMidiMap / findNovaParam); a mid-list entry shifts every following FX parameter onto the wrong
		// CC/NRPN and corrupts the effects. Keep it last.
		{"FxOrder", PackedNRPN113::EffectsConfigDpRpC, PackedNRPN113::EffectsConfigbDpRbgC},

		// FM 1*3 / 2*3 / Noise: three on/off buttons the device carries as one 3-bit field (ProgExt byte 3
		// bits 0-2) and switches one at a time with NRPN 7/120 (see fmButtonSelector). Kept as separate params
		// so each has its own hover/automation; sent in sendParameterChange. FM1x3 reuses the old combined slot
		// mid-list; these two are appended here (JSON marks all three per-bit; version:1) so existing positions
		// are unchanged.
		{MidiController::None},		// FM2x3
		{MidiController::None},		// FMNoise
	};

	static constexpr Param g_globalParams[] =
	{
		// Master
		{NRPN::GlobalMasterTune},
		{NRPN::BreathPedalCC02RemapOption},
		{"BreathSensing", PackedNRPN1::BreathSensingMinus5, PackedNRPN1::BreathSensingPlus5},
		{"BreathMode", PackedNRPN113::BreathModeAbsolute, PackedNRPN113::BreathModeModMinus},
		{"PedalSw3", PackedNRPN113::PedalSw3PedalR, PackedNRPN113::PedalSw3SwitchI},
		{"MIDIClock", PackedNRPN1::MIDIClockInternal, PackedNRPN1::MIDIClockExternal},
		{"MemoryProtect", PackedNRPN1::MemoryProtectOn, PackedNRPN1::MemoryProtectOff},

		// Global MIDI
		{"GlobalMidiChannel", PackedNRPN109::GlobalMidiChannel1, PackedNRPN109::GlobalMidiChannel16},
		{"GlobalVelocitySensing", PackedNRPN100::GlobalVelocitySensingHard, PackedNRPN100::GlobalVelocitySensingSoft},
		{"KnobMode", PackedNRPN100::KnobModeNormal, PackedNRPN100::KnobModePickup},
		{"GlobalProgramChangeTx", PackedNRPN100::GlobalProgramChangeTxOn, PackedNRPN100::GlobalProgramChangeTxOff},
		{"GlobalControllersTx", PackedNRPN100::GlobalControllersTxOn, PackedNRPN100::GlobalControllersTxOff},
		{"GlobalRxProgCh", PackedNRPN110::GlobalRxProgChEnabled, PackedNRPN110::GlobalRxProgChDisabled},
		{"GlobalRxControllers", PackedNRPN110::GlobalRxControllersEnabled, PackedNRPN110::GlobalRxControllersDisabled},
		{NRPN::GlobalAftertouchTxOption},
		{NRPN::GlobalKeyVelocityTxOption},
		{NRPN::GlobalArpKbdNoteTxOption},

		// Sysex
		{"SysexTx", PackedNRPN84::SysexTxSingleProgram, PackedNRPN84::SysexTxPerfBankDRequest},
		{"SysexRx", PackedNRPN109::SysexRxDisabled, PackedNRPN109::SysexRxAllPerfsToBankD},
		{NRPN::ExtraSysexRxOptions},
		{NRPN::ExtraSysexTxOptions},
		{NRPN::SysexTransmissionDelay},

		// Favourites
		{NRPN::FavouritesMapEditLocation},
		{NRPN::FavouritesMapProgramNumber},
		{"FavouritesEdit", PackedNRPN1::FavouritesEditCurrentBank, PackedNRPN1::FavouritesEditProgBankH},
		{NRPN::ExtraFavouritesBankOptions},
		{"FavesEditBank", PackedNRPN110::FavesEditBankArpMono, PackedNRPN110::FavesEditBankArpUser},
		{"FinderDemos", PackedNRPN100::FinderDemosOn, PackedNRPN100::FinderDemosOff},

		// User Pattern Edit
		{NRPN::UserPatternNumberEditSelect},
		{NRPN::UserPatternEditStep},
		{NRPN::UserPatternEditNoteValue},
		{NRPN::UserPatternEditVelocityValue},
		{NRPN::UserPatternEditNumberOfSteps},
		{NRPN::UserArpPatternEditBank},

		// Arp Realtime Transpose
		{NRPN::ArpRealtimeTransposeChannel},
		{NRPN::ArpRealtimeTransposeRefNote},
		{NRPN::ArpTransZoneLowestNote},
		{NRPN::ArpTransZoneHighestNote},
		{NRPN::ArpTransZoneActive},
		{NRPN::ArpTransZoneAreaSemitoneDetune},

		// Audio/Switch
		{NRPN::AudioInput1GainLevel},
		{NRPN::AudioInput2GainLevel},
		{NRPN::AudioSwitch1JackAssignment},
		{NRPN::AudioSwitch2JackAssignment},

		// Performance
		{NRPN::PerformanceExtSongSelectEnable},
		{NRPN::PerformanceExtSongSelectSong},
		{NRPN::TemporaryDisplayDuration},

		// External Parts 1-8 semitone transpose
		{NRPN::ExternalPart1SemitoneTranspose}, {NRPN::ExternalPart2SemitoneTranspose},
		{NRPN::ExternalPart3SemitoneTranspose}, {NRPN::ExternalPart4SemitoneTranspose},
		{NRPN::ExternalPart5SemitoneTranspose}, {NRPN::ExternalPart6SemitoneTranspose},
		{NRPN::ExternalPart7SemitoneTranspose}, {NRPN::ExternalPart8SemitoneTranspose},

		// External Parts 1-8 velocity lowest
		{NRPN::ExternalPart1VelocityLowestValue}, {NRPN::ExternalPart2VelocityLowestValue},
		{NRPN::ExternalPart3VelocityLowestValue}, {NRPN::ExternalPart4VelocityLowestValue},
		{NRPN::ExternalPart5VelocityLowestValue}, {NRPN::ExternalPart6VelocityLowestValue},
		{NRPN::ExternalPart7VelocityLowestValue}, {NRPN::ExternalPart8VelocityLowestValue},

		// External Parts 1-8 velocity highest
		{NRPN::ExternalPart1VelocityHighestValue}, {NRPN::ExternalPart2VelocityHighestValue},
		{NRPN::ExternalPart3VelocityHighestValue}, {NRPN::ExternalPart4VelocityHighestValue},
		{NRPN::ExternalPart5VelocityHighestValue}, {NRPN::ExternalPart6VelocityHighestValue},
		{NRPN::ExternalPart7VelocityHighestValue}, {NRPN::ExternalPart8VelocityHighestValue},

		// External Parts 1-8 channel
		{NRPN::ExternalPart1Channel}, {NRPN::ExternalPart2Channel},
		{NRPN::ExternalPart3Channel}, {NRPN::ExternalPart4Channel},
		{NRPN::ExternalPart5Channel}, {NRPN::ExternalPart6Channel},
		{NRPN::ExternalPart7Channel}, {NRPN::ExternalPart8Channel},

		// External Parts 1-8 range highest note
		{NRPN::ExternalPart1RangeHighestNote}, {NRPN::ExternalPart2RangeHighestNote},
		{NRPN::ExternalPart3RangeHighestNote}, {NRPN::ExternalPart4RangeHighestNote},
		{NRPN::ExternalPart5RangeHighestNote}, {NRPN::ExternalPart6RangeHighestNote},
		{NRPN::ExternalPart7RangeHighestNote}, {NRPN::ExternalPart8RangeHighestNote},

		// External Parts 1-8 range lowest note
		{NRPN::ExternalPart1RangeLowestNote}, {NRPN::ExternalPart2RangeLowestNote},
		{NRPN::ExternalPart3RangeLowestNote}, {NRPN::ExternalPart4RangeLowestNote},
		{NRPN::ExternalPart5RangeLowestNote}, {NRPN::ExternalPart6RangeLowestNote},
		{NRPN::ExternalPart7RangeLowestNote}, {NRPN::ExternalPart8RangeLowestNote},

		// External Parts 1-8 MIDI Tx options
		{NRPN::ExternalPart1MIDITxOptions}, {NRPN::ExternalPart2MIDITxOptions},
		{NRPN::ExternalPart3MIDITxOptions}, {NRPN::ExternalPart4MIDITxOptions},
		{NRPN::ExternalPart5MIDITxOptions}, {NRPN::ExternalPart6MIDITxOptions},
		{NRPN::ExternalPart7MIDITxOptions}, {NRPN::ExternalPart8MIDITxOptions},

		// External Parts 1-8 program number
		{NRPN::ExternalPart1ProgramNumber}, {NRPN::ExternalPart2ProgramNumber},
		{NRPN::ExternalPart3ProgramNumber}, {NRPN::ExternalPart4ProgramNumber},
		{NRPN::ExternalPart5ProgramNumber}, {NRPN::ExternalPart6ProgramNumber},
		{NRPN::ExternalPart7ProgramNumber}, {NRPN::ExternalPart8ProgramNumber},

		// External Parts 1-8 bank LSB
		{NRPN::ExternalPart1BankLSB}, {NRPN::ExternalPart2BankLSB},
		{NRPN::ExternalPart3BankLSB}, {NRPN::ExternalPart4BankLSB},
		{NRPN::ExternalPart5BankLSB}, {NRPN::ExternalPart6BankLSB},
		{NRPN::ExternalPart7BankLSB}, {NRPN::ExternalPart8BankLSB},

		// External Parts 1-8 bank MSB
		{NRPN::ExternalPart1BankMSB}, {NRPN::ExternalPart2BankMSB},
		{NRPN::ExternalPart3BankMSB}, {NRPN::ExternalPart4BankMSB},
		{NRPN::ExternalPart5BankMSB}, {NRPN::ExternalPart6BankMSB},
		{NRPN::ExternalPart7BankMSB}, {NRPN::ExternalPart8BankMSB},

		// External Parts 1-8 volume
		{NRPN::ExternalPart1Volume}, {NRPN::ExternalPart2Volume},
		{NRPN::ExternalPart3Volume}, {NRPN::ExternalPart4Volume},
		{NRPN::ExternalPart5Volume}, {NRPN::ExternalPart6Volume},
		{NRPN::ExternalPart7Volume}, {NRPN::ExternalPart8Volume},

		// External Parts 1-8 wheel assignment
		{NRPN::ExternalPart1WheelAssignment}, {NRPN::ExternalPart2WheelAssignment},
		{NRPN::ExternalPart3WheelAssignment}, {NRPN::ExternalPart4WheelAssignment},
		{NRPN::ExternalPart5WheelAssignment}, {NRPN::ExternalPart6WheelAssignment},
		{NRPN::ExternalPart7WheelAssignment}, {NRPN::ExternalPart8WheelAssignment},

		// External Parts 1-8 velocity Tx option
		{NRPN::ExternalPart1VelocityTxOption}, {NRPN::ExternalPart2VelocityTxOption},
		{NRPN::ExternalPart3VelocityTxOption}, {NRPN::ExternalPart4VelocityTxOption},
		{NRPN::ExternalPart5VelocityTxOption}, {NRPN::ExternalPart6VelocityTxOption},
		{NRPN::ExternalPart7VelocityTxOption}, {NRPN::ExternalPart8VelocityTxOption},

		// External Parts 1-8 default velocity
		{NRPN::ExternalPart1DefaultVelocity}, {NRPN::ExternalPart2DefaultVelocity},
		{NRPN::ExternalPart3DefaultVelocity}, {NRPN::ExternalPart4DefaultVelocity},
		{NRPN::ExternalPart5DefaultVelocity}, {NRPN::ExternalPart6DefaultVelocity},
		{NRPN::ExternalPart7DefaultVelocity}, {NRPN::ExternalPart8DefaultVelocity},

		// External Parts 1-8 MIDI data stream size
		{NRPN::ExternalPart1MIDIDataStreamSize}, {NRPN::ExternalPart2MIDIDataStreamSize},
		{NRPN::ExternalPart3MIDIDataStreamSize}, {NRPN::ExternalPart4MIDIDataStreamSize},
		{NRPN::ExternalPart5MIDIDataStreamSize}, {NRPN::ExternalPart6MIDIDataStreamSize},
		{NRPN::ExternalPart7MIDIDataStreamSize}, {NRPN::ExternalPart8MIDIDataStreamSize},

		// External Parts 1-8 MIDI stream edit position
		{NRPN::ExternalPart1MIDIStreamEditPosition}, {NRPN::ExternalPart2MIDIStreamEditPosition},
		{NRPN::ExternalPart3MIDIStreamEditPosition}, {NRPN::ExternalPart4MIDIStreamEditPosition},
		{NRPN::ExternalPart5MIDIStreamEditPosition}, {NRPN::ExternalPart6MIDIStreamEditPosition},
		{NRPN::ExternalPart7MIDIStreamEditPosition}, {NRPN::ExternalPart8MIDIStreamEditPosition},

		// External Parts 1-8 MIDI stream value 00-7F
		{NRPN::ExternalPart1MIDIStreamValue00_7F}, {NRPN::ExternalPart2MIDIStreamValue00_7F},
		{NRPN::ExternalPart3MIDIStreamValue00_7F}, {NRPN::ExternalPart4MIDIStreamValue00_7F},
		{NRPN::ExternalPart5MIDIStreamValue00_7F}, {NRPN::ExternalPart6MIDIStreamValue00_7F},
		{NRPN::ExternalPart7MIDIStreamValue00_7F}, {NRPN::ExternalPart8MIDIStreamValue00_7F},

		// External Parts 1-8 MIDI stream value 80-FF
		{NRPN::ExternalPart1MIDIStreamValue80_FF}, {NRPN::ExternalPart2MIDIStreamValue80_FF},
		{NRPN::ExternalPart3MIDIStreamValue80_FF}, {NRPN::ExternalPart4MIDIStreamValue80_FF},
		{NRPN::ExternalPart5MIDIStreamValue80_FF}, {NRPN::ExternalPart6MIDIStreamValue80_FF},
		{NRPN::ExternalPart7MIDIStreamValue80_FF}, {NRPN::ExternalPart8MIDIStreamValue80_FF},
	};

	static constexpr Param g_multiParams[] =
	{
		// Part tuning/range
		{NRPN::PartSemitoneDetune},
		{NRPN::PartCentsDetune},
		{NRPN::PartRangeHighestNote},
		{NRPN::PartRangeLowestNote},
		{NRPN::ProgramLevelInPerformanceMode},

		// Part polyphony/mute/select
		{"PartPolyphony", PackedNRPN113::PartPolyphonyOff, PackedNRPN113::PartPolyphonyProg},
		{"PartOutputs", PackedNRPN1::PartOutputs1And2, PackedNRPN1::PartOutputs7And8},

		// Part effects
		{"PartEffectsUsed", PackedNRPN84::PartEffectsUsedPart, PackedNRPN84::PartEffectsUsedProgram},
		{"EffectsConfig", PackedNRPN113::EffectsConfigDpRpC, PackedNRPN113::EffectsConfigbDpRbgC},
		{"PassToEffects", PackedNRPN113::PassToEffectsProgramOnly, PackedNRPN113::PassToEffectsProgramInput2},

		// Part MIDI filtering
		{"PartSustainRxOption84", PackedNRPN84::PartSustainRxOptionEnable, PackedNRPN84::PartSustainRxOptionOff},
		{"PartVelocityCurve", PackedNRPN109::PartVelocityCurveNormal, PackedNRPN109::PartVelocityCurveFromValue111},
		{"PartProgChangeFilter", PackedNRPN110::PartProgChangeFilterOff, PackedNRPN110::PartProgChangeFilterOn},
		{"PartControllerFilter", PackedNRPN110::PartControllerFilterOff, PackedNRPN110::PartControllerFilterOn},
		{"PartPedalBreath", PackedNRPN110::PartPedalBreathOff, PackedNRPN110::PartPedalBreathOn},
		{"PartSustainRxOption110", PackedNRPN110::PartSustainRxOptionPartMute, PackedNRPN110::PartSustainRxOptionPartMuteF},

		// Part footswitch/pedal
		{NRPN::PartFootswitch1MIDIRxOption},
		{NRPN::PartFootswitch3MIDIRxOption},
		{NRPN::PartPedalBreathMIDIRxOption},
		{NRPN::PartFootswitchesAndPedalEnableDisable},
		{NRPN::Footswitch1Data},
		{NRPN::Footswitch3Data},

		// Part arp
		{NRPN::ArpOutputMIDIChannel},
		{NRPN::PartArpBankAndPatternUsed},
		{NRPN::ExtraArpUserPatternBankSelect},

		// Part level (performance per-part mix level) = CC7 (channel volume), recalled from
		// the performance dump's per-part offset 11. Distinct from PartProgramVolume / program
		// byte 236 (the program's own volume, driven by NRPN 0x378 / ProgramLevelInPerformanceMode).
		{"PartLevel", MidiController::PartProgramVolume},

		// PartMute: recalled from the perf header part_mutes bitmask (offset 19). No standard per-part
		// CC/NRPN — muting uses the PackedNRPN113 part+state selector (Part1MuteOff=55..Part8MuteOn=70),
		// which is not a per-part param, so editing is a follow-up. This placeholder keeps g_multiParams
		// positionally aligned with the JSON page-2 param list (must stay the last multi param).
		{"PartMute", MidiController::None},

		// Per-part MIDI receive channel = performance per-part offset 2. No usable NRPN (the firmware only
		// stores it in the performance structure), so it is edited by resending the whole performance dump.
		{"PartMidiChannel", MidiController::None},
	};

	const Param& getSingleParam(const uint32_t _index)
	{
		if (_index >= getSingleParamCount())
		{
			return g_invalidParam;
		}
		return g_singleParams[_index];
	}

	uint32_t getSingleParamCount()
	{
		return std::size(g_singleParams);
	}

	const Param& getGlobalParam(const uint32_t _index)
	{
		if (_index >= getGlobalParamCount())
			return g_invalidParam;
		return g_globalParams[_index];
	}

	uint32_t getGlobalParamCount()
	{
		return std::size(g_globalParams);
	}

	const Param& getMultiParam(const uint32_t _index)
	{
		if (_index >= getMultiParamCount())
			return g_invalidParam;
		return g_multiParams[_index];
	}

	uint32_t getMultiParamCount()
	{
		return std::size(g_multiParams);
	}
}
