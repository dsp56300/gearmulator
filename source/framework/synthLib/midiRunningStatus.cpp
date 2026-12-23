#include "midiRunningStatus.h"

#include "midiBufferParser.h"
#include "midiTypes.h"

namespace synthLib
{
	namespace
	{
		constexpr bool isStatus(const uint8_t _b)		{ return _b >= 0x80; }
		constexpr bool isRealtime(const uint8_t _b)		{ return _b >= 0xf8; }
		constexpr bool isSystemCommon(const uint8_t _b)	{ return _b >= M_STARTOFSYSEX && _b < 0xf8; }
		constexpr bool isNoteOff(const uint8_t _status)	{ return (_status & 0xf0) == M_NOTEOFF; }
	}

	std::optional<uint8_t> MidiRunningStatus::write(const uint8_t _byte)
	{
		// Realtime bytes may turn up anywhere, even between the bytes of another message, and never disturb
		// running status. Pass them straight through without touching any state.
		if(isRealtime(_byte))
			return _byte;

		if(isStatus(_byte))
		{
			if(isSystemCommon(_byte))
			{
				// System common (sysex included) cancels running status for us and for the receiver, so the
				// next channel message has to carry its status byte again.
				m_inSysex = _byte == M_STARTOFSYSEX;
				m_inputStatus = 0;
				m_outputStatus = 0;
				m_dataIndex = 0;
				m_dataNeeded = 0;
				return _byte;
			}

			// Channel message.
			m_inSysex = false;
			m_inputStatus = _byte;
			m_dataIndex = 0;
			m_dataNeeded = MidiBufferParser::lengthFromStatusByte(_byte) - 1;

			auto status = _byte;

			if(m_convertNoteOff && isNoteOff(status))
				status = static_cast<uint8_t>(M_NOTEON | (status & 0x0f));

			if(status == m_outputStatus)
				return {};	// running status: the receiver still has this one, so drop it

			m_outputStatus = status;
			return status;
		}

		// Data byte.

		if(m_inSysex)
			return _byte;

		if(!m_inputStatus)
			return _byte;	// data with no status we ever saw - nothing sensible to rewrite, pass it on

		const auto index = m_dataIndex;

		// A message's worth of data completes the message; the next data byte starts another one on the same
		// status, which is running status on the *incoming* stream.
		if(m_dataNeeded && ++m_dataIndex >= m_dataNeeded)
			m_dataIndex = 0;

		// The velocity of a note off we rewrote into a note on has to become zero, which is what makes it mean
		// "release" rather than "play at velocity n".
		if(m_convertNoteOff && isNoteOff(m_inputStatus) && index == 1)
			return static_cast<uint8_t>(0);

		return _byte;
	}

	void MidiRunningStatus::reset()
	{
		m_inputStatus = 0;
		m_outputStatus = 0;
		m_inSysex = false;
		m_dataIndex = 0;
		m_dataNeeded = 0;
	}
}
