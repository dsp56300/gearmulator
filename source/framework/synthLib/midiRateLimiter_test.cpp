#include "midiRateLimiter.h"
#include "baseLib/os.h"

#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <vector>

namespace
{
	using namespace synthLib;

	SMidiEvent midi(const uint32_t _generation, const uint8_t _status, const uint8_t _data1 = 0,
					const uint8_t _data2 = 0)
	{
		SMidiEvent event(MidiEventSource::Host, _status, _data1, _data2);
		event.transportGeneration = _generation;
		return event;
	}

	void expect(const std::vector<uint8_t>& _actual, const std::initializer_list<uint8_t> _expected)
	{
		if (_actual != std::vector<uint8_t>(_expected))
			std::abort();
	}

	void testRunningStatus()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.disableRateLimit();

		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 1));
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 2));
		limiter.write(midi(0, M_TIMINGCLOCK));
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 3));
		limiter.processSample();
		expect(bytes, {M_CONTROLCHANGE, MC_EXPRESSION, 1, MC_EXPRESSION, 2, M_TIMINGCLOCK, MC_EXPRESSION, 3});

		SMidiEvent sysex(MidiEventSource::Host);
		sysex.sysex = {M_STARTOFSYSEX, 1, M_ENDOFSYSEX};
		limiter.write(std::move(sysex));
		limiter.processSample();
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 4));
		limiter.processSample();
		expect(bytes,
			   {M_CONTROLCHANGE, MC_EXPRESSION, 1, MC_EXPRESSION, 2, M_TIMINGCLOCK, MC_EXPRESSION, 3, M_STARTOFSYSEX, 1,
				M_ENDOFSYSEX, M_CONTROLCHANGE, MC_EXPRESSION, 4});
	}

	void testTransportDropsQueuedEvents()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.disableRateLimit();

		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 10));
		limiter.write(midi(0, M_NOTEON, 60, 100));
		limiter.transportDiscontinuity(1);
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 11)); // stale worker output
		limiter.write(midi(1, M_NOTEON, 62, 100));
		limiter.processSample();

		expect(bytes, {M_NOTEON, 62, 100});
	}

	void testTransportFinishesPartialMessageThenSilences()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.setSamplerate(1000.0f);
		limiter.setRateLimit(1000.0f); // exactly one byte per processSample()

		limiter.write(midi(0, M_NOTEON, 60, 100));
		limiter.processSample(); // status byte is already on the wire
		limiter.transportDiscontinuity(1);
		for (int i = 0; i < 5; ++i)
			limiter.processSample();

		// The old message must be completed to keep the firmware parser aligned,
		// followed immediately by an explicit silence command for that channel.
		expect(bytes, {M_NOTEON, 60, 100, M_CONTROLCHANGE, MC_ALLSOUNDOFF, 0});
	}

	void testSecondDiscontinuityStillSilences()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.setSamplerate(1000.0f);
		limiter.setRateLimit(1000.0f); // exactly one byte per processSample()

		limiter.write(midi(0, M_NOTEON, 60, 100));
		for (int i = 0; i < 3; ++i)
			limiter.processSample(); // note is on the wire, the channel is ringing

		// Two discontinuities before the queue drains. The first one queues the All Sound Off,
		// the second purges it as belonging to an older generation - so the channel has to still
		// be on the books, or nothing ever silences it.
		limiter.transportDiscontinuity(1);
		limiter.transportDiscontinuity(2);
		for (int i = 0; i < 5; ++i)
			limiter.processSample();

		expect(bytes, {M_NOTEON, 60, 100, M_CONTROLCHANGE, MC_ALLSOUNDOFF, 0});

		// ...and exactly once: the debt is cleared when the message actually goes out.
		limiter.transportDiscontinuity(3);
		for (int i = 0; i < 5; ++i)
			limiter.processSample();
		expect(bytes, {M_NOTEON, 60, 100, M_CONTROLCHANGE, MC_ALLSOUNDOFF, 0});
	}

	SMidiEvent sysex(std::initializer_list<uint8_t> _bytes)
	{
		SMidiEvent event(MidiEventSource::Host);
		event.sysex.assign(_bytes.begin(), _bytes.end());
		return event;
	}

	// The two queues exist so that channel voice traffic is not stuck behind a dump. Nothing
	// else in here queues both at once, so nothing else would notice the order being flipped.
	void testRealtimeOvertakesSysex()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.disableRateLimit();

		limiter.write(sysex({0xf0, 0x01, 0x02, 0xf7}));
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 7));
		limiter.processSample();

		expect(bytes, {M_CONTROLCHANGE, MC_EXPRESSION, 7, 0xf0, 0x01, 0x02, 0xf7});

		// ...and the same when the rate limiter is metering the wire one byte at a time.
		std::vector<uint8_t> limited;
		MidiRateLimiter rateLimited([&](const uint8_t _byte) { limited.push_back(_byte); });
		rateLimited.setSamplerate(1000.0f);
		rateLimited.setRateLimit(1000.0f);

		rateLimited.write(sysex({0xf0, 0x01, 0x02, 0xf7}));
		rateLimited.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 7));
		for (int i = 0; i < 8; ++i)
			rateLimited.processSample();

		expect(limited, {M_CONTROLCHANGE, MC_EXPRESSION, 7, 0xf0, 0x01, 0x02, 0xf7});
	}

	void testSysexPauseThreshold()
	{
		for (const size_t length : {50, 51, 60, 99, 100, 101})
		{
			size_t bytes = 0;
			MidiRateLimiter limiter([&](uint8_t) { ++bytes; });
			limiter.setSamplerate(1000);
			limiter.setRateLimit(1000);
			limiter.setSysexPause(0.021f);
			limiter.setSysexPauseLengthThreshold(100);
			SMidiEvent event(MidiEventSource::Host);
			event.sysex.resize(length);
			event.sysex.front() = 0xf0;
			event.sysex.back() = 0xf7;
			limiter.write(std::move(event));
			limiter.write(sysex({0xf0, 1, 0xf7}));
			for (size_t i = 0; i <= length; ++i)
				limiter.processSample();
			if (bytes != length + (length <= 100 ? 1 : 0))
				std::abort();
		}
	}

	void testSysexPauseExpiresWhileIdle()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.setSamplerate(100.0f);
		limiter.setRateLimit(100.0f); // exactly one byte per processSample()
		limiter.setSysexPause(0.02f);
		limiter.setSysexPauseLengthThreshold(2);

		limiter.write(sysex({0xf0, 0x01, 0xf7}));
		for (int i = 0; i < 3; ++i)
			limiter.processSample();
		for (int i = 0; i < 3; ++i)
			limiter.processSample(); // the two-sample post-SysEx pause expires while idle

		limiter.write(sysex({0xf0, 0x02, 0xf7}));
		limiter.processSample();
		expect(bytes, {0xf0, 0x01, 0xf7, 0xf0});
	}

	// Some hosts send a tuning dump before the first notes. A note cannot overtake a dump that is already on the
	// wire, so a device that ignores the dump anyway filters it out instead of letting the notes wait for it.
	void testSysexFilter()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.disableRateLimit();
		limiter.setSysexFilter([](const SysexBuffer& _sysex) { return !isUniversalTuningSysex(_sysex); });

		limiter.write(sysex({0xf0, 0x7e, 0x7f, 0x08, 0x01, 0x00, 0xf7}));
		limiter.write(sysex({0xf0, 0x01, 0xf7}));
		limiter.processSample();

		expect(bytes, {0xf0, 0x01, 0xf7});
	}

	void testSysexReadyCallback()
	{
		std::vector<uint8_t> bytes;
		bool ready = false;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.setSamplerate(1000.0f);
		limiter.setRateLimit(1000.0f);
		limiter.setSysexReadyCallback([&] { return ready; });

		limiter.write(sysex({0xf0, 0x01, 0xf7}));
		limiter.write(midi(0, M_CONTROLCHANGE, MC_EXPRESSION, 7));
		for (int i = 0; i < 10; ++i)
			limiter.processSample();
		expect(bytes, {M_CONTROLCHANGE, MC_EXPRESSION, 7});

		ready = true;
		for (int i = 0; i < 10; ++i)
			limiter.processSample();
		expect(bytes, {M_CONTROLCHANGE, MC_EXPRESSION, 7, 0xf0, 0x01, 0xf7});

		// ...also when event order is preserved and the SysEx waits in the realtime queue
		std::vector<uint8_t> ordered;
		ready = false;
		MidiRateLimiter orderedLimiter([&](const uint8_t _byte) { ordered.push_back(_byte); });
		orderedLimiter.setPreserveEventOrder(true);
		orderedLimiter.setSamplerate(1000.0f);
		orderedLimiter.setRateLimit(1000.0f);
		orderedLimiter.setSysexReadyCallback([&] { return ready; });
		orderedLimiter.write(sysex({0xf0, 0x02, 0xf7}));
		for (int i = 0; i < 10; ++i)
			orderedLimiter.processSample();
		expect(ordered, {});
		ready = true;
		for (int i = 0; i < 10; ++i)
			orderedLimiter.processSample();
		expect(ordered, {0xf0, 0x02, 0xf7});
	}

	void testFileSysexCancellation()
	{
		for(bool ordered : {false, true})
		{
			std::vector<uint8_t> bytes;
			MidiRateLimiter limiter([&](uint8_t b) { bytes.push_back(b); });
			limiter.setPreserveEventOrder(ordered);
			for(uint32_t generation = 0; generation < 100; ++generation)
			{
				SMidiEvent reset(MidiEventSource::Host);
				reset.sysex = {0xf0, 0x7e, 0x7f, 9, 1, 0xf7};
				reset.cancelOnTransportChange = true;
				reset.transportGeneration = generation;
				limiter.write(std::move(reset));
				limiter.transportDiscontinuity(generation + 1);
			}
			SMidiEvent dump(MidiEventSource::Host);
			dump.sysex = {0xf0, 1, 0xf7};
			limiter.write(std::move(dump));
			limiter.transportDiscontinuity(101);
			limiter.processSample();
			expect(bytes, {0xf0, 1, 0xf7});
		}

		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](uint8_t b) { bytes.push_back(b); });
		limiter.setSamplerate(1000);
		limiter.setRateLimit(1000);
		SMidiEvent fileSysex(MidiEventSource::Host);
		fileSysex.sysex = {0xf0, 1, 2, 0xf7};
		fileSysex.cancelOnTransportChange = true;
		limiter.write(std::move(fileSysex));
		limiter.processSample();
		limiter.transportDiscontinuity(1);
		for(int i = 0; i < 10; ++i) limiter.processSample();
		expect(bytes, {0xf0, 1, 2, 0xf7}); // finish an already-started message
	}

	void testOrderedResetPause()
	{
		int sample = 0, resetEnd = -1, noteStart = -1;
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](uint8_t b)
		{
			bytes.push_back(b);
			if(b == 0xf7) resetEnd = sample;
			if(b == 0x90) noteStart = sample;
		});
		limiter.setPreserveEventOrder(true);
		limiter.setResetPause(0.05f);
		limiter.setSamplerate(1000);
		limiter.setRateLimit(1000);
		SMidiEvent reset(MidiEventSource::Host);
		reset.sysex = {0xf0, 0x7e, 0x7f, 9, 1, 0xf7};
		limiter.write(std::move(reset));
		limiter.write(midi(0, 0x90, 60, 100));
		for(; sample < 100; ++sample) limiter.processSample();
		expect(bytes, {0xf0, 0x7e, 0x7f, 9, 1, 0xf7, 0x90, 60, 100});
		if(resetEnd < 0 || noteStart - resetEnd < 50) std::abort();
	}

} // namespace

	// idle(_matches) looks at matching messages only: a stream of others behind or ahead of one does not keep it
	// false, and it is false until the matching one has gone out completely
	void testIdleForMatchingMessages()
	{
		std::vector<uint8_t> bytes;
		MidiRateLimiter limiter([&](const uint8_t _byte) { bytes.push_back(_byte); });
		limiter.setSamplerate(44100.0f);
		limiter.setDefaultRateLimit();

		const auto isProgramChange = [](const SMidiEvent& _e) { return _e.sysex.empty() && (_e.a & 0xf0) == M_PROGRAMCHANGE; };

		for (int i = 0; i < 20; ++i)
			limiter.write(midi(0, M_TIMINGCLOCK));
		if (!limiter.idle(isProgramChange) || limiter.idle())
			std::abort();

		limiter.write(midi(0, M_PROGRAMCHANGE, 5));
		limiter.write(midi(0, M_TIMINGCLOCK));
		if (limiter.idle(isProgramChange))
			std::abort();

		// until the program change has gone out: the clocks ahead of it, then its two bytes
		size_t samples = 0;
		while (!limiter.idle(isProgramChange) && samples < 44100)
		{
			limiter.processSample();
			++samples;
		}
		if (samples >= 44100 || bytes.size() < 22)
			std::abort();
		expect(std::vector<uint8_t>(bytes.begin() + 20, bytes.begin() + 22), {M_PROGRAMCHANGE, 5});

		for (int i = 0; i < 20; ++i)
			limiter.write(midi(0, M_TIMINGCLOCK));
		if (!limiter.idle(isProgramChange) || limiter.idle())
			std::abort();
	}

int main()
{
	baseLib::disableErrorDialogs();

	testFileSysexCancellation();
	testOrderedResetPause();
	testRunningStatus();
	testTransportDropsQueuedEvents();
	testTransportFinishesPartialMessageThenSilences();
	testSecondDiscontinuityStillSilences();
	testRealtimeOvertakesSysex();
	testSysexPauseExpiresWhileIdle();
	testSysexPauseThreshold();
	testSysexFilter();
	testSysexReadyCallback();
	testIdleForMatchingMessages();
	return 0;
}
