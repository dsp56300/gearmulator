#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "novadumplayout.h"

#include "synthLib/midiTypes.h"

namespace nova
{
	// Mirrors the device's dumpable state — the 8 part programs, the program-mode current
	// program (buffer 9), the performance (main/arp/extended) and the global dump — plus a
	// program/performance mode flag and the drum map program mode plays.
	//
	// Two instances exist: one on the device side (novaLib) that acts as a cache (a dump
	// request whose data is already cached is answered directly instead of round-tripping
	// through the emulated H8), and one on the controller side that mirrors the same data.
	//
	// State holds raw sysex messages as received; it does not own or talk to the hardware,
	// so the device/controller decide what to forward.
	//
	// Every public function may be called from any thread: host automation applies its edits on the audio thread while
	// the message thread receives dumps. That is why the dumps are returned by value.
	class State
	{
	public:
		using Buffer = std::vector<uint8_t>;

		// Feed one incoming MIDI/sysex event. Recognized dumps are cached.
		// Returns true ONLY when a dump *request* was fully answered from the cache — then
		// _responses holds the reply and the caller must NOT forward the request to the H8.
		// Returns false otherwise (a cached dump still needs forwarding, or not recognized).
		bool receive(std::vector<synthLib::SMidiEvent>& _responses, const synthLib::SMidiEvent& _ev);
		void receive(const synthLib::SMidiEvent& _ev) { std::vector<synthLib::SMidiEvent> r; receive(r, _ev); }

		// Serialize the cached dumps + mode flag (appends, per the Device::getState contract).
		bool getState(std::vector<uint8_t>& _state) const;

		// Load cached dumps + mode from _state. Appends the dump events the caller should
		// forward to the device (to refresh its edit buffers) into _eventsToDevice.
		bool setState(std::vector<synthLib::SMidiEvent>& _eventsToDevice, const std::vector<uint8_t>& _state);

		void setPerformanceMode(const bool _perf) { const Lock lock(m_mutex); m_performanceMode = _perf; }
		bool isPerformanceMode() const { const Lock lock(m_mutex); return m_performanceMode; }

		// The drum map program mode plays, if it plays one. A drum map is selected, not dumped - the firmware plays its
		// 50 sounds from flash - so no dump carries it, and buffer 9 holds only the one sound shown on the panel. A
		// performance part needs none of this: the performance names its drum map, and loading it loads the map.
		struct DrumMap
		{
			uint8_t map;		// a-h = 0-7
			uint8_t slot;		// the sound shown on the panel, 0-49
			uint8_t channel;	// the MIDI channel it is selected on
		};
		void setDrumMap(const std::optional<DrumMap>& _drumMap) { const Lock lock(m_mutex); m_drumMap = _drumMap; }
		std::optional<DrumMap> getDrumMap() const { const Lock lock(m_mutex); return m_drumMap; }

		// Apply an outgoing Control Change (which may be part of an NRPN sequence) to the cached
		// dumps, so the cache stays coherent with parameter edits the device receives as NRPN/CC.
		// NRPN select messages (MSB/LSB) are remembered per channel; a Data Entry then patches the
		// dump byte the resolved parameter occupies. Returns true if the edit was applied (or was a
		// harmless NRPN-select that needs no dump change); false if the caller should markDirty()
		// because the edit could not be reflected in the cache (unmapped param, dump not yet cached).
		bool applyControlChange(uint8_t _channel, uint8_t _cc, uint8_t _value);

		// Mark the cache stale (e.g. after a parameter edit the cache could not apply, or a program
		// change). While dirty, dump requests are NOT answered from the cache — they go to the H8,
		// whose fresh response repopulates the cache and clears the flag.
		void markDirty() { const Lock lock(m_mutex); m_dirty = true; }
		bool isDirty() const { const Lock lock(m_mutex); return m_dirty; }

		// True when the part draws its effects from its OWN effects block in the performance rather than from
		// the block inside its program (poly_flags bit 6 == 0). This is
		// what the device itself follows when an FX edit arrives, so every read/write of an effects byte has to agree
		// with it. Program mode always uses the program's block (manual p.122), hence performance-mode only. False
		// while the performance dump is not cached (nothing to route to yet).
		bool usesPartFx(uint8_t _part) const;

		// Read an effects byte from the copy the part actually uses, addressed by its PROGRAM offset (the one
		// the layout tables use). For the params that share one device controller with a twin (Reverb Type and
		// Early Ref Level both live in byte 269 and are both sent on CC100): the twin's current value has to
		// be read back so the composed byte does not wipe it. Returns 0 if that dump is not cached.
		uint8_t readFxByte(uint8_t _part, uint16_t _progOffset) const;

		bool hasPerformance() const { const Lock lock(m_mutex); return !m_perfMain.empty() && !m_perfArp.empty() && !m_perfExt.empty(); }
		bool hasAllPartPrograms() const;

		// Forget the cached per-part programs. When a performance is sent to the device, the firmware loads a
		// program into every part from the performance's own stored program numbers, and only the firmware
		// knows which ones those are - so the next request must be answered by it rather than from these, which
		// still hold the parts of the performance before it (BUG-10333).
		void invalidatePartPrograms();
		bool hasGlobal() const { const Lock lock(m_mutex); return !m_globalMain.empty() && !m_globalExt.empty(); }

		Buffer getPerfMain() const { const Lock lock(m_mutex); return m_perfMain; }
		Buffer getPerfExt() const { const Lock lock(m_mutex); return m_perfExt; }
		Buffer getGlobalMain() const { const Lock lock(m_mutex); return m_globalMain; }
		Buffer getGlobalExt() const { const Lock lock(m_mutex); return m_globalExt; }
		Buffer getPartProgramMain(uint8_t _part) const;
		Buffer getPartProgramExt(uint8_t _part) const;

		// The program that actually feeds a part: the part's own in performance mode, the current program
		// (buffer 9) in program mode. This is the one selection rule writeField(), createProgramDump() and
		// answerRequest() all follow - use it instead of reaching for getPartProgramMain() directly, which
		// returns the part slot even in program mode where buffer 9 is what plays.
		Buffer getActiveProgramMain(uint8_t _part) const { const Lock lock(m_mutex); return activeProgramMain(_part); }
		Buffer getActiveProgramExt(uint8_t _part) const { const Lock lock(m_mutex); return activeProgramExt(_part); }

		// Build a self-contained program patch (the 0x00 main dump followed by the 0x1E extended dump,
		// when cached) for the given part: the program-mode current program (buffer 9) in program mode,
		// or the part's own program in performance mode. Empty if the main dump is not cached yet.
		Buffer createProgramDump(uint8_t _part) const;

		// Build a self-contained performance patch: the 0x05 main, 0x1B arp and 0x20 extended dumps
		// concatenated. Empty unless all three are cached (hasPerformance()).
		Buffer createPerformanceDump() const
		{
			const Lock lock(m_mutex);
			if(!hasPerformance())
				return {};
			Buffer out;
			out.reserve(m_perfMain.size() + m_perfArp.size() + m_perfExt.size());
			out.insert(out.end(), m_perfMain.begin(), m_perfMain.end());
			out.insert(out.end(), m_perfArp.begin(), m_perfArp.end());
			out.insert(out.end(), m_perfExt.begin(), m_perfExt.end());
			return out;
		}

		// Write one field into the cached dump (mode-aware, same rule as edit application) and return the
		// full, modified dump message so the caller can resend it to the device. For params that have no
		// usable per-target NRPN: resending the whole dump changes only the intended byte (not the
		// program/performance twin that shares the NRPN). Empty if the target dump is not cached.
		Buffer modifyAndGetDump(DumpTarget _target, uint8_t _part, uint16_t _offset, uint8_t _mask, uint8_t _shift, uint8_t _value);

	private:
		// A copy has a mutex of its own
		struct Mutex : std::recursive_mutex
		{
			Mutex() = default;
			Mutex(const Mutex&) {}
			Mutex& operator = (const Mutex&) { return *this; }
		};
		using Lock = std::lock_guard<std::recursive_mutex>;
		mutable Mutex m_mutex;

		const Buffer& activeProgramMain(uint8_t _part) const;
		const Buffer& activeProgramExt(uint8_t _part) const;

		bool cacheDump(const synthLib::SMidiEvent& _ev);
		bool answerRequest(std::vector<synthLib::SMidiEvent>& _responses, uint8_t _msgType) const;

		// Append a cached dump as a device-sourced event (skips empty buffers).
		static void appendDump(std::vector<synthLib::SMidiEvent>& _out, const Buffer& _dump, synthLib::MidiEventSource _source);

		// ===== Edit application (keep cached dumps coherent with NRPN/CC edits) =====

		// One write into a cached dump: the bits (mask << shift) of the byte at the dump's
		// data offset receive (wire & mask) << shift.
		struct ApplyTarget
		{
			DumpTarget target;
			uint16_t offset;
			uint8_t mask;
			uint8_t shift;
			bool invert = false;	// store the complement within the mask (see DumpField::invert)
			// Program-dump target of a param that shares its NRPN with a performance per-part param
			// (Polyphony vs PartPolyphony, both PackedNRPN113): apply it to the program dump only in
			// program mode, so editing the perf per-part value does not clobber the part's program byte.
			bool programModeOnly = false;
		};
		struct NrpnApply
		{
			uint8_t min;		// for packed NRPNs: the value range that selects this parameter
			uint8_t max;
			bool packed;
			ApplyTarget target;
			// UnisonVoices stores a non-linear firmware encoding in its field (see encodeUnisonField);
			// when set, applyNrpn maps the selector through that codec instead of the generic rule.
			bool unison = false;
			// A wide-field packed selector whose program byte is the 0-based index even though the
			// field could hold the NRPN wire value (e.g. LFO1Sync: program byte 0-34, NRPN 40-74).
			// Store the index, not the wire value, so the cached byte matches what the device reads
			// back from a program dump on reload.
			bool zeroBased = false;
			// OscN bend range stores a biased-by-52 semitone in the dump byte (not the packed selector
			// base or the 0-based index): byte = paramValue + 52. Set to 52 for those params, 0 otherwise.
			uint8_t dumpBias = 0;
		};

		void buildApplyMaps();
		bool applyNrpn(uint8_t _part, uint16_t _nrpn, uint8_t _value);
		bool applyCc(uint8_t _part, uint8_t _cc, uint8_t _value);
		// Point an effects-block write at the copy the part actually uses: its own block in the performance
		// when Part FX is on, otherwise the block in its program (where it already points). No-op for
		// everything else. Both copies share one layout, so this is a pure target/offset rebase.
		void resolveFxTarget(uint8_t _part, DumpTarget& _target, uint16_t& _offset) const;

		// The cached dump a target addresses for a part, and the offset its fields are relative to. Mode- and
		// part-aware (ProgMain/ProgExt pick the part's program or buffer 9; the Perf* dumps index the part's
		// block). Null if that dump is not cached, or the target cannot be addressed in the current mode.
		const Buffer* selectDump(uint8_t _part, DumpTarget _target, size_t& _dataStart) const;
		// Write the wire value into the field of the dump selected by target + part/mode. Returns
		// false if the target dump is not cached or the offset is out of range.
		bool writeField(uint8_t _part, const ApplyTarget& _t, uint8_t _wire);
		// Migrate a loaded program-main dump saved before the 0-based-selector fix: rewrite any
		// zeroBased selector byte that still holds its NRPN wire value to the 0-based index.
		// Idempotent - already-0-based bytes (new saves, device dumps) are below the base, untouched.
		void migrateZeroBasedSelectors(synthLib::SysexBuffer& _sysex) const;

		bool m_applyMapsBuilt = false;
		std::unordered_map<uint8_t, std::vector<ApplyTarget>> m_ccApply;		// cc number -> targets
		std::unordered_map<uint16_t, std::vector<NrpnApply>> m_nrpnApply;	// nrpn number -> targets

		struct NrpnSelect { uint8_t msb = 0xff; uint8_t lsb = 0xff; };
		std::array<NrpnSelect, 16> m_nrpnSelect;

		Buffer m_perfMain;                  // 0x05
		Buffer m_perfArp;                   // 0x1B
		Buffer m_perfExt;                   // 0x20
		std::array<Buffer, 8> m_progMain;   // 0x00, buffers 0-7
		std::array<Buffer, 8> m_progExt;    // 0x1E, buffers 0-7
		Buffer m_prog9Main;                 // 0x00, buffer 9 (program-mode current program)
		Buffer m_prog9Ext;                  // 0x1E, buffer 9
		Buffer m_globalMain;                // 0x0F
		Buffer m_globalExt;                 // 0x15
		bool m_performanceMode = false;
		std::optional<DrumMap> m_drumMap;
		bool m_dirty = true;                // cache invalid until populated by a dump
	};
}
