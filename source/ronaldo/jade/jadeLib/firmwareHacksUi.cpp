#include "firmwareHacksUi.h"

#include "firmwareHacks.h"
#include "jade.h"
#include "jadetypes.h"
#include "uiScreenNames.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace jadeLib::fw
{
	namespace
	{
		// v1.05 firmware entry points
		constexpr uint8_t  kUiPage          = 0x02;
		constexpr uint16_t kRenderScreenFn  = 0xda42;	// per-screen render dispatch (R0 = screen id)
		constexpr uint16_t kRenderCursorFn  = 0xdb27;	// cursor/status pass
		constexpr uint16_t kReadFieldFn     = 0x5af2;	// focused-field value -> SRAM 0x7FAC
		constexpr uint16_t kTask4LoopHead   = 0x464e;	// task 4 event-loop head (safe host-call context)

		// UI state in battery SRAM (see also firmwareHacks.h).
		constexpr uint16_t kCursorOrdinal   = 0x7dc4;	// live cursor ordinal cache
		// Per-screen persistent cursor ordinal. navigate_parameter_field
		// (v1.05 @0x25A5B) commits the new ordinal to BOTH the cache above and
		// @(0x7DC6 + screen_id) — so the slot is a plain function of the screen,
		constexpr uint16_t kCursorSlotBase  = 0x7dc6;
		constexpr uint16_t kCursorFieldId   = 0x7dbe;	// derived field id (word)
		constexpr uint16_t kFieldValue      = 0x7fac;	// kReadFieldFn result
		constexpr uint16_t kParameterContext = 0x7e86;	// record selector used by the descriptor resolver
		constexpr uint16_t kParameterTone    = 0x7e87;	// active patch tone / rhythm display index
		constexpr uint16_t kUiMode          = 0xccd5;	// 0=Patch 1=Performance 2=Rhythm
		constexpr uint16_t kLcdShadow       = 0x6a03;	// render target the DMA copies out
		constexpr uint32_t kLcdShadowSize   = 0x12fc;
		constexpr uint16_t kLcdTextVram     = 0x1800;	// SAD1 text block base in LCD VRAM

		constexpr uint32_t kRomPage5 = 0x50000;
		// Per-screen pointer to its 10-byte field descriptors. Each field record
		// starts with [field id word, formatter-descriptor pointer word].
		constexpr uint32_t kScreenFieldPointerTable = kRomPage5 + 0x649c;
		constexpr uint32_t kScreenFieldDescriptorSize = 10;

		// Per-parameter metadata, 8 bytes each, indexed by the field id at
		// kCursorFieldId. It lives in ROM on EP page 5: the UI code reads it as
		// @(disp,R4) and on the H8/500 an R4/R5-based access takes its page
		// from EP, not DP (H8500::pageForRegister), with the UI running EP=5.
		//   byte 1 = maximum raw value      byte 2 = packed-record additive bias
		//   byte 0 low nibble >= 11 = the parameter has no value
		//   byte 0 bit 7 = range is computed elsewhere, byte 1 is not the max
		constexpr uint32_t kDescriptorBase  = kRomPage5 + 0x85b8;
		constexpr uint32_t kDescriptorSize  = 8;
		// Base-pointer tables used by the firmware's descriptor resolver at
		// 02:378A. Descriptor byte 0's low nibble selects the resolver and byte 6
		// is added to the resulting SRAM base.
		constexpr uint32_t kContextBaseA = kRomPage5 + 0x6ece;
		constexpr uint32_t kContextBaseB = kRomPage5 + 0x6ee0;
		constexpr uint32_t kToneBase     = kRomPage5 + 0x6ef4;

		// Panel matrix positions (row << 4 | col), straight from the key paths.
		constexpr uint8_t kTapExit    = 0x17;
		constexpr uint8_t kTapFkey[6] = {0x25, 0x26, 0x27, 0x14, 0x15, 0x16};
		constexpr int     kNudgeRow = 0, kNudgeCol = 3;	// unwired position: wakes task 4 only

		constexpr uint32_t kKeyHoldMs = 68;	// closed contact long enough for a panel scan

		const UiScreenName* screenEntry(const uint8_t _id)
		{
			for (const auto& entry : kUiScreenNames)
			{
				if (entry.id == _id)
					return &entry;
			}
			return nullptr;
		}

		// Mode family a screen belongs to: 0=Patch, 1=Performance, 2=Rhythm,
		// -1 unknown (modals). Derived from the generated path's mode key.
		int familyOf(const UiScreenName* _entry, const std::vector<uint8_t>& _sram)
		{
			if (!_entry)
				return -1;
			if (_entry->id >= 0x40 && _entry->id <= 0x45)	// system screens render in any mode
				return _sram[kUiMode];
			switch (_entry->taps[2])
			{
				case 0x01: return 0;
				case 0x00: return 1;
				case 0x02: return 2;
				default:   return -1;
			}
		}
	}

	namespace
	{
		// Hover-follow only belongs on the parameter edit pages. On a play
		// screen the cursor picks which part of the patch number the dial
		// edits, and the effects pages drive their block diagram from it — on
		// those, moving the cursor because the mouse passed by would change
		// what the panel keys then do. Classified from the generated screen
		// titles rather than an id list so new screens fall out correctly;
		// note the match is on the "/Effects" SECTION, which deliberately
		// leaves the ordinary "Patch/Common Key Effects" page eligible.
		bool allowsHoverFocus(const UiScreenName* _entry)
		{
			if (!_entry || !_entry->title)
				return false;	// unknown screen (modal): leave the cursor alone
			const std::string title = _entry->title;
			return title.find("] Play") == std::string::npos &&
			       title.find("/Effects") == std::string::npos;
		}
	}

	uint8_t UiDriver::currentScreen() const
	{
		return m_board.sram()[UiScreenAddr];
	}

	uint64_t UiDriver::now() const
	{
		return m_board.samplesRendered();
	}

	uint64_t UiDriver::msToSamples(const uint32_t _ms)
	{
		return static_cast<uint64_t>(_ms) * static_cast<uint32_t>(g_sampleRate) / 1000;
	}

	// =========================================================================
	// requests
	// =========================================================================
	void UiDriver::jumpToScreen(const uint8_t _id)
	{
		if (!screenEntry(_id))
			return;
		if (_id == currentScreen())
		{
			workPost(Work::kRender, _id, 0);	// same screen: plain re-render
			return;
		}
		m_jump.active = true;
		m_jump.target = _id;
		m_jump.steps = 0;
		m_jump.waiting = false;
		m_jump.settleUntil = now();
	}

	void UiDriver::clickCell(const int _cy, const int _cx)
	{
		workPost(Work::kClick, _cy, _cx);
	}

	void UiDriver::encoderDrag(const int _detents)
	{
		queueEncoderDelta(_detents);
	}

	bool UiDriver::encoderDragAt(const int _detents, const int _cellY, const int _cellX)
	{
		if (isPaletteScreen() && _cellY >= 1 && _cellY <= 8 && _cellX < 28)
		{
			scrollPalette(_detents);
			return false;
		}
		encoderDrag(_detents);
		return true;
	}

	void UiDriver::encoderDragFixed(const bool _start, const int _pixels)
	{
		if (_start)
		{
			m_fixedDragPixels = 0;
			m_fixedDragRemainder = 0;
		}
		m_fixedDragPixels += _pixels;
	}

	bool UiDriver::encoderDragFixedAt(const bool _start, const int _pixels, const int _cellY, const int _cellX)
	{
		if (isPaletteScreen() && _cellY >= 1 && _cellY <= 8 && _cellX < 28)
		{
			if (_start)
				m_paletteScrollPixels = 0;
			m_paletteScrollPixels += _pixels;
			const int detents = m_paletteScrollPixels / 8;
			m_paletteScrollPixels -= detents * 8;
			scrollPalette(detents);
			return false;
		}
		encoderDragFixed(_start, _pixels);
		return true;
	}

	void UiDriver::queueEncoderDelta(const int _detents)
	{
		m_heldDrag += _detents;
	}

	void UiDriver::hoverCell(const int _cy, const int _cx)
	{
		if (!kHoverFocusEnabled)
			return;
		if (_cy < 1 || _cy > 8)
			return;	// title and soft-key rows have nothing to highlight

		const uint8_t scr = currentScreen();
		if (!allowsHoverFocus(screenEntry(scr)))
			return;

		// Once this screen's map exists the resolution is pure arithmetic, so
		// the common case (mouse moving within the same field) costs nothing
		// and never disturbs the firmware.
		if (m_fieldMap.scr == scr)
		{
			const int ordinal = nearestFieldOrdinal(_cy, _cx);
			if (ordinal < 0 || ordinal == m_board.sram()[kCursorOrdinal])
				return;
		}

		// Never queue behind a click/reset — those are explicit user intent.
		// A stale hover is worthless, so a newer one replaces a pending one.
		if (m_work.kind != Work::kNone && m_work.kind != Work::kHover)
			return;
		workPost(Work::kHover, _cy, _cx);
	}

	void UiDriver::doubleClickCell(const int _cy, const int _cx, const std::vector<uint8_t>& _initPatch)
	{
		m_initPatchValid = _initPatch.size() == m_initPatch.size();
		if (m_initPatchValid)
			std::copy(_initPatch.begin(), _initPatch.end(), m_initPatch.begin());
		workPost(Work::kResetField, _cy, _cx);
	}

	// =========================================================================
	// deferred work: run host-calls only in task 4's own context. Host-calling
	// from an arbitrary point runs the deep render call tree on whatever stack
	// happens to be live (another task's, an ISR's) — it can overflow it and
	// corrupt adjacent state. So actions are queued, task 4 is nudged awake
	// with a harmless scan edge, and the work runs when the PC passes task 4's
	// event-loop head: its own stack, no UI critical section, no ISR active.
	// =========================================================================
	void UiDriver::workPost(const Work::Kind _kind, const int _a, const int _b)
	{
		m_work.kind = _kind;
		m_work.a = _a;
		m_work.b = _b;
		m_work.retries = 0;
		m_work.deadline = now() + msToSamples(400);
		m_nudge = {true, kNudgeRow, kNudgeCol, now() + msToSamples(kKeyHoldMs)};
		m_board.isp().panelSetBit(kNudgeRow, kNudgeCol, true);
	}

	void UiDriver::onInstructionBoundary()
	{
		if (m_work.kind == Work::kNone)
			return;
		const auto& st = m_board.state();
		if (!(st.cp == kUiPage && st.pc == kTask4LoopHead))
		{
			// Task 4 can be busy for seconds (mode switch = CSP re-upload);
			// keep re-nudging it, drop the action if it stays busy far too long.
			if (now() < m_work.deadline)
				return;
			if (++m_work.retries <= 12)
			{
				m_work.deadline = now() + msToSamples(400);
				m_nudge = {true, kNudgeRow, kNudgeCol, now() + msToSamples(kKeyHoldMs)};
				m_board.isp().panelSetBit(kNudgeRow, kNudgeCol, true);
				return;
			}
			m_work.kind = Work::kNone;
			return;
		}
		const Work work = m_work;
		m_work.kind = Work::kNone;
		switch (work.kind)
		{
			case Work::kClick:      executeClick(work.a, work.b); break;
			case Work::kHover:      executeHover(work.a, work.b); break;
			case Work::kRender:   renderScreen(static_cast<uint8_t>(work.a)); break;
			case Work::kSetField:   executeSetField(work.a, work.b); break;
			case Work::kResetField: executeResetField(work.a, work.b); break;
			case Work::kResetFocusedField: executeResetFocusedField(); break;
			default: break;
		}
	}

	void UiDriver::process()
	{
		const auto releaseTap = [this](Tap& _tap)
		{
			if (_tap.active && now() >= _tap.releaseAt)
			{
				m_board.isp().panelSetBit(_tap.row, _tap.col, false);
				_tap.active = false;
			}
		};
		releaseTap(m_tap);
		releaseTap(m_nudge);
		jumpAdvance();
		paletteAdvance();

		// Range-mapped dragging derives its sensitivity from the field metadata only
		// after the press-to-focus action has landed. Small (up to 4 values), medium
		// (up to 32), and wide fields use 50, 150, and 300 pixels respectively for
		// their complete range. The numerator carry preserves sub-detent movement.
		if (m_fixedDragPixels && !hasPendingWork())
		{
			const int maximum = focusedFieldMaximum();
			if (maximum > 0)
			{
				const int spanPixels = dragSpanPixelsForMaximum(maximum);
				m_fixedDragRemainder += m_fixedDragPixels * maximum;
				const int detents = m_fixedDragRemainder / spanPixels;
				m_fixedDragRemainder -= detents * spanPixels;
				queueEncoderDelta(detents);
			}
			else if (maximum < 0)
			{
				// Some fields ask firmware code to calculate their limit at runtime
				// (wave/card-dependent lists). We cannot promise a full-span mapping
				// without that result, but they must remain editable: use a precise,
				// non-accelerated eight-pixel fallback.
				m_fixedDragRemainder += m_fixedDragPixels;
				const int detents = m_fixedDragRemainder / 8;
				m_fixedDragRemainder -= detents * 8;
				queueEncoderDelta(detents);
			}
			m_fixedDragPixels = 0;
		}

		// DR31H is a latch, not a FIFO. Emit at most one chunk and wait for the
		// firmware to acknowledge ISF10 before sending another. This preserves
		// large accelerated drags and values wider than int8 (for example 180).
		// Wait as well until the firmware is done with the last chunk, or a fast
		// drag keeps it busy and the sound never follows (see firmwareDigested);
		// the detents add up meanwhile and go in one chunk.
		if (m_heldDrag && !hasPendingWork() && !m_board.isp().encoderDeltaPending() && m_board.firmwareDigested())
		{
			const int detents = std::max(-127, std::min(127, m_heldDrag));
			m_heldDrag -= detents;
			m_board.isp().encoderDelta(static_cast<int8_t>(detents));
			m_board.beginFirmwareDigest();
		}
	}

	// =========================================================================
	// screen navigation
	// =========================================================================
	void UiDriver::tapKey(const int _row, const int _col)
	{
		m_tap = {true, _row, _col, now() + msToSamples(kKeyHoldMs)};
		m_board.isp().panelSetBit(_row, _col, true);
	}

	void UiDriver::readTextRow(const int _row, char (&_out)[54]) const
	{
		const auto& lcd = m_board.lcd();
		const auto& vram = lcd.memory();
		const uint32_t mask = static_cast<uint32_t>(vram.size()) - 1;
		const int pitch = lcd.configCr() + 1;
		for (int col = 0; col < 53; ++col)
		{
			const uint8_t ch = vram[(lcd.scrollSad1() + _row * pitch + col) & mask];
			_out[col] = static_cast<char>(ch >= 0x20 && ch < 0x7f ? ch : ' ');
		}
		_out[53] = 0;
	}

	bool UiDriver::isPaletteScreen() const
	{
		// Screen ids, never title text: the Part Palette title embeds the
		// user's performance name, and a record named "Palette" on an
		// ordinary screen must not divert clicks into palette navigation.
		const uint8_t scr = currentScreen();
		return (scr >= TonePaletteFirstScreenId && scr <= TonePaletteLastScreenId) ||
		       scr == PartPaletteScreenId;
	}

	int UiDriver::paletteTone() const
	{
		char status[54];
		readTextRow(9, status);
		const char* tone = std::strstr(status, "Tone");
		if (!tone || tone[4] < 'A' || tone[4] > 'D')
			return -1;
		return tone[4] - 'A';
	}

	uint32_t UiDriver::paletteParameterSignature() const
	{
		const auto& lcd = m_board.lcd();
		const auto& vram = lcd.memory();
		const uint32_t mask = static_cast<uint32_t>(vram.size()) - 1;
		const int textPitch = lcd.configCr() + 1;
		const int graphicsPitch = lcd.configAp() ? lcd.configAp() : textPitch;

		// FNV-1a over the left parameter lane only: text rows 1..8 and the
		// matching graphics cells. This includes both the names and firmware-
		// drawn selection mark, while excluding the tone values and status row.
		uint32_t hash = 2166136261u;
		const auto add = [&hash](const uint8_t _value)
		{
			hash ^= _value;
			hash *= 16777619u;
		};
		for (int row = 1; row <= 8; ++row)
			for (int col = 0; col < 28; ++col)
				add(vram[(lcd.scrollSad1() + row * textPitch + col) & mask]);

		const int charHeight = lcd.configFy() + 1;
		for (int pixelRow = charHeight; pixelRow < 9 * charHeight; ++pixelRow)
			for (int col = 0; col < 28; ++col)
				add(vram[(lcd.scrollSad2() + pixelRow * graphicsPitch + col) & mask]);
		return hash;
	}

	void UiDriver::beginPaletteClick(const int _cy, const int _cx)
	{
		if (_cy < 2 || _cy > 8)
			return;

		const int currentTone = paletteTone();
		int targetTone = currentTone;
		// The four value boxes are seven character cells wide, centred at
		// columns 31, 38, 45 and 52. Clicking the label half only changes lane.
		if (_cx >= 28)
			targetTone = std::clamp((_cx - 28) / 7, 0, 3);

		m_paletteNav.horizontal = currentTone >= 0 && targetTone >= 0 ? targetTone - currentTone : 0;
		m_paletteNav.vertical = _cy <= 4 ? -1 : (_cy >= 6 ? 1 : 0);
		m_paletteNav.awaitingVerticalResult = false;
		m_paletteNav.nextAt = now();
		m_paletteNav.active = m_paletteNav.horizontal != 0 || m_paletteNav.vertical != 0;
	}

	void UiDriver::scrollPalette(const int _detents)
	{
		if (!_detents)
			return;
		m_paletteResetPending = false;
		const bool wasActive = m_paletteNav.active;
		// Positive detents mean an upward drag: use CURSOR UP. Negative detents
		// mean wheel/drag down and therefore CURSOR DOWN.
		const int movement = -_detents;
		// Reversing direction is a new request, not cancellation of cursor presses
		// that have not happened yet. Replacing the backlog makes the first reverse
		// wheel notch take effect immediately, even at a list endpoint.
		if (m_paletteNav.vertical && ((m_paletteNav.vertical > 0) != (movement > 0)))
			m_paletteNav.vertical = std::clamp(movement, -64, 64);
		else
			m_paletteNav.vertical = std::clamp(m_paletteNav.vertical + movement, -64, 64);
		m_paletteNav.active = m_paletteNav.horizontal != 0 || m_paletteNav.vertical != 0;
		if (!wasActive)
			m_paletteNav.nextAt = now();
	}

	void UiDriver::paletteAdvance()
	{
		if (!m_paletteNav.active)
		{
			if (m_paletteResetPending && !m_tap.active && isPaletteScreen() && m_work.kind == Work::kNone)
			{
				m_paletteResetPending = false;
				workPost(Work::kResetFocusedField, 0, 0);
			}
			return;
		}
		if (m_tap.active || now() < m_paletteNav.nextAt)
			return;
		if (!isPaletteScreen())
		{
			m_paletteNav = {};
			m_paletteResetPending = false;
			return;
		}

		if (m_paletteNav.awaitingVerticalResult)
		{
			const bool moved = paletteParameterSignature() != m_paletteNav.parameterSignatureBefore;
			if (!moved && ((m_paletteNav.lastVerticalDirection > 0 && m_paletteNav.vertical > 0) ||
			               (m_paletteNav.lastVerticalDirection < 0 && m_paletteNav.vertical < 0)))
				m_paletteNav.vertical = 0;
			m_paletteNav.awaitingVerticalResult = false;
		}

		int row = 0, col = 0;
		if (m_paletteNav.horizontal > 0)
		{
			row = 4; col = 4; // CURSOR RIGHT
			--m_paletteNav.horizontal;
		}
		else if (m_paletteNav.horizontal < 0)
		{
			row = 4; col = 7; // CURSOR LEFT
			++m_paletteNav.horizontal;
		}
		else if (m_paletteNav.vertical > 0)
		{
			row = 4; col = 6; // CURSOR DOWN
			--m_paletteNav.vertical;
			m_paletteNav.lastVerticalDirection = 1;
			m_paletteNav.parameterSignatureBefore = paletteParameterSignature();
			m_paletteNav.awaitingVerticalResult = true;
		}
		else if (m_paletteNav.vertical < 0)
		{
			row = 4; col = 5; // CURSOR UP
			++m_paletteNav.vertical;
			m_paletteNav.lastVerticalDirection = -1;
			m_paletteNav.parameterSignatureBefore = paletteParameterSignature();
			m_paletteNav.awaitingVerticalResult = true;
		}
		else
		{
			m_paletteNav.active = false;
			return;
		}

		tapKey(row, col);
		m_paletteNav.nextAt = now() + msToSamples(kKeyHoldMs + 30);
	}

	void UiDriver::jumpTap(const int _row, const int _col)
	{
		m_jump.preTapScr = currentScreen();
		m_jump.tappedModeKey = _row == 0 && _col <= 2;
		m_jump.waiting = true;
		m_jump.deadline = now() + msToSamples(900);
		tapKey(_row, _col);
	}

	// State-aware sequencer: each step picks ONE action from the live screen —
	// a buttonless render when the target lives in the same mode, the real
	// mode key from a play screen for cross-mode jumps (the audio engine must
	// switch, CSP re-upload included), or key-path fallbacks for modals.
	void UiDriver::jumpAdvance()
	{
		if (!m_jump.active)
			return;
		const uint8_t cur = currentScreen();
		if (m_jump.waiting)
		{
			if (cur != m_jump.preTapScr)
			{
				m_jump.waiting = false;
				m_jump.settleUntil = now() + msToSamples(m_jump.tappedModeKey ? 1500 : 220);
			}
			else if (now() >= m_jump.deadline)
			{
				m_jump.waiting = false;	// key was a no-op on this screen; re-plan
				m_jump.settleUntil = now();
			}
			else
			{
				return;
			}
		}
		if (now() < m_jump.settleUntil)
			return;
		if (cur == m_jump.target)
		{
			m_jump.active = false;
			return;
		}
		if (++m_jump.steps > 12)
		{
			m_jump.active = false;
			return;
		}

		const auto* curEntry = screenEntry(cur);
		const auto* targetEntry = screenEntry(m_jump.target);
		const int curFamily = familyOf(curEntry, m_board.sram());
		const int targetFamily = familyOf(targetEntry, m_board.sram());

		if (curFamily >= 0 && curFamily == targetFamily)
		{
			// Same mode: buttonless render, deferred to task-4 context. The
			// render dispatch writes scr_id itself; the next advance observes it.
			if (m_work.kind == Work::kNone)
				workPost(Work::kRender, m_jump.target, 0);
			m_jump.settleUntil = now() + msToSamples(30);
			return;
		}
		if (curFamily >= 0 && targetFamily >= 0 && curFamily != targetFamily)
		{
			// Cross-mode: climb to the current mode's play screen first, then
			// the target's mode key (mode keys only act from play screens).
			static constexpr uint8_t playOf[3] = {PatchPlayScreenId, PerformPlayScreenId, RhythmPlayScreenId};
			if (cur != playOf[curFamily])
			{
				if (m_work.kind == Work::kNone)
					workPost(Work::kRender, playOf[curFamily], 0);
				m_jump.settleUntil = now() + msToSamples(30);
				return;
			}
			const uint8_t tap = targetEntry->taps[2];
			jumpTap(tap >> 4, tap & 0x0f);
			return;
		}
		// Fallbacks: real keys — direct F-edge, key-path suffix, mode key from
		// a play screen, else EXIT to climb.
		if (curEntry)
		{
			for (int k = 0; k < 6; ++k)
			{
				if (curEntry->fkey_to[k] == m_jump.target)
				{
					jumpTap(kTapFkey[k] >> 4, kTapFkey[k] & 0x0f);
					return;
				}
			}
			if (curEntry->tap_count < targetEntry->tap_count &&
				!memcmp(curEntry->taps, targetEntry->taps, curEntry->tap_count))
			{
				const uint8_t tap = targetEntry->taps[curEntry->tap_count];
				jumpTap(tap >> 4, tap & 0x0f);
				return;
			}
		}
		if (cur == PatchPlayScreenId || cur == PerformPlayScreenId || cur == RhythmPlayScreenId)
		{
			const uint8_t tap = targetEntry->taps[2];
			jumpTap(tap >> 4, tap & 0x0f);
			return;
		}
		jumpTap(kTapExit >> 4, kTapExit & 0x0f);	// EXIT: climb toward the play screen
	}

	// Run the firmware's render and cursor passes, then transfer the LCD image through the SED1335 ports.
	bool UiDriver::renderScreen(const uint8_t _id)
	{
		if (!m_board.hostCall(kUiPage, kRenderScreenFn, _id, /*dp*/0x08, /*ep*/0x05))
			return false;
		if (!m_board.hostCall(kUiPage, kRenderCursorFn, _id, /*dp*/0x08, /*ep*/0x05))
			return false;

		auto& lcd = m_board.lcd();
		lcd.writeCommand(0x46);	// CSRW
		lcd.writeData(kLcdTextVram & 0xff);
		lcd.writeData(kLcdTextVram >> 8);
		lcd.writeCommand(0x42);	// MWRITE, auto-incrementing
		const auto& sram = m_board.sram();
		for (uint32_t i = 0; i < kLcdShadowSize; ++i)
			lcd.writeData(sram[kLcdShadow + i]);
		return true;
	}

	// =========================================================================
	// Click-to-focus uses the firmware's own field table. Each 10-byte record
	// contains the parameter id, formatter pointer, LCD column/row, and four
	// navigation ordinals. The formatter supplies the displayed character width.
	// See v1.05 02:2312/23C8 (field rendering) and 02:1330 (cursor outline).
	// =========================================================================

	// Focusing a field = poke the ordinal (both the live cache and the
	// screen's persistent slot, exactly as the firmware's own cursor
	// navigation does) and re-render; the field id and the on-screen mark are
	// derived from it during that render.
	void UiDriver::setCursorOrdinal(const uint8_t _ordinal)
	{
		auto& sram = m_board.sram();
		sram[kCursorOrdinal] = _ordinal;
		if (m_fieldMap.slot)
			sram[m_fieldMap.slot] = _ordinal;
	}
	bool UiDriver::mapFields(const uint8_t _scr)
	{
		if (m_fieldMap.scr == _scr)
			return true;
		m_fieldMap = {};
		m_fieldMap.slot = static_cast<uint16_t>(kCursorSlotBase + _scr);

		// The cursor descriptor table ends at the 0xffff terminator.
		if (_scr >= 0x8d)	// number of entries in the v1.05 screen pointer table
			return false;
		const auto read16 = [this](const uint32_t _address)
		{
			return static_cast<uint16_t>(m_board.read8(_address) << 8 | m_board.read8(_address + 1));
		};
		const uint32_t table = kRomPage5 + read16(kScreenFieldPointerTable + _scr * 2);
		for (int ordinal = 1; ordinal <= 40; ++ordinal)
		{
			const uint32_t record = table + (ordinal - 1) * kScreenFieldDescriptorSize;
			if (record + kScreenFieldDescriptorSize > kRomPage5 + 0x10000 || read16(record) == 0xffff)
				break;
			const uint32_t formatter = kRomPage5 + read16(record + 2);
			if (formatter + 8 > kRomPage5 + 0x10000)
				continue;
			const uint8_t cx = m_board.read8(record + 4);
			const uint8_t cy = m_board.read8(record + 5);
			const uint8_t width = m_board.read8(formatter + 3);
			if (cy < 1 || cy > 8 || cx > 52 || !width || width > 53)
				continue;
			// The cursor's right border occupies the cell after the text. Match
			// the old graphics-map extent, clipped to the clickable LCD columns.
			m_fieldMap.fields[m_fieldMap.count++] = {static_cast<uint8_t>(ordinal), cy, cx,
				static_cast<uint8_t>(std::min(52, cx + width))};
		}
		if (!m_fieldMap.count)
			return false;
		// For equally close fields, ordinals 2 through N take precedence over ordinal 1.
		if (m_fieldMap.fields[0].ordinal == 1)
			std::rotate(m_fieldMap.fields, m_fieldMap.fields + 1, m_fieldMap.fields + m_fieldMap.count);
		m_fieldMap.scr = _scr;
		return true;
	}

	void UiDriver::executeClick(const int _cy, const int _cx)
	{
		if (isPaletteScreen())
		{
			m_paletteResetPending = false;
			beginPaletteClick(_cy, _cx);
			return;
		}

		if (_cy == 0)
		{
			// Title row: patch-edit screens show the tone selection as
			// "Tone A---" at the right edge; a click on one of the four slot
			// cells taps the corresponding TSL (tone select) key.
			char row0[54];
			readTextRow(0, row0);
			for (int pos = 0; pos + 9 <= 53; ++pos)
			{
				if (memcmp(row0 + pos, "Tone ", 5))
					continue;
				const int slot = _cx - (pos + 5);
				if (slot >= 0 && slot < 4)
					tapKey(4, slot);	// TSL A..D
				return;
			}
			return;
		}
		if (_cy >= 9)
		{
			// Soft-key row: six 9-char label slots. Prefer the decoded
			// transition (buttonless render); F-keys with code-only handlers
			// (sub-tabs, actions) fall back to a real tap.
			int slot = _cx / 9;
			if (slot > 5)
				slot = 5;
			const auto* entry = screenEntry(currentScreen());
			if (entry && entry->fkey_to[slot] != 0xff && screenEntry(entry->fkey_to[slot]))
				jumpToScreen(entry->fkey_to[slot]);
			else
				tapKey(kTapFkey[slot] >> 4, kTapFkey[slot] & 0x0f);
			return;
		}

		focusFieldAt(_cy, _cx);
	}

	// Field nearest a character cell in the CURRENT map: exact-row hits win,
	// then squared distance. Pure lookup — no firmware access. -1 if the map
	// is empty. (Caller must have built the map for the live screen.)
	int UiDriver::nearestFieldOrdinal(const int _cy, const int _cx) const
	{
		int best = -1;
		long bestCost = 0;
		for (int i = 0; i < m_fieldMap.count; ++i)
		{
			const auto& f = m_fieldMap.fields[i];
			const long dy = static_cast<long>(f.cy) - _cy;
			const long dx = _cx < f.cx0 ? f.cx0 - _cx : (_cx > f.cx1 ? _cx - f.cx1 : 0);
			const long cost = dy * dy * 16 + dx * dx;
			if (best < 0 || cost < bestCost)
			{
				best = i;
				bestCost = cost;
			}
		}
		return best < 0 ? -1 : m_fieldMap.fields[best].ordinal;
	}

	// Focus the field nearest a character cell. False when the screen has no
	// focusable field grid (play screens, modals) — expected, not an error.
	bool UiDriver::focusFieldAt(const int _cy, const int _cx)
	{
		const uint8_t scr = currentScreen();
		if (!mapFields(scr))
			return false;

		const int ordinal = nearestFieldOrdinal(_cy, _cx);
		if (ordinal < 0)
			return false;
		setCursorOrdinal(static_cast<uint8_t>(ordinal));
		return renderScreen(scr);
	}

	// Hover: like a click, minus the work when the highlight would not move.
	// The ROM map is cached per screen; from
	// then on an unchanged field costs a lookup and a comparison.
	void UiDriver::executeHover(const int _cy, const int _cx)
	{
		const uint8_t scr = currentScreen();
		if (!allowsHoverFocus(screenEntry(scr)) || !mapFields(scr))
			return;

		const int ordinal = nearestFieldOrdinal(_cy, _cx);
		if (ordinal < 0 || ordinal == m_board.sram()[kCursorOrdinal])
			return;	// already highlighted — no poke, no render

		setCursorOrdinal(static_cast<uint8_t>(ordinal));
		renderScreen(scr);
	}

	// Set a field to an absolute value, buttonlessly: focus it, fetch its
	// current raw value through the firmware's own lookup, then inject the
	// difference as ONE raw VALUE-encoder delta — the stock edit path applies
	// it, updates the engine and redraws. Single-byte fields only.
	void UiDriver::executeSetField(const int _ordinal, const int _target)
	{
		const uint8_t scr = currentScreen();
		if (!mapFields(scr))
			return;
		setCursorOrdinal(static_cast<uint8_t>(_ordinal));
		if (!renderScreen(scr))
			return;
		if (!m_board.hostCall(kUiPage, kReadFieldFn, 0, /*dp*/0x08, /*ep*/0x05))
			return;
		const int current = m_board.sram()[kFieldValue];
		queueEncoderDelta(_target - current);
	}

	int UiDriver::focusedFieldMaximum() const
	{
		const auto& sram = m_board.sram();
		const uint32_t id = static_cast<uint32_t>(sram[kCursorFieldId] << 8 | sram[kCursorFieldId + 1]);
		const uint32_t desc = kDescriptorBase + id * kDescriptorSize;
		const uint8_t flags = m_board.read8(desc);
		if ((flags & 0x0f) >= 0x0b)
			return 0; // field carries no value
		if (flags & 0x80)
			return -1; // range is computed dynamically, not described here
		return m_board.read8(desc + 1);
	}

	int UiDriver::fieldStorageOffset(const uint16_t _id) const
	{
		const uint32_t desc = kDescriptorBase + static_cast<uint32_t>(_id) * kDescriptorSize;
		const uint8_t resolver = m_board.read8(desc) & 0x0f;
		const uint8_t context = m_board.sram()[kParameterContext];
		const uint8_t tone = m_board.sram()[kParameterTone];
		const auto read16 = [this](const uint32_t _address)
		{
			return static_cast<uint16_t>(m_board.read8(_address) << 8 | m_board.read8(_address + 1));
		};

		uint32_t base = 0;
		switch (resolver)
		{
			case 0: base = 0xccd2; break;
			case 1: base = 0xccfe; break;
			case 2: base = read16(kContextBaseA + static_cast<uint32_t>(context) * 2); break;
			case 3: base = 0xccfd + context; break;
			case 4: base = read16(kContextBaseB + static_cast<uint32_t>(context) * 2); break;
			case 5:
				if (tone >= 4)
					return -1;
				base = read16(kContextBaseB + static_cast<uint32_t>(context) * 2) +
				       read16(kToneBase + static_cast<uint32_t>(tone) * 2);
				break;
			default: return -1; // performance/rhythm/system data is not in the init patch
		}
		return static_cast<int>(base + m_board.read8(desc + 6));
	}

	int UiDriver::initialByteForDescriptor(const uint16_t _id) const
	{
		if (!m_initPatchValid)
			return -1;
		const int storage = fieldStorageOffset(_id);
		if (storage < 0)
			return -1;
		const int32_t publicIndex = tempPatchPublicIndex(static_cast<uint16_t>(storage));
		return publicIndex < 0 ? -1 : m_initPatch[static_cast<size_t>(publicIndex)];
	}

	int UiDriver::fieldInitialRaw(const uint16_t _id) const
	{
		int value = initialByteForDescriptor(_id);
		if (value < 0)
			return -1;

		// cache_current_parameter_value (02:3213) combines descriptors marked
		// with bit 6 as [previous byte's bit 0, current byte's seven bits].
		// Reproduce that for initialized wave/patch-number style fields.
		const uint32_t desc = kDescriptorBase + static_cast<uint32_t>(_id) * kDescriptorSize;
		if (m_board.read8(desc) & 0x40)
		{
			if (!_id)
				return -1;
			const int high = initialByteForDescriptor(static_cast<uint16_t>(_id - 1));
			if (high < 0)
				return -1;
			value = ((high & 1) << 7) | (value & 0x7f);
		}
		return value;
	}

	// Map the selected storage byte back to the initialized patch. The firmware encoder clamps the value and redraws the field.
	void UiDriver::executeResetField(const int _cy, const int _cx)
	{
		if (isPaletteScreen())
		{
			if (_cy < 2 || _cy > 8)
				return;
			beginPaletteClick(_cy, _cx);
			m_paletteResetPending = m_paletteNav.active;
			if (!m_paletteResetPending)
				executeResetFocusedField();
			return;
		}

		if (!focusFieldAt(_cy, _cx))
			return;
		executeResetFocusedField();
	}

	void UiDriver::executeResetFocusedField()
	{
		const auto& sram = m_board.sram();
		const uint32_t id = static_cast<uint32_t>(sram[kCursorFieldId] << 8 | sram[kCursorFieldId + 1]);
		const uint32_t desc = kDescriptorBase + id * kDescriptorSize;

		const uint8_t flags = m_board.read8(desc);
		if ((flags & 0x0f) >= 0x0b)
			return;	// low nibble 11..15: the field carries no value at all

		const int maxValue = m_board.read8(desc + 1);
		const int offset = static_cast<int8_t>(m_board.read8(desc + 2));

		int target = fieldInitialRaw(static_cast<uint16_t>(id));
		if (target < 0)
			target = -offset; // legacy fallback outside the initialized Patch record
		if (target < 0) target = 0;
		if (!(flags & 0x80) && target > maxValue) target = maxValue;

		if (!m_board.hostCall(kUiPage, kReadFieldFn, 0, /*dp*/0x08, /*ep*/0x05))
			return;
		queueEncoderDelta(target - m_board.sram()[kFieldValue]);
	}
}
