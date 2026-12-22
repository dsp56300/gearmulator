#pragma once

namespace virus
{
	static constexpr char g_paramDelayReverbMode[] = "Delay/Reverb Mode";
	static constexpr char g_paramPartVolume[] = "Part Volume";
	static constexpr char g_paramPatchVolume[] = "Patch Volume";
	static constexpr char g_paramPartPanorama[] = "Panorama";
	static constexpr char g_paramPlayMode[] = "Play Mode";
	static constexpr char g_paramClockTempo[] = "Clock Tempo";
	static constexpr char g_paramPartMidiChannel[] = "Part Midi Channel";
	static constexpr char g_paramMidiChannel[] = "Midi Channel";

	// Osirus. The soft knobs, the MIDI controller each sends in mode MIDI, and what selects their destinations
	static constexpr const char* g_paramSoftKnobs[] = {"Soft Knob-1 Value", "Soft Knob-2 Value"};
	static constexpr const char* g_paramSoftKnobControllers[] = {"Soft Knob-1 Midi", "Soft Knob-2 Midi"};
	static constexpr const char* g_paramSoftKnobDestinations[] = {"Soft Knob-1 Single", "Soft Knob-2 Single", "Soft Knob-1 Global", "Soft Knob-2 Global"};
}
