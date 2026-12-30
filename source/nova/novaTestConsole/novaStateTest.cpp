// Self-contained test for nova::State edit application (no ROM / device needed).
// Verifies that NRPN/CC edits are written into the cached dumps at the correct byte
// (and bit-field), so Device::getState stays coherent after editing.

#include <cstdint>
#include <iostream>
#include <algorithm>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "novaLib/novamiditypes.h"
#include "novaLib/novaparam.h"
#include "novaLib/novaparams.h"
#include "novaLib/novaromloader.h"
#include "novaLib/novastate.h"
#include "novaLib/novavoicefeed.h"

#include "dsp56kEmu/memory.h"

#include "synthLib/midiTypes.h"

namespace
{
	int g_failures = 0;

	void check(const bool _ok, const std::string& _what, const int _got = -1, const int _expect = -1)
	{
		if(_ok)
		{
			std::cout << "  ok   " << _what << "\n";
		}
		else
		{
			std::cout << "  FAIL " << _what;
			if(_got >= 0 || _expect >= 0)
				std::cout << " (got " << _got << ", expected " << _expect << ")";
			std::cout << "\n";
			++g_failures;
		}
	}

	// Every read of a cached dump goes through here: a dump that is missing or shorter than the checks
	// expect (one a restore dropped, say) fails a check instead of being read past its end.
	uint8_t byteAt(const std::vector<uint8_t>& _dump, const size_t _idx)
	{
		if(_idx < _dump.size())
			return _dump[_idx];
		check(false, "byte " + std::to_string(_idx) + " lies past the end of a " + std::to_string(_dump.size()) + "-byte dump");
		return 0;
	}

	// Build a Nova sysex dump: header (model SN2 Rack) + optional buffer byte + data + F7.
	std::vector<uint8_t> makeDump(const uint8_t _msgType, const int _bufferByte, const size_t _dataBytes)
	{
		std::vector<uint8_t> s = {0xf0, 0x00, 0x20, 0x29, 0x01,
			static_cast<uint8_t>(nova::SysexByte::SynthSn2Rack), 0x00, _msgType};
		if(_bufferByte >= 0)
			s.push_back(static_cast<uint8_t>(_bufferByte));
		s.insert(s.end(), _dataBytes, 0x00);
		s.push_back(0xf7);
		return s;
	}

	void feed(nova::State& _state, const std::vector<uint8_t>& _dump)
	{
		synthLib::SMidiEvent e(synthLib::MidiEventSource::Device);
		e.sysex.assign(_dump.begin(), _dump.end());
		_state.receive(e);
	}

	void sendNrpn(nova::State& _state, const uint8_t _ch, const uint16_t _nrpn, const uint8_t _value)
	{
		_state.applyControlChange(_ch, synthLib::MC_NRPNMSB, static_cast<uint8_t>((_nrpn >> 8) & 0x7f));
		_state.applyControlChange(_ch, synthLib::MC_NRPNLSB, static_cast<uint8_t>(_nrpn & 0x7f));
		_state.applyControlChange(_ch, synthLib::MC_DATAENTRYMSB, _value);
	}
}

int main()
{
	using namespace nova;

	std::cout << "nova::State edit-application test\n";

	constexpr uint8_t part = 2;	// performance part / MIDI channel under test

	State state;
	state.setPerformanceMode(true);

	// Cache the part's program dumps and the performance dump.
	feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), part, Sysex::ProgramMainDataSize));
	feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended), part, Sysex::ProgramExtDataSize));
	feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::PerformanceDump),     -1,   Sysex::PerfHdrSize + Sysex::PerfPartSize * Sysex::PerfPartCount));

	const auto progIdx  = [](const size_t _off) { return Sysex::ProgramDataStart + _off; };
	const auto perfIdx  = [&](const size_t _off) { return Sysex::PerfDataStart + Sysex::PerfHdrSize + part * Sysex::PerfPartSize + _off; };

	// 1) Direct CC -> program byte (FilterCutoffFreq = CC105 -> program offset 211).
	check(state.applyControlChange(part, static_cast<uint8_t>(MidiController::FilterCutoffFreq), 77),
		"CC FilterCutoffFreq returns applied");
	check(byteAt(state.getPartProgramMain(part), progIdx(211)) == 77, "program byte 211 == 77",
		byteAt(state.getPartProgramMain(part), progIdx(211)), 77);

	// 2) Packed NRPN -> program byte (Osc1Octave on NRPN 0, selector value 32 -> program offset 23).
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN0), 32);
	check(byteAt(state.getPartProgramMain(part), progIdx(23)) == 32, "program byte 23 (Osc1Octave) == 32",
		byteAt(state.getPartProgramMain(part), progIdx(23)), 32);

	// 3) Direct NRPN -> performance per-part byte (PartCentsDetune -> part offset 6).
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::PartCentsDetune), 30);
	check(byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::Detune)) == 30, "perf part2 detune (offset 6) == 30",
		byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::Detune)), 30);

	// 4) CC7 in performance mode -> per-part level (perf offset 11), NOT program byte 236.
	check(state.applyControlChange(part, static_cast<uint8_t>(MidiController::PartProgramVolume), 64),
		"CC7 returns applied");
	check(byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::Level)) == 64, "perf part2 level (offset 11) == 64",
		byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::Level)), 64);

	// 5) Packed bit-field -> performance poly-flags (PartPolyphony, NRPN 113, bits 0-1). Pre-set the
	//    byte to 0x7F and confirm only bits 0-1 change (read-modify-write preserves the others). Not 0xFF:
	//    sysex data bytes are 7-bit, and setState drops a dump holding an 8-bit byte as not-a-message
	//    (BUG-10313), so the round trip in 9) would lose the whole performance dump.
	//    Also pre-set the part program's voice-mode byte 238 to a sentinel and confirm the same NRPN
	//    does NOT touch it in performance mode (Polyphony is programModeOnly -> gated off here).
	{
		// A dump that is not cached fails the reads below; just don't write past its end.
		const auto preset = [&state](std::vector<uint8_t> _dump, const size_t _idx, const uint8_t _value)
		{
			if(_idx >= _dump.size())
				return;
			_dump[_idx] = _value;
			synthLib::SMidiEvent ev(synthLib::MidiEventSource::Device);
			ev.sysex.assign(_dump.begin(), _dump.end());
			state.receive(ev);
		};
		preset(state.getPerfMain(), perfIdx(PerfPartOffset::PolyFlags), 0x7f);
		preset(state.getPartProgramMain(part), progIdx(238), 0x55);
	}
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), 2);	// PartPolyphony = 2
	check(byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::PolyFlags)) == 0x7e, "perf poly-flags 0x7F -> 0x7E (bits 0-1 = 2)",
		byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::PolyFlags)), 0x7e);
	check(byteAt(state.getPartProgramMain(part), progIdx(238)) == 0x55, "perf-mode NRPN113 leaves program byte 238 untouched (Polyphony gated)",
		byteAt(state.getPartProgramMain(part), progIdx(238)), 0x55);

	// 5b) Arp On/Off in a performance belongs to the part (manual p.143): poly_flags bit 4, set for On. The part's
	//     program byte 250 stays as it is - what the H8 does with the same NRPN.
	{
		const auto polyFlags = [&] { return byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::PolyFlags)); };
		const auto arp = [&](const PackedNRPN1 _v)
		{
			sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1), static_cast<uint8_t>(_v));
		};
		arp(PackedNRPN1::ArpegigatorOff);
		check(polyFlags() == 0x6e, "perf-mode Arp Off -> poly_flags 0x7E -> 0x6E (bit 4 only)", polyFlags(), 0x6e);
		arp(PackedNRPN1::ArpegigatorOn);
		check(polyFlags() == 0x7e, "perf-mode Arp On -> poly_flags bit 4 set again", polyFlags(), 0x7e);
		const auto progArp = byteAt(state.getPartProgramMain(part), progIdx(250));
		check(progArp == 0, "perf-mode Arp On/Off leaves program byte 250 untouched", progArp, 0);
	}

	// 5c) Latch (CC65) is a switch the firmware turns on from 64 up, and it stores 0/1 in program byte 247.
	static constexpr std::pair<uint8_t, uint8_t> latchCases[] = {{127, 1}, {63, 0}, {64, 1}, {0, 0}};
	for(const auto& [value, stored] : latchCases)
	{
		state.applyControlChange(part, static_cast<uint8_t>(MidiController::ArpLatch), value);
		const auto latch = byteAt(state.getPartProgramMain(part), progIdx(247));
		const auto what = "Latch CC65 " + std::to_string(value) + " -> program byte 247 == " + std::to_string(stored);
		check(latch == stored, what, latch, stored);
	}

	// 6) Unmapped CC (modulation wheel) is not a dump parameter -> not applied (caller marks dirty).
	check(!state.applyControlChange(part, static_cast<uint8_t>(MidiController::ModulationWheel), 100),
		"modwheel CC not applied (returns false)");

	// 7) Packed bit-fields. In
	//    performance mode a program-param edit on the part's channel writes the part program dump.
	const auto progByte = [&](size_t off) { return byteAt(state.getPartProgramMain(part), progIdx(off)); };

	// DrumOneShot: byte 237 bit 2. min (115) is odd, so a narrow field stores the 0-based paramValue,
	// not wire&mask — exercises the Case-2 write rule.
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 116); // DrumOneShotOn
	check(((progByte(237) >> 2) & 1) == 1, "DrumOneShot byte237 bit2 = 1 (on)");
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 115); // DrumOneShotOff
	check(((progByte(237) >> 2) & 1) == 0, "DrumOneShot byte237 bit2 = 0 (Case-2 paramValue, odd min)");

	// VocSibilanceType: byte 209 bit 4 (was unmapped).
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), 17);  // Noise
	check(((progByte(209) >> 4) & 1) == 1, "VocSibilanceType byte209 bit4 = 1");

	// ArpConstantPitch = bit 5, ArpOutputRanging = bit 6 (JSON had them swapped/mis-encoded).
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1), 71);    // ArpConstantPitchOn
	check(((progByte(209) >> 5) & 1) == 1, "ArpConstantPitch byte209 bit5 = 1");
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN110), 79);  // ArpOutputRangingOff
	check(((progByte(209) >> 6) & 1) == 1, "ArpOutputRanging byte209 bit6 = 1");

	// VocoderWidth: byte 253 bits 2-5 (mask 0x0f, not 0x1f); Case-2 paramValue (min 112).
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), 127); // VocoderWidth15
	check(((progByte(253) >> 2) & 0x0f) == 15, "VocoderWidth byte253 bits2-5 = 15");
	check(((progByte(253) >> 6) & 1) == 0, "VocoderWidth leaves bit6 clear (mask 0x0f)");

	// A filter slope selection turns a special type into a plain LPF, as the firmware and its front panel do
	// (BUG-10363); a plain type keeps its type.
	const auto filterNrpn = [&](const PackedNRPN1 _v)
	{
		sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1), static_cast<uint8_t>(_v));
	};
	filterNrpn(PackedNRPN1::FilterResHPFType);
	filterNrpn(PackedNRPN1::Filter12dbSlope);
	check(progByte(207) == 3, "slope on Res HPF -> byte207 = LPF", progByte(207), 3);
	check(progByte(208) == 0, "slope on Res HPF -> byte208 = 12 dB", progByte(208), 0);
	filterNrpn(PackedNRPN1::FilterHPFType);
	filterNrpn(PackedNRPN1::Filter24dbSlope);
	check(progByte(207) == 5, "slope on HPF keeps byte207 = HPF", progByte(207), 5);

	// Selecting a chorus type switches Ensemble and Rotary Speaker off
	const auto extraChorus = [&] { return byteAt(state.getPartProgramExt(part), Sysex::ProgramDataStart + 57); };
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::ExtraChorusTypes), 2);
	check(extraChorus() == 2, "ExtraChorusTypes -> ext byte 57 = 2", extraChorus(), 2);
	filterNrpn(PackedNRPN1::Filter12dbSlope);
	check(extraChorus() == 2, "another setting of the same NRPN keeps ext byte 57", extraChorus(), 2);
	filterNrpn(PackedNRPN1::ChorusTypePhaser);
	check(extraChorus() == 0, "ChorusType -> ext byte 57 = 0", extraChorus(), 0);

	// NRPN 7/120 switches one FM button per message, as the firmware's FM keys send it (BUG-10331): 0-2 switch
	// FM 1*3 / 2*3 / Noise (program-ext byte 3 bits 0-2) on, 3-5 that one off. It is not the bit field: 4 = 2*3 off.
	const auto fmFlags = [&] { return byteAt(state.getPartProgramExt(part), progIdx(3)) & 0x07; };
	const auto fmNrpn = static_cast<uint16_t>(NRPN::FMOnOffOptionsForEachButton);
	sendNrpn(state, part, fmNrpn, fmButtonSelector(2, true));
	check(fmFlags() == 4, "FM Noise on -> ext byte 3 bits 0-2 = 4", fmFlags(), 4);
	sendNrpn(state, part, fmNrpn, fmButtonSelector(0, true));
	check(fmFlags() == 5, "FM 1*3 on -> ext byte 3 bits 0-2 = 5", fmFlags(), 5);
	sendNrpn(state, part, fmNrpn, 4);
	check(fmFlags() == 5, "FM selector 4 switches 2*3 off, it does not set the field to 4", fmFlags(), 5);
	sendNrpn(state, part, fmNrpn, fmButtonSelector(2, false));
	check(fmFlags() == 1, "FM Noise off -> ext byte 3 bits 0-2 = 1", fmFlags(), 1);
	check(!state.applyControlChange(part, synthLib::MC_DATAENTRYMSB, 6), "FM selector 6 is not applied");
	sendNrpn(state, part, fmNrpn, fmButtonSelector(0, false));
	check(fmFlags() == 0, "FM 1*3 off -> ext byte 3 bits 0-2 = 0", fmFlags(), 0);

	// UnisonVoices: byte 238 bits 2-6 use a non-linear firmware encoding (measured by poking the H8,
	// novaRomMap "unison"): Off=field16, On/2v=field24, then count=voices-2. The generic packed rule
	// stored a wrong linear value -> "unison resets to Off on reload" (the reported bug). Encode must
	// reproduce the firmware field, and nova::decodeUnisonVoices must invert it back to the UI value.
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 85); // 4-voice
	check(((progByte(238) >> 2) & 0x1f) == 26, "UnisonVoices 4-voice -> byte238 field == 26",
		(progByte(238) >> 2) & 0x1f, 26);
	check(decodeUnisonVoices(static_cast<uint8_t>((progByte(238) >> 2) & 0x1f)) == 4, "field 26 decodes to UI 4");
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 82); // On
	check(((progByte(238) >> 2) & 0x1f) == 24, "UnisonVoices On -> byte238 field == 24",
		(progByte(238) >> 2) & 0x1f, 24);
	check(decodeUnisonVoices(static_cast<uint8_t>((progByte(238) >> 2) & 0x1f)) == 1, "field 24 decodes to UI 1 (On)");
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 81); // Off
	check(((progByte(238) >> 2) & 0x1f) == 16, "UnisonVoices Off -> byte238 field == 16",
		(progByte(238) >> 2) & 0x1f, 16);
	check(decodeUnisonVoices(static_cast<uint8_t>((progByte(238) >> 2) & 0x1f)) == 0, "field 16 decodes to UI 0 (Off)");
	check((progByte(238) & 0x03) == (0x55 & 0x03), "UnisonVoices edits leave Polyphony bits 0-1 intact");
	sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), 85); // leave at 4-voice for the round-trip below

	// ===== Effects-block routing (Part FX vs Program FX) =====
	// The effects block exists twice: in the part's program (main 254-285 + ext 56-71) and in the part's
	// own block inside the performance. A part uses exactly ONE of them, chosen by its Part-FX flag, and
	// the device applies an FX edit only to that one (manual p.122). State must route the same way — a
	// write into the inactive copy is a value the device never applied, and it surfaces the moment the
	// flag flips or the dump is saved and restored.
	std::cout << "\neffects-block routing (Part FX vs Program FX):\n";
	{
		feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended), -1,
			PerfPartExtOffset::PartSize * Sysex::PerfPartCount + 144));

		const auto perfFx    = [&](const size_t _o) { return byteAt(state.getPerfMain(), perfIdx(PerfPartOffset::FxBlock + _o)); };
		const auto perfExtFx = [&](const size_t _o) { return byteAt(state.getPerfExt(), Sysex::PerfDataStart + part * PerfPartExtOffset::PartSize + PerfPartExtOffset::FxBlock + _o); };
		const auto progExtFx = [&](const size_t _o) { return byteAt(state.getPartProgramExt(part), progIdx(ProgramFxBlock::ExtFirst + _o)); };
		const auto polyIdx   = perfIdx(PerfPartOffset::PolyFlags);

		// Selecting Part FX (selector 75) must clear poly_flags bit 6 (0 = Part, 1 = Program), the bit the
		// firmware itself writes for it.
		sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN84), static_cast<uint8_t>(PackedNRPN84::PartEffectsUsedPart));
		check(((byteAt(state.getPerfMain(), polyIdx) >> 6) & 1) == 0, "PartEffectsUsed=Part -> poly_flags bit6 == 0",
			(byteAt(state.getPerfMain(), polyIdx) >> 6) & 1, 0);
		check(state.usesPartFx(part), "usesPartFx() true after selecting Part FX");

		// Part FX: the edit goes into the part's own block and must NOT touch the program's.
		check(state.applyControlChange(part, static_cast<uint8_t>(MidiController::DistortionLevel), 100),
			"PART FX: CC90 DistortionLevel applied");
		check(perfFx(0) == 100, "PART FX: perf per-part FX byte (offset 12) == 100", perfFx(0), 100);
		check(progByte(254) == 0, "PART FX: program FX byte 254 untouched", progByte(254), 0);

		// The same routing has to hold for the extended half (ProgExt 56-71 <-> perf-ext part offsets 0-15).
		sendNrpn(state, part, static_cast<uint16_t>(NRPN::DistortionOutputLevel), 90);
		check(perfExtFx(2) == 90, "PART FX: perf-ext per-part FX byte (offset 2) == 90", perfExtFx(2), 90);
		check(progExtFx(2) == 0, "PART FX: program ext FX byte 58 untouched", progExtFx(2), 0);

		// Flip to Program FX (selector 76 -> bit6 = 1) and the same edits go the other way.
		sendNrpn(state, part, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN84), static_cast<uint8_t>(PackedNRPN84::PartEffectsUsedProgram));
		check(((byteAt(state.getPerfMain(), polyIdx) >> 6) & 1) == 1, "PartEffectsUsed=Program -> poly_flags bit6 == 1",
			(byteAt(state.getPerfMain(), polyIdx) >> 6) & 1, 1);
		check(!state.usesPartFx(part), "usesPartFx() false after selecting Program FX");

		check(state.applyControlChange(part, static_cast<uint8_t>(MidiController::DistortionLevel), 55),
			"PROGRAM FX: CC90 DistortionLevel applied");
		check(progByte(254) == 55, "PROGRAM FX: program FX byte 254 == 55", progByte(254), 55);
		check(perfFx(0) == 100, "PROGRAM FX: part's own FX block keeps its value (100, not clobbered)", perfFx(0), 100);

		sendNrpn(state, part, static_cast<uint16_t>(NRPN::DistortionOutputLevel), 44);
		check(progExtFx(2) == 44, "PROGRAM FX: program ext FX byte 58 == 44", progExtFx(2), 44);
		check(perfExtFx(2) == 90, "PROGRAM FX: part's own ext FX block keeps its value (90)", perfExtFx(2), 90);

		// Flipping the flag must not disturb the poly-flag bits sharing the byte (bits 0-1 = PartPolyphony).
		check((byteAt(state.getPerfMain(), polyIdx) & 0x03) == 2, "flag flips leave PartPolyphony bits 0-1 intact",
			byteAt(state.getPerfMain(), polyIdx) & 0x03, 2);

		// Program mode always uses the program's block, whatever the flag says (manual p.122).
		state.setPerformanceMode(false);
		check(!state.usesPartFx(part), "usesPartFx() false in program mode regardless of the flag");
		state.setPerformanceMode(true);
	}

	// 8) Global params -> global dump (0x0F main + 0x15 extended). Feed both, then edit a direct NRPN
	//    (GlobalMasterTune -> main[2]), a CC97 single param living in the global dump (MasterVolumeLevel
	//    -> main[7]), a packed NRPN1 that stores the absolute selector (MIDIClock -> main[6]), and an
	//    extended-dump param (SysexTransmissionDelay -> ext[19]).
	feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDump),         -1, 272));
	feed(state, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDumpExtended), -1, 288));
	const auto gIdx = [](const size_t _off) { return Sysex::GlobalDataStart + _off; };

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::GlobalMasterTune), 100);
	check(byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MasterTune)) == 100, "global MasterTune[2] == 100",
		byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MasterTune)), 100);

	check(state.applyControlChange(0, static_cast<uint8_t>(MidiController::MasterVolumeLevel), 50),
		"CC97 MasterVolume applied to global dump");
	check(byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)) == 50, "global MasterVolume[7] == 50",
		byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)), 50);

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1), static_cast<uint8_t>(PackedNRPN1::MIDIClockExternal));
	check(byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MidiClock)) == static_cast<uint8_t>(PackedNRPN1::MIDIClockExternal),
		"global MIDIClock[6] stores absolute selector (External)",
		byteAt(state.getGlobalMain(), gIdx(GlobalDumpOffset::MidiClock)), static_cast<uint8_t>(PackedNRPN1::MIDIClockExternal));

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::SysexTransmissionDelay), 99);
	check(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::SysexTxDelay)) == 99, "global ext SysexTxDelay[19] == 99",
		byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::SysexTxDelay)), 99);

	// 8b) Extended-dump packed globals: bit-fields store the 0-based value (selector - min), the full-byte
	//     PedalSw3 stores the absolute selector. Two flags share byte ext[16] (bits 1 and 2) and must not
	//     clobber each other. Mirrors novaController::parseGlobalDump's mask/shift decode.
	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), static_cast<uint8_t>(PackedNRPN113::BreathModeModMinus));
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::BreathMode)) >> 4) & 0x03) == 2, "global ext BreathMode[2] bits4-5 == 2 (Mod-)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::BreathMode)) >> 4) & 0x03, 2);

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), static_cast<uint8_t>(PackedNRPN113::PedalSw3SwitchI));
	check(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::PedalSw3)) == static_cast<uint8_t>(PackedNRPN113::PedalSw3SwitchI),
		"global ext PedalSw3[12] stores absolute selector (15)",
		byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::PedalSw3)), static_cast<uint8_t>(PackedNRPN113::PedalSw3SwitchI));

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), static_cast<uint8_t>(PackedNRPN100::KnobModePickup));
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::KnobMode)) >> 4) & 0x01) == 1, "global ext KnobMode[14] bit4 == 1 (Pickup)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::KnobMode)) >> 4) & 0x01, 1);

	// GlobalVelocitySensing shares ext[14] (bit3) with KnobMode (bit4) and is INVERTED: Hard(value 0)
	// stores bit3=1, Soft(value 1) stores bit3=0. Poking bit3 must leave KnobMode's bit4 intact.
	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), static_cast<uint8_t>(PackedNRPN100::GlobalVelocitySensingHard));
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::VelocitySensing)) >> 3) & 0x01) == 1, "global ext GVS[14] bit3 == 1 (Hard, inverted)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::VelocitySensing)) >> 3) & 0x01, 1);
	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), static_cast<uint8_t>(PackedNRPN100::GlobalVelocitySensingSoft));
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::VelocitySensing)) >> 3) & 0x01) == 0, "global ext GVS[14] bit3 == 0 (Soft, inverted)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::VelocitySensing)) >> 3) & 0x01, 0);
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::KnobMode)) >> 4) & 0x01) == 1, "KnobMode bit4 still 1 after GVS pokes (shared byte intact)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::KnobMode)) >> 4) & 0x01, 1);

	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), static_cast<uint8_t>(PackedNRPN100::GlobalProgramChangeTxOff));
	sendNrpn(state, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN100), static_cast<uint8_t>(PackedNRPN100::GlobalControllersTxOff));
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 1) & 0x01) == 1, "global ext GlobalProgramChangeTx[16] bit1 == 1 (Off)",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 1) & 0x01, 1);
	check(((byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 2) & 0x01) == 1, "global ext GlobalControllersTx[16] bit2 == 1 (Off) — shared byte intact",
		(byteAt(state.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 2) & 0x01, 1);

	// 9) getState/setState round-trip carries the edits through a fresh State.
	std::vector<uint8_t> serialized;
	state.getState(serialized);
	State restored;
	std::vector<synthLib::SMidiEvent> toDevice;
	restored.setState(toDevice, serialized);
	restored.setPerformanceMode(true);
	check(byteAt(restored.getPartProgramMain(part), progIdx(211)) == 77, "restored program byte 211 == 77",
		byteAt(restored.getPartProgramMain(part), progIdx(211)), 77);
	check(((byteAt(restored.getPartProgramMain(part), progIdx(238)) >> 2) & 0x1f) == 26, "restored UnisonVoices field == 26 (4-voice)",
		(byteAt(restored.getPartProgramMain(part), progIdx(238)) >> 2) & 0x1f, 26);
	check(byteAt(restored.getPerfMain(), perfIdx(PerfPartOffset::Detune)) == 30, "restored perf detune == 30",
		byteAt(restored.getPerfMain(), perfIdx(PerfPartOffset::Detune)), 30);
	check(byteAt(restored.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)) == 50, "restored global MasterVolume == 50",
		byteAt(restored.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)), 50);
	check(byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::SysexTxDelay)) == 99, "restored global ext SysexTxDelay == 99",
		byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::SysexTxDelay)), 99);
	check(((byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::BreathMode)) >> 4) & 0x03) == 2, "restored global ext BreathMode == 2",
		(byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::BreathMode)) >> 4) & 0x03, 2);
	check(((byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 1) & 0x03) == 0x03, "restored global ext TxFlags bits1-2 both set",
		(byteAt(restored.getGlobalExt(), gIdx(GlobalExtDumpOffset::TxFlags)) >> 1) & 0x03, 0x03);

	// 10) The drum map program mode plays goes through getState/setState too, and a state saved without one plays a
	// program, so it clears the one set before (BUG-10448).
	{
		State drums;
		drums.setDrumMap(State::DrumMap{3, 23, 5});
		std::vector<uint8_t> drumState;
		drums.getState(drumState);
		std::vector<synthLib::SMidiEvent> drumEvents;
		restored.setState(drumEvents, drumState);
		const auto& d = restored.getDrumMap();
		check(d && d->map == 3 && d->slot == 23 && d->channel == 5, "restored drum map d, slot 23, channel 6");
		restored.setState(drumEvents, serialized);
		check(!restored.getDrumMap(), "a state without a drum map clears it");
	}

	// ===== Program mode (buffer 9) — NOT covered by the performance-mode tests above =====
	// In program mode the active program is buffer 9 (prog9); writeField(ProgMain) targets prog9.
	std::cout << "\nprogram-mode edit application:\n";
	{
		State pm;
		pm.setPerformanceMode(false);
		feed(pm, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), 9, Sysex::ProgramMainDataSize));
		feed(pm, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended), 9, Sysex::ProgramExtDataSize));
		feed(pm, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDump),          -1, 272));
		feed(pm, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDumpExtended),  -1, 288));

		// Master volume (CC97 -> global[7]): global is mode-independent, so this MUST apply in program
		// mode too (isolates the master-volume bug as controller/UI-side, not device State-side).
		check(pm.applyControlChange(0, static_cast<uint8_t>(MidiController::MasterVolumeLevel), 42),
			"PROG: CC97 MasterVolume applied");
		check(byteAt(pm.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)) == 42, "PROG: global MasterVolume[7] == 42",
			byteAt(pm.getGlobalMain(), gIdx(GlobalDumpOffset::MasterVolume)), 42);

		// Program voice mode (Mono/Poly) is its own "Polyphony" param at program byte 238. It shares the
		// device's PackedNRPN113 with the performance per-part PartPolyphony (perf byte 10), routed by mode.
		// In PROGRAM mode the NRPN must reach the program's own byte 238 (Polyphony's program-mode-only apply
		// target), so the edited voice mode is saved by getState. (The device applies NRPN113 live - verified
		// on hardware via the editor; the full-dump approach did not take effect live and was dropped.)
		sendNrpn(pm, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN113), 2);	// Poly
		const auto prog = pm.createProgramDump(0);	// program mode -> prog9 (main + ext)
		const int polyBits = prog.size() > progIdx(238) ? (prog[progIdx(238)] & 0x03) : -1;
		check(polyBits == 2, "PROG: Polyphony NRPN113 -> program byte 238 bits0-1 == 2 (Poly)", polyBits, 2);

		// Arp On/Off is the program's own byte 250 in program mode, holding the selector (72 On, 73 Off).
		sendNrpn(pm, 0, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN1),
			static_cast<uint8_t>(PackedNRPN1::ArpegigatorOn));
		const auto arpProg = pm.createProgramDump(0);
		const int arpByte = arpProg.size() > progIdx(250) ? arpProg[progIdx(250)] : -1;
		check(arpByte == 72, "PROG: Arp On -> program byte 250 == 72", arpByte, 72);
	}

	// ===== Comprehensive round-trip coverage audit (every editable param) =====
	// For each param that carries a CC/NRPN, apply an edit and confirm nova::State writes it into a
	// cached dump (applyControlChange -> writeField returns true). Covered params survive
	// getState/setState losslessly (serialization is verbatim), so coverage == device-side round-trip.
	// Params with no CC/NRPN are dump-only (set by the firmware, not MIDI-editable) and excluded.
	// Informational — lists the uncovered editable params (the known recall gaps), does not fail.
	//
	// Run TWICE, once per Part-FX state. The 48 effects-block params take a different route in each (the
	// part's own block in the performance vs the block in its program), so one pass only ever guards one of
	// them - with an all-zero perf dump (poly_flags bit 6 = 0) every part is Part FX, and the Program-FX
	// write path would go completely unexercised.
	for(const bool partFx : {true, false})
	{
	std::cout << "\nround-trip coverage audit (editable params -> cached dump), "
	          << (partFx ? "Part FX" : "Program FX") << ":\n";
	{
		State audit;
		audit.setPerformanceMode(true);
		constexpr uint8_t ap = 0;	// audit part / channel
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), ap, Sysex::ProgramMainDataSize));
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpExtended), ap, Sysex::ProgramExtDataSize));
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::PerformanceDump),     -1, Sysex::PerfHdrSize + Sysex::PerfPartSize * Sysex::PerfPartCount));
		// The 0x20 dump carries the per-part EXTENDED effects block, where the extended FX edits below land
		// while the part is on Part FX.
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::PerformanceDumpExtended), -1, PerfPartExtOffset::PartSize * Sysex::PerfPartCount + 144));
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDump),          -1, 272));
		feed(audit, makeDump(static_cast<uint8_t>(SysexMessageType::GlobalDumpExtended),  -1, 288));

		// An all-zero perf dump leaves every part on Part FX; select the pass's routing explicitly.
		sendNrpn(audit, ap, static_cast<uint16_t>(NRPN::MultiPurposePackedNRPN84),
			static_cast<uint8_t>(partFx ? PackedNRPN84::PartEffectsUsedPart : PackedNRPN84::PartEffectsUsedProgram));
		check(audit.usesPartFx(ap) == partFx, std::string("audit part routed via ") + (partFx ? "Part FX" : "Program FX"));

		auto applyEdit = [&](const Param& _p, const uint8_t _ch) -> bool
		{
			if(_p.cc != MidiController::None)
				return audit.applyControlChange(_ch, static_cast<uint8_t>(_p.cc), _p.maxValue);
			const auto raw = static_cast<uint16_t>(_p.nrpn);
			audit.applyControlChange(_ch, synthLib::MC_NRPNMSB, static_cast<uint8_t>((raw >> 8) & 0x7f));
			audit.applyControlChange(_ch, synthLib::MC_NRPNLSB, static_cast<uint8_t>(raw & 0x7f));
			return audit.applyControlChange(_ch, synthLib::MC_DATAENTRYMSB, _p.maxValue);
		};

		using Getter = const Param& (*)(uint32_t);
		auto auditList = [&](const char* _label, const uint32_t _count, const Getter _get, const uint8_t _ch) -> int
		{
			int editable = 0, covered = 0;
			std::string uncovered;
			for(uint32_t i = 0; i < _count; ++i)
			{
				const Param& p = _get(i);
				if(p.cc == MidiController::None && p.nrpn == NRPN::None)
					continue;	// dump-only / placeholder — not MIDI-editable
				++editable;
				if(applyEdit(p, _ch))
					++covered;
				else
					uncovered += " " + p.getName();
			}
			std::cout << "  " << _label << ": " << covered << "/" << editable << " editable params persist\n";
			if(!uncovered.empty())
				std::cout << "    uncovered:" << uncovered << "\n";
			return covered;
		};

		const int coveredSingle = auditList("single", getSingleParamCount(), getSingleParam, ap);
		const int coveredMulti  = auditList("multi ", getMultiParamCount(),  getMultiParam,  ap);
		const int coveredGlobal = auditList("global", getGlobalParamCount(), getGlobalParam, 0);

		// Regression floors (coverage must not drop). Known uncovered:
		//  - single: 3 dedicated-handler/non-affine (ArpPartEditViaKlot, Vocoder{Input,Insert}Part).
		//    (DelayRatioType was merged into DelayRatio as values 11-12, so it now round-trips.)
		//  - multi : 11 group-C per-part params (not in any requestable dump) + EffectsConfig/ArpOutputMIDIChannel
		//            which DO round-trip via their single-param twin (MultiOrSingle — counted uncovered here only
		//            because the per-part list has no g_partLayout entry for them).
		//  - global: the bulk uncovered are the 128 ExternalPart* params (external-MIDI parts; performance dump
		//            336-447, unmapped) plus the documented non-serializable (group A), device-global comms, and
		//            transient edit-selector params.
		check(coveredSingle >= 324, "single-param round-trip coverage >= 324", coveredSingle, 324);
		check(coveredMulti  >= 13,  "multi-param round-trip coverage >= 13",   coveredMulti,  13);
		check(coveredGlobal >= 16,  "global-param round-trip coverage >= 16",  coveredGlobal, 16);
	}
	}

	// Names: a byte above 0x7f would make the dump invalid
	{
		std::vector<uint8_t> dump(20, 0x11);
		writeName(dump.data(), dump.size(), 2, "B\xc3\xa4ss 1");
		check(readName(dump.data(), dump.size(), 2) == "B?ss 1", "a character the synth does not have becomes a question mark");
		check(dump[1] == 0x11 && dump[8] == ' ' && dump[17] == ' ' && dump[18] == 0x11, "a name fills its 16 bytes and no others");
	}

	// OS files: the packets of an image in any order, some of them fragments or there twice, but none missing
	{
		const auto packet = [](const uint8_t _counter)
		{
			std::vector<uint8_t> m{0xf0, 0x00, 0x20, 0x29, 0x01, 0x24, 0x7f, 0x7e, 0, 0, 0, 0, 0, _counter, 0, 32, 0};
			m.resize(m.size() + 32 * 16, _counter);
			m.push_back(0xf7);
			return m;
		};
		auto fragment = packet(1);
		fragment.resize(59);

		std::vector<uint8_t> data;
		check(RomLoader::decodeSysex(data, {packet(2), fragment, packet(0), packet(1), packet(1)}) && data.size() == 3 * 32 * 14,
			"an OS image is complete", static_cast<int>(data.size()), 3 * 32 * 14);
		data.clear();
		check(!RomLoader::decodeSysex(data, {packet(0), packet(2)}), "an OS file that lacks a packet is refused");

		const auto rom = [](const std::string& _model)
		{
			std::vector<uint8_t> r(0x200, 0);
			std::copy(_model.begin(), _model.end(), r.begin() + 0x110);
			return RomLoader::isValidRom(r);
		};
		check(rom("NOVATION S2 SUPERNOVA RACK") && rom("NOVATION S2 NOVA 4OCT KBD"), "ROMs of the second generation are accepted");
		check(!rom("NOVATION SUPERNOVA") && !rom("NOVATION NOVA") && !RomLoader::isValidRom({1, 2, 3}), "any other ROM is refused");
	}

	// Edits of one thread, dumps of another
	{
		State state;
		const auto dump = makeDump(static_cast<uint8_t>(SysexMessageType::ProgramDumpToBuffer), 9, Sysex::ProgramMainDataSize);
		synthLib::SMidiEvent ev(synthLib::MidiEventSource::Device);
		ev.sysex.assign(dump.begin(), dump.end());
		state.receive(ev);
		std::thread edits([&]
		{
			for(int i = 0; i < 20000; ++i)
				state.applyControlChange(0, static_cast<uint8_t>(MidiController::FilterCutoffFreq), static_cast<uint8_t>(i & 0x7f));
		});
		size_t bad = 0;
		for(int i = 0; i < 20000; ++i)
		{
			state.receive(ev);
			bad += state.getActiveProgramMain(0).size() != dump.size();
		}
		edits.join();
		check(!bad, "a dump received while another thread edits stays whole");
	}

	// The LFOs of a voice DSP that paused go on where they would be, had it run
	{
		constexpr uint32_t base = 0x86, voiceStride = 0x3b, lfoStride = 5;
		const auto addr = [&](const uint32_t _lfo) { return base + (_lfo >> 1) * voiceStride + (_lfo & 1) * lfoStride; };

		const dsp56k::DefaultMemoryValidator validator;
		dsp56k::Memory paused(validator, 0x1000), running(validator, 0x1000);

		const auto step = [&](dsp56k::Memory& _memory)
		{
			// one goes down, one is still, the others run up to audio rate
			constexpr uint32_t rates[IdleLfos::LfoCount] = {429, 0, 1, 0xffff00, 70001, 1234567, 17, 3000};
			for(uint32_t i = 0; i < IdleLfos::LfoCount; ++i)
				_memory.set(dsp56k::MemArea_Y, addr(i), (_memory.get(dsp56k::MemArea_Y, addr(i)) + rates[i]) & 0xffffff);
		};

		for(uint32_t i = 0; i < IdleLfos::LfoCount; ++i)
		{
			for(auto* memory : {&paused, &running})
			{
				memory->set(dsp56k::MemArea_Y, addr(i), 0x7ff000 + i);
				memory->set(dsp56k::MemArea_Y, addr(i) + 1, 0xabcdef);
			}
		}

		IdleLfos lfos(base);
		int measured = 0;
		for(; measured < 5000 && !lfos.ratesValid(); ++measured)
		{
			lfos.measure(paused);
			step(paused);
			step(running);
		}
		check(lfos.ratesValid(), "the LFO rates are known after a while", measured);

		constexpr uint32_t frames = 123457;
		for(uint32_t i = 0; i < frames; ++i)
			step(running);
		lfos.advance(paused, frames);

		for(uint32_t i = 0; i < IdleLfos::LfoCount; ++i)
		{
			const auto a = paused.get(dsp56k::MemArea_Y, addr(i)), b = running.get(dsp56k::MemArea_Y, addr(i));
			check(a == b, "LFO " + std::to_string(i) + " is where it would be", static_cast<int>(a), static_cast<int>(b));
		}
		check(paused.get(dsp56k::MemArea_Y, addr(1) + 1) == 0xabcdef, "an LFO that stands still keeps its random value");
		check(paused.get(dsp56k::MemArea_Y, addr(0) + 1) < 0x800000, "an LFO that started another cycle has a new random value");

		IdleLfos unknown(0);
		for(int i = 0; i < 5000; ++i)
			unknown.measure(paused);
		check(!unknown.ratesValid(), "without a known voice program no rate gets valid, such a DSP never pauses");
	}

	std::cout << (g_failures ? "FAILED" : "PASSED") << " (" << g_failures << " failures)\n";
	return g_failures ? 1 : 0;
}
