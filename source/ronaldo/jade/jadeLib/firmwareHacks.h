#pragma once

#include <cstdint>
#include <vector>

// Firmware introspection ("hacks"): everything that peeks at the Jade
// firmware's INTERNAL state (battery SRAM, H8 on-chip RAM) rather than
// talking to it through a documented interface (MIDI, front panel, LCD).
//
// Keep every such peek in this file so the coupling to firmware internals
// stays in one place.

namespace jadeLib
{
	class Jade;
}

namespace jadeLib::fw
{
	// SRAM address of the firmware UI's current-screen id (mcu.cpp: the
	// screen table index, sram[0x7db3]).
	constexpr uint16_t UiScreenAddr = 0x7db3;

	// Screen ids of the per-mode play screens (mcu.cpp play_of[]).
	constexpr uint8_t PatchPlayScreenId   = 0x00;
	constexpr uint8_t PatchCommonGeneralScreenId = 0x01;
	constexpr uint8_t PerformPlayScreenId = 0x22;
	constexpr uint8_t RhythmPlayScreenId  = 0x2b;

	// The four patch Tone Palette screens are contiguous. Performance mode has its own Part Palette.
	constexpr uint8_t TonePaletteFirstScreenId = 0x1e;
	constexpr uint8_t TonePaletteLastScreenId  = 0x21;
	constexpr uint8_t PartPaletteScreenId      = 0x2a;

	// ===== JD-990 v1.05 DT1 "Now Receiving" firmware bug =====
	// The DT1 router at 00:5862 tests bit 0 of the UI submode, switches DP to
	// page 0 to inspect the payload length, then forgets to restore page 8
	// before posting status 0x15. For payloads of three bytes or more, the MOV
	// at 00:5872 consequently writes the task-5 reload low byte at 00:F9F5
	// instead of the UI status byte at 08:F9F5. The reload changes from 10 to
	// 21 ticks, slowing envelopes and tone delay by approximately 2.1x.
	constexpr uint16_t UiSubmodeAddr                   = 0x7dba;
	constexpr uint16_t UiStatusMessageAddr             = 0xf9f5;
	constexpr uint32_t Task5ReloadLowAddr              = 0x00f9f5;
	constexpr uint16_t BrokenReceivingStatusWritePc    = 0x5872;
	constexpr uint8_t  ReceivingStatusMessage          = 0x15;

	// Screen id of the firmware UI page currently shown.
	uint8_t currentUiScreen(const std::vector<uint8_t>& _sram);

	// True on any of the three per-mode play screens. All three give the value
	// controls the same job - selecting a SOUND instead of editing a field - so
	// the editor gates its play-screen behaviour on this rather than on the
	// patch screen alone. Which one it is follows from playMode().
	bool isOnPlayScreen(const std::vector<uint8_t>& _sram);

	// SRAM byte holding which of the three play modes the unit is in. Same
	// address the CSP memOffs sniffer uses (see Jade::renderSample) and the one
	// fw::UiDriver calls kUiMode.
	constexpr uint16_t UiModeAddr = 0xccd5;

	enum class PlayMode : uint8_t { Patch = 0, Performance = 1, Rhythm = 2 };

	// Which mode the firmware is in. Anything the firmware has not written yet
	// (or an unexpected value) reads back as Patch, which is where it boots.
	PlayMode playMode(const std::vector<uint8_t>& _sram);

	// ===== Stack ("for Voice Overflow", System Setup > MIDI) =====
	// Several units that get the same MIDI share the notes between them, each
	// one is told its place: OFF, 1 of 2, 2 of 2, 1 of 3 ... 8 of 8. The
	// setting is not part of the System area a DT1 reaches. It is field 0x1A
	// of the firmware's System record (SRAM 0xCCD2, the record UiModeAddr is
	// in), and the MIDI handlers read it for every message, so a write takes
	// effect at once.
	constexpr uint16_t StackAddr = 0xccec;

	// With Stack on, the v1.05 RXI handler sends every byte it receives on to
	// MIDI out before it stores it, for the next unit of a chain of real
	// ones: 00:07EE TST.B @StackAddr, 00:07F2 BEQ over the BSR to the transmit
	// ring at 00:07F4. It does so byte by byte, also into the middle of a
	// dump the unit is sending, which then arrives broken. The units of a
	// stack here get their MIDI directly and the first unit's MIDI out is the
	// device's, to the editor and the host: they run with the branch taken
	// always (BRA for BEQ), and so never send anything on.
	constexpr uint8_t  StackThruCode[] = {0x15, 0xcc, 0xec, 0x16, 0x27, 0x02, 0x0e};	// from 00:07EE
	constexpr uint32_t StackThruBranchOffset = 4;	// of the BEQ in StackThruCode
	constexpr uint32_t StackThruBranchAddr = 0x07f2;
	constexpr uint8_t  StackThruBranchAlways = 0x20;	// BRA d:8

	// The byte for unit _number (1.._total) of _total units, 0 (OFF) for a single unit.
	constexpr uint8_t stackValue(const uint32_t _total, const uint32_t _number)
	{
		return _total < 2 ? 0 : static_cast<uint8_t>(_total * (_total - 1) / 2 + _number - 1);
	}

	// The v1.05 temporary patch occupies battery SRAM 0xCD90–0xCF75. Its 486 bytes are a permutation of the public SysEx record.
	constexpr uint32_t TempPatchSize         = 0x1E6;	// == sysex::PatchSize
	constexpr uint32_t TempPatchCommonSize   = 0x76;
	constexpr uint32_t TempPatchToneSize     = 0x5C;
	constexpr uint16_t TempPatchSramBase     = 0xCD90;	// common block (+ whole record)
	constexpr uint16_t TempPatchToneSramBase = 0xCE06;	// tone 0; stride TempPatchToneSize

	// SRAM offset holding public temp-patch byte _publicIndex (< TempPatchSize).
	uint16_t tempPatchSramOffset(uint32_t _publicIndex);
	// Inverse of tempPatchSramOffset, or -1 when the SRAM byte does not belong
	// to the temporary patch record.
	int32_t tempPatchPublicIndex(uint16_t _sramOffset);

	// The rhythm common block is in SysEx order. All 61 keys use the same 105-byte permutation.
	// Public key byte 19 reads as zero.
	constexpr uint16_t TempRhythmSramBase     = 0xDADA;	// common block
	constexpr uint16_t TempRhythmKeysSramBase = 0xDB14;	// key 0; stride 105

	// Extract the public 6524-byte rhythm setup out of a battery-SRAM snapshot,
	// exactly as the firmware's own RQ1 export would emit it. False if the
	// record fails the same validity gate (any source byte with bit 7 set).
	bool readTempRhythm(const std::vector<uint8_t>& _sram, std::vector<uint8_t>& _out);

	// Extract the public 486-byte temp patch straight out of a battery-SRAM
	// snapshot, exactly as the firmware's RQ1 export would emit it. False if
	// the record fails the validity gate (any source byte with bit 7 set —
	// impossible in a firmware-written record, so it flags a torn snapshot).
	bool readTempPatch(const std::vector<uint8_t>& _sram, std::vector<uint8_t>& _out);

	// ===== MIDI RX software ring (v1.05 RXI handler @0x744) =====
	// The firmware's SCI RX interrupt stores incoming bytes into a 512-byte
	// software ring in H8 on-chip RAM; when it overflows, the firmware
	// discards the ENTIRE backlog and shows "MIDI Buffer Full". The board
	// throttles MIDI-in delivery against this backlog (see Jade::renderSample).
	constexpr uint32_t MidiRxRingBase     = 0xFA0C;	// ring storage (on-chip RAM)
	constexpr uint32_t MidiRxRingSize     = 0x200;
	constexpr uint32_t MidiRxReadPtrAddr  = 0xFE1C;	// word index 0..0x1FF
	constexpr uint32_t MidiRxWritePtrAddr = 0xFE1E;	// word index 0..0x1FF

	// Bytes currently queued in that ring, read through the board's ordinary bus
	// (both index words live in on-chip RAM, so the read has no register side
	// effects). 0 while the indices are not initialised yet (early boot).
	uint32_t midiRxBacklog(Jade& _board);
}
