#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "firmwareHacks.h"

// UI commands run on the board worker thread and call the v1.05 screen, cursor and encoder routines.
namespace jadeLib
{
	class Jade;
}

namespace jadeLib::fw
{
	// Hover-to-highlight: built and validated (the highlight follows the
	// pointer, deduped per field, restricted to parameter edit pages) but
	// DISABLED — following the mouse did not feel right in use. Fields are
	// selected by clicking, as before. Flip this to re-enable it everywhere:
	// the driver drops hover requests and both editors stop sending them.
	constexpr bool kHoverFocusEnabled = false;

	class UiDriver
	{
	public:
		explicit UiDriver(Jade& _board) : m_board(_board) {}

		// ===== requests — board worker thread only =====

		// Navigate to a firmware screen id (see uiScreenNames.h). Same-mode
		// targets render buttonlessly; cross-mode goes through the real mode
		// key (the audio engine must switch); modals fall back to key paths.
		void jumpToScreen(uint8_t _id);

		// Click at LCD character cell (_cy 0..9, _cx 0..52; 6x8 px cells).
		// Row 0 = title (tone-select slots), rows 1..8 = focus the nearest
		// field, row 9 = the F1..F6 soft-key labels.
		void clickCell(int _cy, int _cx);

		// Move the highlight to the field under a character cell as the mouse
		// passes over it. Cheap to call repeatedly: once the screen's field map
		// is built this resolves the cell without touching the firmware, and it
		// does nothing at all unless the resolved field actually changed.
		// Ignored on screens where moving the cursor has side effects (see
		// allowsHoverFocus) and while another UI action is still pending.
		void hoverCell(int _cy, int _cx);

		// Double-click a field cell: focus it and restore the value carried by
		// the bundled initialized-patch dump. The firmware's field descriptor
		// resolves the actual temporary-patch byte, so this also follows the
		// active tone and works from Palette. Applied through the stock edit path.
		void doubleClickCell(int _cy, int _cx, const std::vector<uint8_t>& _initPatch);
		void doubleClickCell(int _cy, int _cx) { doubleClickCell(_cy, _cx, {}); }

		// Turn the VALUE encoder by +-N detents (edits the focused field).
		// Deltas arriving while a deferred action (e.g. the click that focused
		// the field) still waits for task-4 context are held back and flushed
		// once it ran — releasing them early would edit the previous field.
		void encoderDrag(int _detents);
		// Location-aware form used by LCD gestures. On Palette, vertical motion
		// over the left-hand parameter names scrolls the parameter lane with the
		// firmware cursor keys; elsewhere it remains a value-encoder drag. Returns
		// true only when the gesture may have edited a parameter.
		bool encoderDragAt(int _detents, int _cellY, int _cellX);

		// LCD pointer-drag model. A complete vertical travel maps to the focused
		// field's complete raw range, independently of gesture speed. The travel
		// is tiered by value count so small enums do not need the same distance as
		// wide numeric fields. _start resets the fractional carry for a new gesture;
		// _pixels is an incremental signed movement.
		void encoderDragFixed(bool _start, int _pixels);
		bool encoderDragFixedAt(bool _start, int _pixels, int _cellY, int _cellX);

		// ===== pump — called by Jade =====

		// True while a deferred action waits for task-4 context. Only this class
		// of work needs per-instruction stepping; palette key-navigation paces
		// itself from process() and must not disable the SLEEP fast-forward.
		bool hasDeferredWork() const { return m_work.kind != Work::kNone; }
		// True while any UI action is still in flight — deferred work or a
		// palette navigation draining its key-tap backlog. Value flushes and
		// live-record publications hold off until this clears.
		bool hasPendingWork() const { return hasDeferredWork() || m_paletteNav.active || m_paletteResetPending; }
		// Encoder deltas waiting behind the one currently latched in DR31H. Used
		// by the board's trailing live-record sync: periodic snapshots may be
		// taken between acknowledged chunks, but the final one must wait until
		// the complete gesture has reached the firmware.
		bool hasQueuedEncoderDeltas() const { return m_heldDrag != 0; }

		// Called after every H8 instruction while work is pending: runs the
		// deferred action when the PC sits at task 4's event-loop head (the
		// only context whose stack is sized for the firmware's render chain).
		void onInstructionBoundary();

		// Called once per rendered sample: key-tap releases, jump sequencing,
		// work-nudge timeouts.
		void process();

	private:
		// Per-screen cursor spans read from the firmware field/formatter tables.
		struct FieldMap
		{
			uint8_t scr = 0xff;
			uint16_t slot = 0;	// per-screen persistent ordinal slot (0 = cache only)
			int count = 0;
			struct Field { uint8_t ordinal, cy, cx0, cx1; } fields[64];
		};

		struct Work
		{
			enum Kind { kNone, kClick, kHover, kRender, kSetField, kResetField, kResetFocusedField };
			Kind kind = kNone;
			int a = 0, b = 0;
			int retries = 0;
			uint64_t deadline = 0;	// samples; re-nudge task 4 when exceeded
		};

		struct JumpState
		{
			bool active = false;
			uint8_t target = 0;
			int steps = 0;
			bool waiting = false;	// tap issued, watching scr_id
			uint8_t preTapScr = 0;
			bool tappedModeKey = false;
			uint64_t deadline = 0;
			uint64_t settleUntil = 0;
		};

		// one panel key held for a scan period, released by process()
		struct Tap
		{
			bool active = false;
			int row = 0, col = 0;
			uint64_t releaseAt = 0;
		};

		// Palette screens have one vertical parameter lane and four horizontal
		// tone columns. They do not use the ordinary per-screen cursor ordinal;
		// direct clicks are translated into the firmware's own cursor-key path.
		struct PaletteNav
		{
			bool active = false;
			int horizontal = 0;
			int vertical = 0;
			uint64_t nextAt = 0;
			// Each vertical cursor press is checked after its hold/settle period.
			// If the parameter lane did not change, the firmware hit an endpoint
			// and any queued motion continuing in that direction is discarded.
			bool awaitingVerticalResult = false;
			int lastVerticalDirection = 0;
			uint32_t parameterSignatureBefore = 0;
		};

		uint8_t currentScreen() const;
		uint64_t now() const;
		static uint64_t msToSamples(uint32_t _ms);

		void workPost(Work::Kind _kind, int _a, int _b);
		void tapKey(int _row, int _col);
		void jumpTap(int _row, int _col);
		void jumpAdvance();
		void readTextRow(int _row, char (&_out)[54]) const;
		bool isPaletteScreen() const;
		int paletteTone() const;
		uint32_t paletteParameterSignature() const;
		void beginPaletteClick(int _cy, int _cx);
		void scrollPalette(int _detents);
		void paletteAdvance();

		bool renderScreen(uint8_t _id);
		void setCursorOrdinal(uint8_t _ordinal);
		bool mapFields(uint8_t _scr);
		int  nearestFieldOrdinal(int _cy, int _cx) const;
		bool focusFieldAt(int _cy, int _cx);
		void executeHover(int _cy, int _cx);
		void executeClick(int _cy, int _cx);
		void executeResetField(int _cy, int _cx);
		void executeResetFocusedField();
		void executeSetField(int _ordinal, int _target);
		int focusedFieldMaximum() const;
		int fieldInitialRaw(uint16_t _id) const;
		int initialByteForDescriptor(uint16_t _id) const;
		int fieldStorageOffset(uint16_t _id) const;
		void queueEncoderDelta(int _detents);
		static constexpr int dragSpanPixelsForMaximum(const int _maximum)
		{
			const int valueCount = _maximum + 1;
			if (valueCount <= 4)
				return 50;
			if (valueCount <= 32)
				return 150;
			return 300;
		}

		Jade& m_board;
		Work m_work;
		JumpState m_jump;
		FieldMap m_fieldMap;
		Tap m_tap;
		Tap m_nudge;	// the task-4 wake nudge uses an unwired matrix position
		PaletteNav m_paletteNav;
		bool m_paletteResetPending = false;
		std::array<uint8_t, TempPatchSize> m_initPatch{};
		bool m_initPatchValid = false;
		// All encoder writes are queued until ISF10 has been acknowledged. DR31H
		// is a one-byte latch, so writing it twice before the firmware clears the
		// interrupt loses the first delta (the old wide-field reset bug).
		int m_heldDrag = 0;

		int m_fixedDragPixels = 0;
		int m_fixedDragRemainder = 0;
		int m_paletteScrollPixels = 0;
	};
}
