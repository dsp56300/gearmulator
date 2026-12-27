#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace nova
{
	// Which cached dump a parameter's byte lives in.
	enum class DumpTarget : uint8_t
	{
		None,
		ProgMain,	// program dump 0x00  (286 data bytes, data start = Sysex::ProgramDataStart)
		ProgExt,	// program extended 0x1E (88 data bytes, data start = Sysex::ProgramDataStart)
		PerfMain,	// performance dump 0x05 (per-part block addressed separately)
		PerfExt,	// performance extended 0x20 (per-part block addressed separately)
		GlobalMain,	// global dump 0x0F
		GlobalExt,	// global extended 0x15
	};

	// One mapping from a parameter to the byte (and bit-field) it occupies in a dump.
	// A parameter may have more than one field (e.g. mirrored into two dumps); a single
	// dump byte may hold several fields (packed bit-fields share an offset with disjoint masks).
	//
	// Encoding: the stored value occupies bits (mask << shift) of the byte. Writing a wire value
	// W (the value as it travels on MIDI: raw CC value, or for packed NRPNs the absolute selector
	// minValue+paramValue) is byte = (byte & ~(mask<<shift)) | ((W & mask) << shift). Reading back
	// is (byte >> shift) & mask. This matches pluginLib::MidiPacket pack/unpack with shiftLeft=0.
	struct DumpField
	{
		std::string_view name;
		DumpTarget target;
		uint16_t offset;	// data-byte offset within the dump (relative to the data start, not the sysex start)
		uint8_t mask;
		uint8_t shift;
		// Inverted bit-field: the firmware stores the complement of the parameter value within the mask
		// (e.g. GlobalVelocitySensing ext[14] bit3: Hard=1, Soft=0). Write/read apply ~value & mask.
		bool invert = false;
	};

	// True for a program-dump byte that belongs to the effects block (ProgramFxBlock, main 254-285 or
	// extended 56-71). The performance carries the same block per part, and a part uses exactly one of the
	// two copies, so these are the bytes whose dump target depends on the part's Part-FX flag rather than
	// being fixed - see State::resolveFxTarget. Both the write side (which copy an edit goes into) and the
	// read side (which copy the panel is filled from) must agree on this set, so they share this one test.
	bool isFxField(DumpTarget _target, uint16_t _offset);

	// The program dump byte layout (main 0x00 + extended 0x1E). The device keeps its cached dumps
	// coherent with NRPN/CC edits with it, the controller reads the parameters from a dump.
	const DumpField* getProgramLayout(size_t& _count);

	// ArpGateTime is a percentage, 1 to 99. A program that holds 0, as all factory programs do, plays the default. As an
	// edit, 0 changes nothing: the synth goes on with the gate time it had (BUG-10658)
	constexpr uint8_t ArpGateTimeDefault = 75;

	// UnisonVoices (program byte 238 bits 2-6) does NOT follow the generic linear DumpField rule. Its
	// encoding:
	//   UI 0 (Off)            -> field 16  (bit 4 = a constant the firmware always sets; on/off bit clear)
	//   UI 1 (On) / UI 2 (2v) -> field 24  (on bit set, count 0; the firmware aliases "On" and "2 voices")
	//   UI n (3..8 voices)    -> field 24 + (n - 2)   (count = voices - 2, stored in bits 0-2)
	// i.e. within the field: bit 4 const, bit 3 = on/off, bits 0-2 = voice count (where count 0 = 2 voices).
	// encode/decode are intentionally not perfect inverses: "2 voices" decodes back to "On" (same byte).
	uint8_t encodeUnisonField(uint8_t _packedSelector);   // PackedNRPN100 selector 81..89 -> 5-bit field
	uint8_t decodeUnisonVoices(uint8_t _field);           // 5-bit field ((byte238 >> 2) & 0x1f) -> UI 0..8
}
