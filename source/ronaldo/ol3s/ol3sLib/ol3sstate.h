#pragma once

// Protocol-native mirror of the SE-70's per-session state: the temporary
// (edit) buffer record and the System Function block, exactly as they travel
// over sysex. The plugin saves and restores THIS, never the firmware's RAM:
// a saved session is a handful of DT1s any SE-70 (emulated or real) accepts.
//
// The mirror fills from every DT1 that passes through the board — host writes
// (editor edits, patch loads, setState replays) and the firmware's own RQ1
// replies (readMidiOut) — so a later single-byte edit collapses onto the
// record it modifies instead of accumulating, and receive() is idempotent.

#include "ol3smiditypes.h"
#include "ol3ssysex.h"

#include "synthLib/midiTypes.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace boss::ol3s
{
	class FactoryPresets;

	class State
	{
	public:
		// Tuner .. LCD Contrast, the range requestSystemFunction() reads.
		static constexpr uint32_t kSystemFunctionSize = 0x14;

		// Largest temp record any algorithm produces is 143 bytes; the RQ1
		// window the editor uses is 256, keep the mirror as wide.
		static constexpr uint32_t kTemporaryWindow = kDt1SegmentPayloadMax;

		// The record length is algorithm dependent (the SCR slot sits right
		// behind the payload). Without the layout tables the temp record can
		// be received but never emitted.
		void setFactoryPresets(const FactoryPresets* _presets) { m_presets = _presets; }

		bool receive(const uint8_t* _sysex, size_t _size);
		bool receive(const synthLib::SysexBuffer& _sysex) { return receive(_sysex.data(), _sysex.size()); }
		bool receive(const synthLib::SMidiEvent& _event) { return receive(_event.sysex); }
		bool receive(const std::vector<synthLib::SMidiEvent>& _events);

		// Algorithm held by the mirrored temp record, if its first byte is known.
		std::optional<Algorithm> getAlgorithm() const;

		// Length of the temp record for the mirrored algorithm, 0 if unknown.
		uint32_t getTemporaryRecordSize() const;

		bool isTemporaryComplete() const;
		bool isSystemComplete() const;

		// Everything mirrored, as messages a device accepts on the play
		// screen, in replay order: [System DT1] [Temp DT1] [SCR]. The SCR is
		// what makes the firmware copy the stored temp record into the live
		// patch (CSP upload), a bare DT1 only fills the stored record. Blocks
		// not fully received are skipped rather than emitted half-filled.
		void createDumps(std::vector<Buffer>& _dumps, uint8_t _deviceId) const;

		// Internal mirror updates without constructing/parsing a SysEx packet.
		bool writeTemporary(uint32_t _offset, const uint8_t* _data, size_t _size);
		bool readTemporary(std::vector<uint8_t>& _data) const;
		bool readSystem(std::vector<uint8_t>& _data) const;

		void clear();

	private:
		const FactoryPresets* m_presets = nullptr;

		std::array<uint8_t, kTemporaryWindow> m_temporary{};
		std::array<bool, kTemporaryWindow> m_temporaryValid{};

		std::array<uint8_t, kSystemFunctionSize> m_system{};
		std::array<bool, kSystemFunctionSize> m_systemValid{};
	};
}
