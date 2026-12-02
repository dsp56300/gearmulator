#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "synthLib/midiTypes.h"

#include "common/rolandSysex.h"

// Jade (model 57H) DT1/RQ1 SysEx helpers.
//
// A Jade parameter address is four 7-bit digits packed into a 28-bit value
// (a0<<21 | a1<<14 | a2<<7 | a3). A "patch" or "performance" lives in one
// address area (top digit a0) and is transmitted as several DT1 messages — the
// firmware answers on sub-block bases (patch: common 0x76 + four 0x5C tones;
// performance: common 0x30 + eight 0x0C parts). A record's within-record byte
// offset is the low 14 bits of the address (a2<<7 | a3).
namespace jadeLib
{
	namespace fw
	{
		enum class PlayMode : uint8_t;
	}
}

namespace jadeLib::sysex
{
	constexpr uint8_t Roland        = 0x41;
	constexpr uint8_t Model         = 0x57;
	constexpr uint8_t CmdDT1        = 0x12;
	constexpr uint8_t CmdRQ1        = 0x11;
	constexpr uint8_t DefaultDevice = 0x10;
	constexpr rLib::sysex::Model RolandModel{{Model}, 1, 4};

	// MIDI that can change the record the board publishes: this unit's SysEx
	// (F0 41 dev 57) other than a data request (RQ1), program changes and bank
	// selects. Notes, clock, other controllers and other devices' SysEx cannot.
	inline bool changesLiveRecord(const synthLib::SMidiEvent& _ev)
	{
		const auto& s = _ev.sysex;
		if (!s.empty())
			return s.size() > 4 && s[0] == 0xf0 && s[1] == Roland && s[3] == Model && s[4] != 0x11;

		const auto status = _ev.a & 0xf0;
		return status == 0xc0 || (status == 0xb0 && (_ev.b == 0 || _ev.b == 32));
	}

	constexpr uint32_t PatchSize = 0x1E6;	// 486 bytes: common 0x76 + 4 tones 0x5C
	constexpr uint32_t PerfSize  = 0x90;	// 144 bytes: common 0x30 + 8 parts 0x0C

	// State area sizes for firmware v1.05.
	constexpr uint32_t SystemSize = 0x26;	// 38 bytes. The firmware bounds this area
											// itself: an oversized RQ1 returns exactly
											// 0x26 and stops. (No other area does.)
	constexpr uint32_t RhythmSize = 0x197C;	// 6524 bytes, == sizeof(SpecialSetup990)

	// Performance parts 0–6 use patch area 0x02. The rhythm part uses area 0x04.
	constexpr uint32_t PerfPartCount = 7;

	// Whether the plugin mirrors/restores performance mode. While false the state
	// is patch-only (System + TempPatch); the temp performance, its 7 part patches
	// and the rhythm setup are skipped so a load doesn't stall the firmware (see
	// stateBlocks() / State::createEssentialRequests()). Flip to true once
	// performance mode is wired up to restore the full mirror.
	constexpr bool g_performanceMode = false;

	// The firmware answers an RQ1 in chunks of at most this many bytes (after a
	// leading sub-block-sized message), and accepts the same on the way back in.
	constexpr uint32_t MaxDumpChunk = 0x100;

	// Address areas (a0 digit).
	constexpr uint8_t AreaSystem        = 0x00;
	constexpr uint8_t AreaTempPerf      = 0x01;
	constexpr uint8_t AreaTempPerfPatch = 0x02;
	constexpr uint8_t AreaTempPatch     = 0x03;
	constexpr uint8_t AreaTempRhythm    = 0x04;
	constexpr uint8_t AreaIntPerf       = 0x05;
	constexpr uint8_t AreaIntPatch      = 0x06;
	constexpr uint8_t AreaIntRhythm     = 0x07;
	constexpr uint8_t AreaCardSystem    = 0x08;
	constexpr uint8_t AreaCardPerf      = 0x09;
	constexpr uint8_t AreaCardPatch     = 0x0A;
	constexpr uint8_t AreaCardRhythm    = 0x0B;

	inline uint32_t makeAddress(uint8_t _a0, uint8_t _a1, uint8_t _a2, uint8_t _a3)
	{
		return (static_cast<uint32_t>(_a0) << 21) | (static_cast<uint32_t>(_a1) << 14) |
		       (static_cast<uint32_t>(_a2) << 7) | _a3;
	}

	inline uint8_t  areaOf(const uint32_t _address)   { return (_address >> 21) & 0x7F; }
	inline uint32_t offsetOf(const uint32_t _address) { return _address & 0x3FFF; }			// low 14 bits

	bool     isPatchArea(uint8_t _area);		// 0x03 / 0x06 / 0x0A
	bool     isPerfArea(uint8_t _area);			// 0x01 / 0x05 / 0x09
	bool     isRhythmArea(uint8_t _area);		// 0x04 / 0x07 / 0x0B
	uint32_t recordSizeForArea(uint8_t _area);	// PatchSize / PerfSize / RhythmSize / 0 (unhandled)

	synthLib::SysexBuffer buildDT1(uint32_t _address, const uint8_t* _data, size_t _n, uint8_t _device = DefaultDevice);
	synthLib::SysexBuffer buildRQ1(uint32_t _address, uint32_t _size, uint8_t _device = DefaultDevice);

	// Split a public 486-byte temp patch into the three DT1 messages the
	// firmware itself answers an RQ1 with (0x76 / 0x100 / 0x70), appended to
	// _out. Everything that publishes a temp patch uses this so a dump looks
	// identical whoever produced it (board, mirror, editor).
	void buildTempPatchDumps(const uint8_t* _patch, std::vector<synthLib::SysexBuffer>& _out);

	// Card-reference frame: a private, editor-only sysex block that records the
	// expansion a patch needs (its filename), so a stored/exported patch stays
	// self-describing. It is NEVER sent to a device: forEachDt1 (used by
	// reAddressToTemp / patchName / the dedup hash) skips any non-DT1 frame, so
	// appending it LAST to a patch dump is invisible to every existing consumer.
	//
	//   F0 7D 7E <version> <kind> <nameLen> <name...> [future fields] F7
	//
	// 7D is the non-commercial manufacturer id, 7E marks the frame as jade
	// patch metadata (not a SysexRemoteControl transport command). The prefix
	// up to and including the name is FROZEN: later versions only append fields
	// after the name, so a reader of an older version parses what it knows and
	// ignores the tail. That is why the name is length-prefixed rather than
	// running to the F7. _kind: 0 = SR-JV board, 1 = PCM data card.
	constexpr uint8_t CardRefSubId   = 0x7e;
	constexpr uint8_t CardRefVersion = 1;
	constexpr uint8_t CardKindSrJv   = 0;
	constexpr uint8_t CardKindPcm    = 1;

	synthLib::SysexBuffer buildCardRef(uint8_t _kind, const std::string& _name);

	// Remove every card-reference frame from a grouped dump, in place. Makes
	// re-tagging idempotent: a caller strips first, then appends the current
	// reference(s), so a patch never accumulates stale or duplicate cards no
	// matter how many times it is re-saved or the fitted card changes.
	void stripCardRefs(synthLib::SysexBuffer& _groupedDump);

	// Reconstruct the flat 486-byte public temp patch from a grouped temp-area
	// DT1 dump (whatever chunking it used). Bytes no DT1 covers stay 0. False
	// if the dump carries no temp-patch DT1. Lets callers inspect the patch
	// (e.g. which wave source each tone uses) without a device round-trip.
	bool extractTempPatch(const synthLib::SysexBuffer& _groupedDump, uint8_t _out[PatchSize]);

	// Which expansion slots a temp patch's four tones reference: EXP waves need
	// an SR-JV board, CARD waves a PCM data card. A patch can need BOTH or
	// neither. Reads the wave-source byte at the head of each 0x5C tone block.
	struct CardUsage { bool usesExp = false; bool usesCard = false; };
	CardUsage cardUsage(const synthLib::SysexBuffer& _groupedDump);

	// Extract every card reference from a grouped patch dump (each F0..F7 frame
	// scanned), in order. Frames of an unknown version whose frozen prefix is
	// still readable are returned; anything malformed is skipped. Empty when
	// the patch carries no reference.
	struct CardRef { uint8_t version; uint8_t kind; std::string name; };
	std::vector<CardRef> findCardRefs(const synthLib::SysexBuffer& _groupedDump);

	// Decoded DT1: address + a view into the message's payload bytes.
	struct Dt1View
	{
		uint32_t       address = 0;
		const uint8_t* data    = nullptr;
		size_t         dataLen = 0;
	};
	bool parseDT1(const synthLib::SysexBuffer& _msg, Dt1View& _out);

	// True if _msg is a Jade DT1 (F0 41 <dev> 57 12 ...) — the header check
	// alone, without parsing address or payload. The area is then _msg[5].
	bool isDt1(const synthLib::SysexBuffer& _msg);

	// Group a flat list of individual DT1 messages into per-record dumps: each
	// returned buffer is the concatenation of the DT1s making up one patch /
	// performance. Records are cut on their expected size (486 / 144), so a bank
	// of many temp-addressed dumps splits correctly. A card-reference frame stays
	// with the record it follows; other non-DT1 / unhandled-area messages are ignored.
	std::vector<synthLib::SysexBuffer> groupRecords(const std::vector<synthLib::SysexBuffer>& _messages);

	// True if the (grouped) dump's first DT1 lands in a performance area.
	bool isPerformanceDump(const synthLib::SysexBuffer& _groupedDump);

	// ...or in a rhythm-setup area. A rhythm dump is a different KIND of record
	// from a patch: 6524 bytes, and playing it means switching the unit to
	// RHYTHM mode.
	bool isRhythmDump(const synthLib::SysexBuffer& _groupedDump);

	// True if _msg is a DT1 for the System area.
	bool isSystemDt1(const synthLib::SysexBuffer& _msg);

	// Which play mode a DT1 belongs to matters on delivery: the firmware jumps
	// to the mode of any temp record it receives — a temp-patch DT1 arriving
	// in rhythm mode puts the unit back in patch mode — and a System write
	// received outside patch mode does the same. So a sender delivers only
	// DT1s belonging to the mode the unit is in, and orders System writes
	// before any mode change.
	//
	// True when delivering _msg to a unit in _mode leaves the mode alone: temp
	// records are gated on their own mode, everything else passes. System
	// passes too — its ordering is the sender's job, not this predicate's.
	bool belongsToPlayMode(const synthLib::SysexBuffer& _msg, fw::PlayMode _mode);

	// The name field of a patch / performance: 16 bytes at offset 0 of the
	// common block.
	constexpr uint32_t NameLength = 16;

	// The 16-byte patch/performance name from a grouped dump (the common block,
	// offset 0), trailing spaces/nulls trimmed. Empty if not found.
	std::string patchName(const synthLib::SysexBuffer& _groupedDump);

	// Render _name into the fixed 16-byte on-wire field: truncated, sanitized to
	// printable ASCII, space-padded so it fully overwrites a longer previous
	// name. The inverse of patchName().
	void patchNameBytes(const std::string& _name, uint8_t _out[NameLength]);

	// A copy of _groupedDump with its name field replaced (checksums fixed).
	// Frames the dump carries besides the DT1s - the card-reference block - are
	// passed through untouched, so this is safe on a stored patch. Identity when
	// the dump has no DT1 covering the name.
	synthLib::SysexBuffer withPatchName(const synthLib::SysexBuffer& _groupedDump, const std::string& _name);

	// One contiguous run of device memory that makes up part of the saved state.
	struct StateBlock
	{
		uint32_t address = 0;
		uint32_t size    = 0;
	};

	// Everything the plugin saves and restores: the System area plus every
	// temporary (edit buffer) area — temp performance, its seven part patches,
	// the temp patch and the temp rhythm setup. User/card banks are deliberately
	// excluded; they're the device's own permanent memory, not per-session state.
	const std::vector<StateBlock>& stateBlocks();

	// Re-address every DT1 in a grouped dump to the temporary patch / performance
	// area (offsets preserved, checksums fixed). Sending the result to the device
	// replaces the currently-playing patch/performance. Identity for dumps that
	// are already temp-addressed.
	synthLib::SysexBuffer reAddressToTemp(const synthLib::SysexBuffer& _groupedDump);
}
