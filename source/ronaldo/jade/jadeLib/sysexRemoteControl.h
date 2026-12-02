#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "baseLib/event.h"

#include "synthLib/midiTypes.h"

namespace jadeLib
{
	// Editor <-> device transport for non-parameter front-panel behaviour
	// (buttons, encoder, LEDs, the graphical LCD framebuffer). Carries a packed
	// VRAM blob for the SED1335 graphical display instead of HD44780 DD/CG-RAM.
	//
	// Direction summary:
	//   * device -> UI : LcdVram (packed 1bpp framebuffer), Leds (18-bit bitmap)
	//   * UI -> device : Button, Rotary, RequestState, UiClick, UiJump, UiDrag
	//
	// The same class is used on both ends; each side subscribes to the events it
	// needs and ignores frames meant for the other direction.
	//
	// Wire format: F0 7D <command> <payload> F7. The LCD payload is not 7-bit
	// clean, so these messages must never be forwarded to a real MIDI port.
	class SysexRemoteControl
	{
	public:
		static constexpr uint8_t ManufacturerId = 0x7d;

		enum class CommandType : uint8_t
		{
			LcdVram,	// device => UI (packed 1bpp framebuffer)
			Button,		// UI => device
			Rotary,		// UI => device
			Leds,		// device => UI
			RequestState,	// UI => device (re-emit full LCD + LED state)
			RequestTempPatch,	// UI => device (emit the live temp patch as DT1s)

			// UI => device: firmware-UI augmentation (fw::UiDriver) — click a
			// character cell to focus the field under it, jump to a screen id,
			// or apply an encoder drag (deltas gated on the pending focus).
			UiClick,
			UiJump,
			UiDrag,
			UiDoubleClick,
			UiHover,

			// UI/host => device: warm-boot the firmware into a play mode
			// (Jade::bootIntoMode). Also the first frame of every device state
			// blob, so a restore boots into the saved mode before the state
			// dumps replay. Appended last: earlier command bytes are on the
			// wire in saved projects.
			SetPlayMode,

			// Appended after SetPlayMode so every existing command byte remains
			// stable in saved projects. Incremental LCD pixels for fixed-span drag.
			UiDragFixed,

			// device => UI: the following temp-record DT1 sequence was produced
			// by a front-panel edit. The payload is its SysEx address area. This
			// lets the controller notify the host for those values without treating
			// boot/RQ1/preset-load snapshots as user gestures.
			LiveRecordBegin,

			// UI => device: location-aware variants of the two drag messages.
			// Palette uses vertical gestures over its left parameter-name lane for
			// cursor Up/Down; all other positions retain value-encoder behaviour.
			UiDragAt,
			UiDragFixedAt,

			// UI => device: a running number the editor sends after every message
			// that changes the patch. The device stamps a front-panel publication
			// with the last one it received, so the editor can tell a publication
			// read before its own latest change reached the firmware.
			StateMark,

			// both ways: the FX plugin's input level step (0..g_inputGainSteps). The device applies it to the audio
			// input, keeps it in its state blob and reports it after a restore or a RequestState, so that the
			// FxInputGain parameter follows it. Appended last.
			InputGain
		};

		// UI => device
		baseLib::Event<uint32_t, bool> evButtonChanged;			// button index, pressed
		baseLib::Event<bool> evRotaryChanged;					// clockwise
		baseLib::Event<> evRequestState;
		baseLib::Event<> evRequestTempPatch;
		baseLib::Event<uint8_t, uint8_t> evUiClick;				// cell row (0-9), cell column (0-52)
		baseLib::Event<uint8_t, uint8_t, const std::vector<uint8_t>&> evUiDoubleClick;	// cell row, column, init patch
		baseLib::Event<uint8_t, uint8_t> evUiHover;				// cell row, cell column
		baseLib::Event<uint8_t> evUiJump;						// firmware screen id
		baseLib::Event<int> evUiDrag;							// encoder detents, +-63
		baseLib::Event<bool, int> evUiDragFixed;				// new gesture, signed incremental pixels
		baseLib::Event<int, uint8_t, uint8_t> evUiDragAt;		// detents, cell row, cell column
		baseLib::Event<bool, int, uint8_t, uint8_t> evUiDragFixedAt;	// new gesture, pixels, cell row, cell column
		baseLib::Event<uint8_t> evSetPlayMode;					// fw::PlayMode value
		baseLib::Event<uint32_t> evStateMark;					// running number

		// both ways
		baseLib::Event<uint8_t> evInputGain;					// input level step, see g_inputGainSteps

		// device => UI
		baseLib::Event<uint16_t, uint16_t, const std::vector<uint8_t>&> evLcdChanged;	// width, height, 1 byte/pixel (0/1)
		baseLib::Event<uint32_t> evLedsChanged;					// packed LED bitmap (bit i = jadeLib::Led i)
		baseLib::Event<uint32_t> evLiveRecordMark;				// state mark of the following record, before evLiveRecordBegin
		baseLib::Event<uint8_t> evLiveRecordBegin;				// temp-record SysEx area

		static void sendSysexButton(std::vector<synthLib::SMidiEvent>& _dst, uint32_t _buttonIndex, bool _pressed);
		static void sendSysexRotary(std::vector<synthLib::SMidiEvent>& _dst, bool _clockwise);
		static void sendSysexRequestState(std::vector<synthLib::SMidiEvent>& _dst);
		static void sendSysexRequestTempPatch(std::vector<synthLib::SMidiEvent>& _dst);
		static void sendSysexUiClick(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _cellY, uint8_t _cellX);
		static void sendSysexUiDoubleClick(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _cellY, uint8_t _cellX,
			const uint8_t* _initPatch, std::size_t _initPatchSize);
		// Send only when the hovered CELL changes; the device additionally
		// ignores it when the resolved field is already highlighted.
		static void sendSysexUiHover(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _cellY, uint8_t _cellX);
		static void sendSysexUiJump(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _screenId);
		static void sendSysexUiDrag(std::vector<synthLib::SMidiEvent>& _dst, int _detents);
		static void sendSysexUiDragFixed(std::vector<synthLib::SMidiEvent>& _dst, bool _start, int _pixels);
		static void sendSysexUiDragAt(std::vector<synthLib::SMidiEvent>& _dst, int _detents, uint8_t _cellY, uint8_t _cellX);
		static void sendSysexUiDragFixedAt(std::vector<synthLib::SMidiEvent>& _dst, bool _start, int _pixels, uint8_t _cellY, uint8_t _cellX);
		static void sendSysexSetPlayMode(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _mode);
		static void sendSysexStateMark(std::vector<synthLib::SMidiEvent>& _dst, uint32_t _mark);

		// True if _sysex is a SetPlayMode frame; used by the Device to pin the
		// mode as state blobs and editor frames pass through it.
		static bool parseSetPlayMode(const synthLib::SysexBuffer& _sysex, uint8_t& _mode);

		static void sendSysexInputGain(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _step);
		// For the Device, which applies the frame itself and keeps it from the board
		static bool parseInputGain(const synthLib::SysexBuffer& _sysex, uint8_t& _step);
		static bool isRequestState(const synthLib::SysexBuffer& _sysex);

		// device => UI. _mono is a width*height row-major 1-byte-per-pixel buffer
		// (0 = background, non-zero = lit); it is packed to 1bpp on the wire.
		static void sendSysexLcd(std::vector<synthLib::SMidiEvent>& _dst, uint16_t _width, uint16_t _height, const std::vector<uint8_t>& _mono);
		static void sendSysexLeds(std::vector<synthLib::SMidiEvent>& _dst, uint32_t _ledBitmap);
		static void sendSysexLiveRecordBegin(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _area);
		// ...stamped with the last StateMark the device received
		static void sendSysexLiveRecordBegin(std::vector<synthLib::SMidiEvent>& _dst, uint8_t _area, uint32_t _mark);

		// True if this was one of our messages and it was dispatched.
		bool receive(const synthLib::SMidiEvent& _input) const;
		bool receive(const synthLib::SysexBuffer& _input) const;

	private:
		bool onCommand(uint8_t _command, const uint8_t* _payload, size_t _size) const;

		// Appends an event holding F0 7D <_command>; the caller adds the payload and end().
		template<typename T> static synthLib::SysexBuffer& begin(std::vector<synthLib::SMidiEvent>& _dst, const T _command)
		{
			auto& sysex = _dst.emplace_back(synthLib::MidiEventSource::Internal).sysex;
			sysex.assign({0xf0, ManufacturerId, static_cast<uint8_t>(_command)});
			return sysex;
		}
		static void end(synthLib::SysexBuffer& _sysex) { _sysex.push_back(0xf7); }

		template<typename T> static void sendCommand(std::vector<synthLib::SMidiEvent>& _dst, const T _command)
		{
			end(begin(_dst, _command));
		}

		// _count nibbles of _value, most significant first
		static void pushNibbles(synthLib::SysexBuffer& _dst, uint64_t _value, uint32_t _count);
		static uint64_t readNibbles(const uint8_t* _src, uint32_t _count);

		// Width and height as 3 nibbles each, then the 1-byte-per-pixel _mono packed to 1bpp, each packed byte as
		// two nibbles, low first.
		static void pushLcdVram(synthLib::SysexBuffer& _dst, uint16_t _width, uint16_t _height, const std::vector<uint8_t>& _mono);
		// Unpacks into a scratch buffer reused across frames, so a repaint does not reallocate the framebuffer.
		const std::vector<uint8_t>* readLcdVram(const uint8_t* _src, size_t _size, uint16_t& _width, uint16_t& _height) const;

		mutable std::vector<uint8_t> m_initPatchScratch;
		mutable std::vector<uint8_t> m_lcdScratch;
	};
}
