#pragma once

#include <cstddef>
#include <cstdint>

namespace digiSpaceLib
{
	class Board;

	// All that the device knows about the inside of firmware 1.0.0: where it keeps what the device has to read,
	// and the few places the device writes to. Nothing else in this library holds a firmware address.
	//
	// The unit has no SysEx. It reads five pots, four buttons and MIDI program changes, so a host parameter can
	// only reach it as a pot position or a program change. Reading the firmware's state tells the device when
	// one of those has been taken; the writes are what the pots and the MIDI input cannot do.
	class Firmware
	{
	public:
		explicit Firmware(Board& _board) : m_board(_board) {}

		// ---- State the firmware keeps, read only ----

		unsigned mode() const; // 0 = BYPASS, 1..5
		unsigned memory() const; // 0 = the panel settings, 1..5
		uint8_t channel() const; // the basic channel, 0..15
		// The first program the program map sends to _mapEntry (mode * 5 + memory), or -1
		int programFor(uint8_t _mapEntry) const;
		// The knob's value as the display shows it, 0..99, once its handler has run
		uint8_t knobValue(size_t _knob) const;
		// What the pot scan compares the knob's reading with: the reading itself once the scan took it
		uint16_t knobBaseline(size_t _knob) const;
		// A knob's handler is running: the main loop has not returned from its edit dispatch
		bool handlerRunning() const;
		// The MIDI parser has read all that the serial interrupt received
		bool midiRingEmpty() const;

		// ---- Writes, none of which the hardware has a way to do ----

		// The scan's reading and baseline of the knob at _adc, where the pot is: no scan takes the knob
		void settleKnob(size_t _knob, uint16_t _adc);
		// The baseline 64 counts from _adc, where the pot is: the next scan takes the reading at once. The pickup
		// otherwise needs the pot to move by 55 counts, and a jiggle of the real pot applies the far value first
		void armKnob(size_t _knob, uint16_t _adc);
		// The coefficient shadows only the RECHO memories set, as the boot leaves them. A SECHO recall uploads
		// them as they are, so after RECHO a SECHO mode keeps RECHO's
		void clearRechoShadows();
		// The received bytes, gone. The timer overflow handler changes the flags after its POPF; landing between
		// the parser's compare of the ring pointers and its branch, it makes the empty ring look full. The parser
		// then reads all 256 bytes again, and every program change still in them recalls once more
		void clearMidiRing();

	private:
		uint8_t ram(uint16_t _address) const;
		uint16_t register16(uint8_t _register) const;
		void setRegister16(uint8_t _register, uint16_t _value);

		Board& m_board;
	};
} // namespace digiSpaceLib
