#pragma once

#include <cstdint>
#include <optional>

namespace synthLib
{
	// Rewrites a MIDI byte stream to use running status: a channel message whose status byte is identical to
	// the previously emitted one is sent without repeating it. This is plain MIDI 1.0 and receivers are
	// required to accept it (verified against the SN2 firmware, whose manual only documents running status for
	// the transmit side).
	//
	// It matters for any device we clock at the real 31250 baud: every byte costs 320us to shift in, so
	// dropping the redundant status bytes makes a burst of messages land closer together. The notes of a chord
	// arrive as one tight group instead of being spread apart by their repeated status bytes.
	//
	// Feed it one byte at a time; the result is the byte to send on, or nothing when the byte was a status
	// byte that running status makes redundant.
	class MidiRunningStatus
	{
	public:
		// Rewrite note offs as note ons with velocity zero. Both mean "release this note" to a receiver, but
		// the rewrite keeps them on the note ons' status byte instead of switching to 0x8n and back - so a
		// chord and its releases can all run on a single status. Off by default: it changes the bytes a device
		// sees, so only enable it where that is known to be safe.
		void setConvertNoteOff(const bool _convert) { m_convertNoteOff = _convert; }
		bool getConvertNoteOff() const { return m_convertNoteOff; }

		// Returns the byte to forward, or nothing if it was dropped as a redundant status byte.
		std::optional<uint8_t> write(uint8_t _byte);

		// Forget the running status. The next channel message will carry its status byte again. Use whenever
		// the receiver may have lost sync with us, e.g. after a reconnect or a device reset.
		void reset();

	private:
		bool m_convertNoteOff = false;

		uint8_t m_inputStatus = 0;		// status in effect on the incoming stream (which may use running status itself)
		uint8_t m_outputStatus = 0;		// last status byte actually forwarded
		bool m_inSysex = false;

		uint32_t m_dataIndex = 0;		// data bytes seen of the message in progress
		uint32_t m_dataNeeded = 0;		// data bytes the message in progress expects
	};
}
