#pragma once

#include <functional>
#include <cstdint>
#include <deque>
#include <optional>

#include "midiTypes.h"

namespace synthLib
{
	struct SMidiEvent;

	class MidiRateLimiter
	{
	public:
		using WriteCallback = std::function<void(uint8_t)>;
		using SysexFilter = std::function<bool(const SysexBuffer&)>;
		using SysexReadyCallback = std::function<bool()>;
		using SysexEventReadyCallback = std::function<bool(const SMidiEvent&)>;

		MidiRateLimiter(WriteCallback _writeCallback);
		~MidiRateLimiter() = default;

		void setSamplerate(float _samplerate);

		// Set the rate limit in bytes per second. A value <= 0 means "no limit" (zero delay) for that
		// traffic. The single-argument form applies the same limit to both categories. The two-argument
		// form limits sysex and non-sysex traffic (channel + system messages, including system realtime)
		// independently - e.g. pace long sysex dumps while letting live playing through untouched.
		bool setRateLimit(float _bytesPerSecond);
		bool setRateLimit(float _sysexBytesPerSecond, float _nonSysexBytesPerSecond);
		void setDefaultRateLimit();
		void disableRateLimit();

		void write(SMidiEvent&& _event);
		void setPreserveEventOrder(bool _enabled) { m_preserveEventOrder = _enabled; }
		void setResetPause(float _seconds) { m_resetPause = _seconds; }

		// How a channel that may still be sounding is silenced on a transport jump. All
		// Sound Off is the message for it, but Roland's LA and CM boards predate it and
		// answer only All Notes Off, which leaves a note held by the sustain pedal
		// ringing, so on those the pedal is lifted first.
		enum class Silence : uint8_t
		{
			AllSoundOff,
			HoldOffAllNotesOff
		};
		void setSilence(const Silence _silence) { m_silence = _silence; }
		void transportDiscontinuity(uint32_t _generation);

		// A SysEx the filter rejects is dropped on write() and never queued.
		void setSysexFilter(SysexFilter _filter) { m_sysexFilter = std::move(_filter); }

		// A SysEx does not start while this returns false, for firmware that rejects a message arriving before it is
		// done with the previous one. Other traffic overtakes the waiting SysEx.
		void setSysexReadyCallback(SysexReadyCallback _callback)
		{
			if (!_callback)
				m_sysexReady = {};
			else
				m_sysexReady = [c = std::move(_callback)](const SMidiEvent&) { return c(); };
		}
		// The same, asked about the SysEx that is next, for firmware that needs the time only after some messages
		void setSysexReadyCallback(SysexEventReadyCallback _callback) { m_sysexReady = std::move(_callback); }

		// Remove queued SysEx matching the predicate, e.g. bulk dumps a newer one supersedes. The
		// message currently on the wire is not affected. Returns how many were dropped.
		size_t purgePendingSysex(const std::function<bool(const SMidiEvent&)>& _predicate);

		// Queue a SysEx that makes queued ones obsolete, a parameter change that supersedes an older value of the
		// same parameter: it takes the place of the first queued SysEx _supersedes accepts and any further one is
		// dropped. Keeping that place matters when several such streams arrive faster than the wire carries them:
		// they then take turns. Queued at the end instead, the stream written first in every round would always go
		// out and starve the others. If a SysEx queued after that place _conflicts with _event (it writes some of
		// the same data, say), _event must not go before it, and is queued at the end, the superseded ones dropped.
		// The message on the wire is never touched. Returns true if _event took the place of a queued one.
		bool writeSuperseding(SMidiEvent&& _event, const std::function<bool(const SMidiEvent&)>& _supersedes,
			const std::function<bool(const SMidiEvent&)>& _conflicts);

		void processSample();

		// if you want to insert a pause between sysex messages, e.g. to give the synth time to process the data
		void setSysexPause(float _seconds);
		void setSysexPauseLengthThreshold(uint32_t _size);

		// Diagnostics: device-bound sysex bytes still waiting to be clocked out at the configured rate.
		size_t pendingSysexBytes() const;

		// Nothing written is still waiting to go out, for example so that a device reads its state back only once
		// the MIDI that changes it has arrived
		bool idle() const
		{
			return !m_currentEvent && m_pendingBytes.empty() && m_pendingSysex.empty() && m_pendingRealtime.empty();
		}

		// No message _matches is still waiting or going out. Unlike idle(), a steady stream of other traffic
		// (clock, notes, another device's sysex) does not keep this false
		bool idle(const std::function<bool(const SMidiEvent&)>& _matches) const
		{
			if (m_currentEvent && _matches(*m_currentEvent))
				return false;
			for (const auto* queue : {&m_pendingSysex, &m_pendingRealtime})
			{
				for (const auto& e : *queue)
				{
					if (_matches(e))
						return false;
				}
			}
			return true;
		}
		
		// hold all MIDI traffic for a period after construction, giving firmware time to boot
		void setStartupDelay(float _seconds);

		// minimum gap between any two sysex messages regardless of size
		void setSysexMinimumGap(float _seconds);

	private:
		void sendByte();
		bool popNextEvent();
		void beginEvent(SMidiEvent&& _event);
		void completeCurrentEvent();
		bool sysexReady(const SMidiEvent& _event) const { return !m_sysexReady || m_sysexReady(_event); }
		bool currentSysexReady() const { return !m_currentEvent || sysexReady(*m_currentEvent); }

		WriteCallback m_writeCallback;

		float m_samplerate = 44100.0f;
		float m_samplerateInv = 1.0f / 44100.0f;

		float m_bytesPerSecondSysex = 0.0f;
		float m_bytesPerSecondNonSysex = 0.0f;
		float m_remainingBytes = 0.0f;
		bool m_currentIsSysex = false;	// category of the bytes currently queued in m_pendingBytes (selects the rate)

		std::deque<uint8_t> m_pendingBytes;
		std::deque<SMidiEvent> m_pendingSysex;
		std::deque<SMidiEvent> m_pendingRealtime;
		std::optional<SMidiEvent> m_currentEvent;

		bool m_sendingSysex = false;
		bool m_preserveEventOrder = false;
		float m_sysexPause = 0.0f;
		float m_sysexMinGap = 0.0f;
		float m_resetPause = 0.0f;
		float m_remainingResetPause = 0.0f;
		float m_remainingSysexPause = 0.0f;
		uint32_t m_sysexPauseLengthThreshold = 0;
		uint32_t m_currentSysexLength = 0;
		uint32_t m_currentBytesSent = 0;
		uint8_t m_runningStatus = 0;
		uint16_t m_activeChannels = 0;
		uint16_t m_heldChannels = 0;
		uint32_t m_transportGeneration = 0;
		bool m_currentObsolete = false;
		Silence m_silence = Silence::AllSoundOff;
		SysexFilter m_sysexFilter;
		SysexEventReadyCallback m_sysexReady;
	};
}
