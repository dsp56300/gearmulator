#include "novamidi.h"

#include "novatypes.h"

#include "cpu/h8300h/periph.hpp"

namespace nova
{
	// The H8 runs at 16 MHz and its cycle counter is synced to audio; the rate limiter's processSample()
	// is driven once per emulated sample, i.e. once every this many H8 cycles.
	static constexpr double g_cyclesPerSample = 16000000.0 / static_cast<double>(g_samplerate);

	Midi::Midi(h8300h::Peripherals& _periph)
		: m_periph(_periph)
		, m_parser(synthLib::MidiEventSource::Device)
		, m_rateLimiter([this](const uint8_t _byte)
		{
			// Apply running status on the way into the UART. The H8 receives at a real 31250 baud, so every
			// byte we can drop is 320us less time to clock the message in - which is why a chord's notes used
			// to spread out as each one shifted in its own redundant status byte.
			if(const auto b = m_runningStatus.write(_byte))
				m_periph.receive(0, *b);
		})
	{
		// The SN2 firmware honours running status on receive, including note on with velocity 0 as a note off
		// - verified against the real firmware by novaRunningStatusTest, which plays bare note/velocity pairs
		// with no status byte. The manual only documents running status for the transmit side (OS2.0 p.156).
		// Converting note offs lets a chord and its releases share one status byte: 24 bytes -> 17.
		m_runningStatus.setConvertNoteOff(true);


		m_periph.set_tx_hook(0, [this](const uint8_t _byte)
		{
			std::lock_guard lock(m_lock);
			m_parser.write(_byte);
		});

		// Real hardware receives MIDI at 31250 baud. Without pacing, a bulk state restore floods the H8
		// ~26x faster than that, so the firmware drops packets ("missing packet" + init patch on reload).
		// Pace only the bulk sysex feed to the real MIDI byte rate (like the JE-8086 does); live playing
		// (notes, controllers - all non-sysex traffic) is sent with zero delay so dense multi-part
		// performances are not smeared by the throttle.
		m_rateLimiter.setSamplerate(static_cast<float>(g_samplerate));
		m_rateLimiter.setRateLimit(3125.0f, 0.0f);		// sysex: 3125 bytes/sec = 31250 baud; non-sysex: no delay
	}

	void Midi::writeMidi(const synthLib::SMidiEvent& _e, const int64_t _frame)
	{
		std::lock_guard lock(m_lock);
		m_pendingInput.push_back({_e, _frame});
	}

	int64_t Midi::h8FrameCount() const
	{
		// m_h8GrantedFrame is the frame the H8 has budget up to; budget it has not spent yet is time it has
		// not lived through, so subtract it to get the frame the H8 is actually on.
		if(m_h8RemainingCycles <= 0)
			return m_h8GrantedFrame;
		return m_h8GrantedFrame - (m_h8RemainingCycles * static_cast<int64_t>(g_samplerate)) / 16000000;
	}

	void Midi::writeToHost(const synthLib::SMidiEvent& _e)
	{
		std::lock_guard lock(m_lock);
		m_midiOut.push_back(_e);
	}

	void Midi::readMidi(std::vector<synthLib::SMidiEvent>& _results)
	{
		std::lock_guard lock(m_lock);
		m_parser.getEvents(m_midiOut);
		if (_results.empty())
		{
			std::swap(_results, m_midiOut);
		}
		else
		{
			_results.insert(_results.end(), m_midiOut.begin(), m_midiOut.end());
			m_midiOut.clear();
		}
	}

	bool Midi::isSendingMidi()
	{
		std::lock_guard lock(m_lock);
		return !m_pendingInput.empty() || !m_rateLimiter.idle() || m_uartQueued;
	}

	void Midi::process(const uint64_t _states)
	{
		std::lock_guard lock(m_lock);

		// Frame-locked injection: hand an event to the H8 only once the H8 has actually reached the audio
		// frame the host placed it on. The audio thread queues events ahead of the H8, so releasing them on
		// arrival collapses the spacing of everything queued while the H8 catches up - the whole batch hits
		// the firmware at once, at whatever point the H8 next ran, which is what smears note timing under
		// load. Gating on the H8's own frame keeps each event at its intended distance from the others.
		// Release strictly in arrival order so a not-yet-due event never lets a later one overtake it.
		// The rate limiter then keeps sysex and realtime in separate queues, draining realtime first so
		// notes/CC are not stuck behind a bulk dump.
		if (!m_pendingInput.empty())
		{
			const auto h8Frame = h8FrameCount();

			while (!m_pendingInput.empty())
			{
				auto& front = m_pendingInput.front();

				if (front.frame >= 0 && front.frame > h8Frame)
					break;

				m_rateLimiter.write(std::move(front.event));
				m_pendingInput.pop_front();
			}
		}

		// Drive the limiter in emulated real time: the H8 cycle counter is synced to audio, so pacing
		// processSample() by elapsed cycles feeds the H8 at the configured baud rate (one byte / 5120 cycles).
		// The counter is reset during boot, so guard against it going backwards (unsigned underflow) and
		// clamp the catch-up so a long stall/reset cannot trigger a huge processSample() burst.
		const uint64_t now = _states;
		if (!m_haveLastProcessCycle || now < m_lastProcessCycle)
		{
			m_lastProcessCycle = now;
			m_haveLastProcessCycle = true;
		}
		m_processCycleAccu += static_cast<double>(now - m_lastProcessCycle);
		m_lastProcessCycle = now;

		constexpr double maxCatchUp = g_cyclesPerSample * 64.0;
		if (m_processCycleAccu > maxCatchUp)
			m_processCycleAccu = maxCatchUp;

		while (m_processCycleAccu >= g_cyclesPerSample)
		{
			m_rateLimiter.processSample();	// emits paced bytes into the UART via the write callback
			m_processCycleAccu -= g_cyclesPerSample;
		}

		m_uartQueued = m_periph.rx_queued(0);
	}
}
