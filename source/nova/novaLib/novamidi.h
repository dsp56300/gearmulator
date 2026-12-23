#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

#include "synthLib/midiBufferParser.h"
#include "synthLib/midiRateLimiter.h"
#include "synthLib/midiRunningStatus.h"

namespace h8300h
{
	class Peripherals;
}

namespace nova
{
	// MIDI in and out of the H8: its SCI0, at 31250 baud
	class Midi
	{
	public:
		explicit Midi(h8300h::Peripherals& _periph);

		// _frame is the audio frame the host placed this event on; it is only handed to the H8 once the H8 has
		// actually reached that frame (see process). Pass a negative frame to release the event as soon as
		// possible, for events that are not part of the sample-accurate play stream (state restore, dump
		// requests, editor sends).
		void writeMidi(const synthLib::SMidiEvent& _e, int64_t _frame = -1);
		void writeToHost(const synthLib::SMidiEvent& _e);
		void readMidi(std::vector<synthLib::SMidiEvent>& _results);

		// True while device-bound MIDI is still queued or being clocked into the UART at 31250 baud. An
		// offline bulk feeder (novaRomBuild) waits on this to know the device has actually received a dump.
		bool isSendingMidi();

		// Where the H8 currently is: the frame it has been granted cycle budget up to, and the part of that
		// budget it has not spent yet. Published by Mc on every slice; stored raw so process() only pays for the
		// division when something is actually queued.
		void setH8Position(const int64_t _grantedFrame, const int64_t _remainingCycles)
		{
			m_h8GrantedFrame = _grantedFrame;
			m_h8RemainingCycles = _remainingCycles;
		}

		// On the H8's thread, after it ran: hands what is due to the UART. _states is the H8's clock
		void process(uint64_t _states);

		// Diagnostics: sysex bytes staged or still being clocked out towards the H8, and the bytes the UART still
		// has to shift in.
		size_t pendingSysexBytes()
		{
			std::lock_guard lock(m_lock);
			size_t n = m_rateLimiter.pendingSysexBytes() + m_uartQueued;
			for (const auto& p : m_pendingInput)
				n += p.event.sysex.size();
			return n;
		}

	private:
		struct PendingMidi
		{
			synthLib::SMidiEvent event;
			int64_t frame;	// audio frame to release on, negative = as soon as possible
		};

		int64_t h8FrameCount() const;

		h8300h::Peripherals& m_periph;

		synthLib::MidiBufferParser m_parser;
		std::mutex m_lock;

		std::deque<PendingMidi> m_pendingInput;				// staged in writeMidi (caller thread), drained in process (uc thread)
		synthLib::MidiRunningStatus m_runningStatus;		// drops redundant status bytes on the way to the UART (declared before the limiter, whose callback uses it)
		synthLib::MidiRateLimiter m_rateLimiter;			// paces device-bound sysex to 31250 baud; non-sysex sent with zero delay
		std::vector<synthLib::SMidiEvent> m_midiOut;
		double m_processCycleAccu = 0.0;
		uint64_t m_lastProcessCycle = 0;
		bool m_haveLastProcessCycle = false;
		int64_t m_h8GrantedFrame = 0;						// see setH8Position
		int64_t m_h8RemainingCycles = 0;
		std::atomic<size_t> m_uartQueued{0};				// bytes the UART has not shifted in yet, published by process()
	};
}
