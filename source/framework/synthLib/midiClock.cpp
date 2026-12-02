#include "midiClock.h"

#include "midiTypes.h"

#include <cmath>

#include "plugin.h"

#include "dsp56kBase/logging.h"

#if 0
#define LOGMC(S)	LOG(S)
#else
#define LOGMC(S)	do{}while(false)
#endif

namespace synthLib
{
	static constexpr double ClockTicksPerQuarter = 24.0;

	void MidiClock::process(const float _bpm, const double _ppqPos, const bool _isPlaying, const size_t _sampleCount,
		const std::vector<Jump>& _jumps)
	{
		if(_bpm < 1.0f)
			return;

		const double quartersPerSecond = _bpm / 60.0;
		const double clockTicksPerSecond = ClockTicksPerQuarter * quartersPerSecond;

		const double hostSamplerateInv = m_plugin.getHostSamplerateInv();

		const double clocksPerSample = clockTicksPerSecond * hostSamplerateInv;

		if(_isPlaying && !m_isPlaying)
		{
			start(_ppqPos);
		}
		else if(m_isPlaying && !_isPlaying)
		{
			LOGMC("Stop at ppqPos=" << _ppqPos);
			stop();
		}

		auto jump = _jumps.begin();

		for(uint32_t i=0; i<static_cast<uint32_t>(_sampleCount); ++i)
		{
			for (; jump != _jumps.end() && jump->offset <= i; ++jump)
			{
				if (!m_isPlaying)
					continue;
				LOGMC("Jump at " << i << " to ppqPos=" << jump->ppqPos);
				stop(i);
				start(jump->ppqPos, i);
			}

			m_clockTickPos += clocksPerSample;

			if (m_clockTickPos < 0.0f)
				continue;

			m_clockTickPos -= 1.0;

			LOGMC("insert tick at " << i);

			SMidiEvent evClock(MidiEventSource::Internal);
			evClock.a = M_TIMINGCLOCK;
			evClock.offset = i;
			m_plugin.insertMidiEvent(evClock);
		}
	}

	void MidiClock::restart()
	{
		stop();
	}

	void MidiClock::start(const double _ppqPos, const uint32_t _offset)
	{
		const double ppqPos = _ppqPos;

		// The distance to the next quarter, as a non-positive offset: the first clock goes out there, and the
		// firmware takes that one for the downbeat. On a quarter it is zero, so a start at the top of the song
		// clocks right away. floor(ppqPos + 1) gave -1 there and put the downbeat a quarter late. A host's
		// position a hair past the quarter, float error, is on it as well: ceil alone put the downbeat a quarter
		// late there. Being past the quarter by that much keeps the clocks behind it on the grid
		const auto quarterPos = ppqPos - std::ceil(ppqPos - 1e-4);

		m_clockTickPos = quarterPos * (ClockTicksPerQuarter);

		m_isPlaying = true;

		LOGMC("Start at ppqPos=" << ppqPos << ", clock tick offset " << m_clockTickPos);

		SMidiEvent evClock(MidiEventSource::Internal);
		evClock.a = M_START;
		evClock.offset = _offset;
		m_plugin.insertMidiEvent(evClock);
	}

	void MidiClock::stop(const uint32_t _offset)
	{
		m_isPlaying = false;

		SMidiEvent evStop(MidiEventSource::Internal);
		evStop.a = M_STOP;
		evStop.offset = _offset;
		m_plugin.insertMidiEvent(evStop);
	}
}
