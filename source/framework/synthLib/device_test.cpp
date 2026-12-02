// The host's transport start/stop/seek marker is not MIDI - it carries no status
// or data bytes. Device::process must hand it to onTransportDiscontinuity, never
// to sendMidi: devices push an event's bytes straight into their emulated UART,
// and a lone 0x00 there completes the firmware's running-status message, which
// on at least one device turned every "play" into a Program Change.
#include "consoleTools.h"
#include "device.h"
#include "midiRoutingMatrix.h"
#include "plugin.h"
#include "baseLib/os.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <vector>

namespace
{
	using namespace synthLib;

	class TestDevice : public Device
	{
	public:
		TestDevice() : Device(DeviceCreateParams()) {}

		std::vector<SMidiEvent> m_midiSent;
		std::vector<SMidiEvent> m_transportEvents;
		std::vector<SMidiEvent> m_received;	// both of the above, in the order they arrived

		float getSamplerate() const override { return 44100.0f; }
		bool isValid() const override { return true; }
		bool getState(std::vector<uint8_t>&, StateType) override { return false; }
		bool setState(const std::vector<uint8_t>&, StateType) override { return false; }
		uint32_t getChannelCountIn() override { return 0; }
		uint32_t getChannelCountOut() override { return 2; }

	protected:
		void readMidiOut(std::vector<SMidiEvent>&) override {}
		void processAudio(const TAudioInputs&, const TAudioOutputs&, size_t) override {}
		bool sendMidi(const SMidiEvent& _ev, std::vector<SMidiEvent>&) override
		{
			m_midiSent.push_back(_ev);
			m_received.push_back(_ev);
			return true;
		}
		void onTransportDiscontinuity(const SMidiEvent& _ev) override
		{
			m_transportEvents.push_back(_ev);
			m_received.push_back(_ev);
		}
	};

	// Has an audio input and a second stereo output. Reads the input, then writes every output.
	class FeedbackProbe final : public TestDevice
	{
	public:
		bool m_heardOutput = false;

		uint32_t getChannelCountIn() override { return 2; }
		uint32_t getChannelCountOut() override { return 4; }

	protected:
		void processAudio(const TAudioInputs& _inputs, const TAudioOutputs& _outputs, const size_t _size) override
		{
			for (size_t i = 0; i < _size; ++i)
			{
				if (_inputs[0][i] != 0.0f || _inputs[1][i] != 0.0f)
					m_heardOutput = true;
			}

			for (size_t c = 0; c < 4; ++c)
				std::fill_n(_outputs[c], _size, 1.0f);
		}
	};

	// Stamps every event the way a device with a sample scheduling firmware does
	class StampingDevice final : public TestDevice
	{
	protected:
		bool sendMidi(const SMidiEvent& _ev, std::vector<SMidiEvent>&) override
		{
			auto e = _ev;
			stampOffset(e);
			m_midiSent.push_back(e);
			return true;
		}
	};

	// Sends its LCD as a front panel frame after every block
	class PanelDevice final : public TestDevice
	{
	protected:
		void readMidiOut(std::vector<SMidiEvent>& _midiOut) override
		{
			const uint8_t cells[] = {'H', 'i'};
			fp::sendLcdText(_midiOut, 2, 1, cells);
		}
	};

	// Answers every SysEx right away, as a device does that keeps what is asked for in C++, and plays a note of its own
	class ReplyingDevice final : public TestDevice
	{
	protected:
		bool sendMidi(const SMidiEvent& _ev, std::vector<SMidiEvent>& _response) override
		{
			if (!_ev.sysex.empty())
				_response.emplace_back(MidiEventSource::Device).sysex = {0xf0, 0x01, 0xf7};
			return true;
		}
		void readMidiOut(std::vector<SMidiEvent>& _midiOut) override
		{
			_midiOut.emplace_back(MidiEventSource::Device, 0x90, 0x40, 0x7f);
		}
	};

	// Its firmware answers F0 11 <n> F7 a block later with F0 12 <n> F7, and F0 13 <n> F7 with F0 14 <n> 00 F7 and
	// F0 14 <n> 01 F7 one block apart. F0 15 <n> F7 is answered in C++ right away, with what the firmware sends for
	// F0 11 <n> F7
	class FirmwareDevice final : public TestDevice
	{
	public:
		// sent with the next block, asked for or not
		std::vector<SysexBuffer> m_firmwareOut;

	protected:
		bool sendMidi(const SMidiEvent& _ev, std::vector<SMidiEvent>& _response) override
		{
			const auto& s = _ev.sysex;
			if (s.size() != 4)
				return true;

			const auto n = s[2];

			switch (s[1])
			{
			case 0x11:
				expectReply(_ev.source, expectBytes({{1, 0x12}, {2, n}}));
				m_next.push_back({0xf0, 0x12, n, 0xf7});
				break;
			case 0x13:
				expectReply(_ev.source, [n](const SMidiEvent& _e)
				{
					const auto& r = _e.sysex;
					if (r.size() != 5 || r[1] != 0x14 || r[2] != n)
						return ReplyMatch::None;
					return r[3] ? ReplyMatch::Complete : ReplyMatch::Partial;
				});
				m_next.push_back({0xf0, 0x14, n, 0x00, 0xf7});
				m_later.push_back({0xf0, 0x14, n, 0x01, 0xf7});
				break;
			case 0x15:
				_response.emplace_back(MidiEventSource::Device).sysex = {0xf0, 0x12, n, 0xf7};
				break;
			default:;
			}
			return true;
		}

		void readMidiOut(std::vector<SMidiEvent>& _midiOut) override
		{
			for (auto& s : m_firmwareOut)
				_midiOut.emplace_back(MidiEventSource::Device).sysex = std::move(s);

			m_firmwareOut = std::move(m_next);
			m_next = std::move(m_later);
			m_later.clear();
		}

	private:
		std::vector<SysexBuffer> m_next;
		std::vector<SysexBuffer> m_later;
	};

	void expect(const bool _condition)
	{
		if (!_condition)
			std::abort();
	}

	void testTransportMarkerBypassesSendMidi()
	{
		TestDevice device;

		SMidiEvent marker(MidiEventSource::Internal);
		marker.type = MidiEventType::TransportDiscontinuity;
		marker.transportGeneration = 7;

		const SMidiEvent note(MidiEventSource::Host, 0x90, 0x40, 0x7f);

		std::vector<SMidiEvent> midiOut;
		float buffer[8] = {};
		float* const ptr = buffer;
		const TAudioInputs in = {ptr, ptr, nullptr, nullptr};
		const TAudioOutputs out = {ptr, ptr};

		device.process(in, out, 8, {marker, note}, midiOut);

		// The marker reaches the transport hook and nothing else...
		expect(device.m_transportEvents.size() == 1);
		expect(device.m_transportEvents.front().transportGeneration == 7);

		// ...while sendMidi sees only real MIDI. A marker leaking in here would be
		// pushed to the firmware as a 0x00 byte.
		expect(device.m_midiSent.size() == 1);
		expect(device.m_midiSent.front().type == MidiEventType::Midi);
		expect(device.m_midiSent.front().a == 0x90);
	}

	// The stamp is the offset in the block plus the samples of all blocks before it plus the extra latency
	void testStampOffsetCountsProcessedSamples()
	{
		StampingDevice device;
		device.setExtraLatencySamples(10);

		std::vector<SMidiEvent> midiOut;
		float buffer[8] = {};
		float* const ptr = buffer;
		const TAudioInputs in = {ptr, ptr, nullptr, nullptr};
		const TAudioOutputs out = {ptr, ptr};

		for (uint32_t block = 0; block < 3; ++block)
			device.process(in, out, 8, {SMidiEvent(MidiEventSource::Host, 0x90, 0x40, 0x7f, 3)}, midiOut);

		expect(device.m_midiSent.size() == 3);
		expect(device.m_midiSent[0].offset == 3 + 0 + 10);
		expect(device.m_midiSent[1].offset == 3 + 8 + 10);
		expect(device.m_midiSent[2].offset == 3 + 16 + 10);
	}

	// A console's runner hands the device its MIDI with the next block and decodes what the device sends back
	void testDeviceRunner()
	{
		PanelDevice device;
		DeviceRunner runner(device, 16);

		std::vector<uint8_t> lcd;
		runner.getFrontPanel().evLcdText.addListener([&](uint32_t, uint32_t, const std::vector<uint8_t>& _cells) { lcd = _cells; });

		runner.addMidi(SMidiEvent(MidiEventSource::Host, 0x90, 0x40, 0x7f));
		runner.process();
		runner.process();

		expect(device.m_midiSent.size() == 1);
		expect(runner.getFramesProcessed() == 32);
		expect(lcd == std::vector<uint8_t>{'H', 'i'});
	}

	// Hardware can deliver one dump in several chunks. Plugin reassembles them, and the device has to
	// receive the whole message exactly once - not the reassembled message plus the raw pieces it was
	// built from. A continuation with no start before it is garbage and must not reach the device.
	void testChunkedSysexReachesDeviceOnce()
	{
		TestDevice device;
		Plugin plugin(&device, [](auto* _d) { return _d; });
		plugin.setMidiClockEnabled(false);
		plugin.setHostSamplerate(44100.0f, 0.0f);
		plugin.setBlockSize(8);

		auto chunk = [](const std::initializer_list<uint8_t> _bytes)
		{
			SMidiEvent ev(MidiEventSource::Physical);
			ev.sysex.assign(_bytes.begin(), _bytes.end());
			return ev;
		};

		plugin.addMidiEvent(chunk({0xf0, 0x00, 0x20}));	// start
		plugin.addMidiEvent(chunk({0x33, 0x01}));			// middle
		plugin.addMidiEvent(chunk({0x10, 0xf7}));			// end
		plugin.addMidiEvent(chunk({0x44, 0xf7}));			// a fragment with no start before it

		float left[8] = {};
		float right[8] = {};
		TAudioInputs in{};
		TAudioOutputs out{};
		out[0] = left;
		out[1] = right;
		for (int block = 0; block < 4; ++block)
			plugin.process(in, out, 8, 120.0f, 0.0f, false, false);

		expect(device.m_midiSent.size() == 1);
		const std::vector<uint8_t> expected{0xf0, 0x00, 0x20, 0x33, 0x01, 0x10, 0xf7};
		const auto& received = device.m_midiSent.front().sysex;
		expect(std::vector<uint8_t>(received.begin(), received.end()) == expected);
	}

	// A host that leaves the input bus and an output bus inactive passes null for both. Plugin stands
	// in a buffer for each, and the input's has to stay silent: one shared buffer fed whatever the
	// device wrote to the missing output straight back into its input.
	void testMissingInputDoesNotHearMissingOutput()
	{
		FeedbackProbe device;
		Plugin plugin(&device, [](auto* _d) { return _d; });
		plugin.setMidiClockEnabled(false);
		plugin.setHostSamplerate(44100.0f, 0.0f);
		plugin.setBlockSize(8);

		float left[8] = {};
		float right[8] = {};
		TAudioInputs in{};
		TAudioOutputs out{};
		out[0] = left;
		out[1] = right;
		for (int block = 0; block < 4; ++block)
			plugin.process(in, out, 8, 120.0f, 0.0f, false, false);

		expect(!device.m_heardOutput);
	}

	// A host plays a loop and its blocks do not end at the loop end, it only reports the jump back with the next
	// block. The notes of the new pass that come before that must not be taken for leftovers of the old one: a
	// rate limited device drops those and silences the channel, so the first note of every pass went missing.
	class LoopHost
	{
	public:
		static constexpr float Samplerate = 44100.0f;
		static constexpr float Bpm = 120.0f;
		static constexpr uint32_t BlockSize = 512;
		static constexpr double SamplesPerQuarter = 60.0 * Samplerate / Bpm;

		LoopHost() : m_plugin(&m_device, [](auto* _d) { return _d; })
		{
			m_plugin.setMidiClockEnabled(false);
			m_plugin.setHostSamplerate(Samplerate, 0.0f);
			m_plugin.setBlockSize(BlockSize);
			m_out[0] = m_left;
			m_out[1] = m_right;
		}

		void note(const int _offset, const uint8_t _key)
		{
			m_plugin.addMidiEvent(SMidiEvent(MidiEventSource::Host, 0x90, _key, 0x7f, static_cast<uint32_t>(_offset)));
		}

		void block(const double _ppq, const HostLoop& _loop)
		{
			m_plugin.process(m_in, m_out, BlockSize, Bpm, _ppq, true, true, _loop);
		}

		const SMidiEvent& received(const uint8_t _key) const
		{
			for (const auto& e : m_device.m_received)
			{
				if (e.type == MidiEventType::Midi && e.b == _key)
					return e;
			}
			std::abort();
		}

		// position of the first event with this key, or of the n-th transport marker, in the order the device got them
		size_t indexOfKey(const uint8_t _key) const
		{
			for (size_t i = 0; i < m_device.m_received.size(); ++i)
			{
				if (m_device.m_received[i].type == MidiEventType::Midi && m_device.m_received[i].b == _key)
					return i;
			}
			std::abort();
		}
		size_t indexOfMarker(const size_t _n) const
		{
			size_t n = 0;
			for (size_t i = 0; i < m_device.m_received.size(); ++i)
			{
				if (m_device.m_received[i].type == MidiEventType::TransportDiscontinuity && n++ == _n)
					return i;
			}
			std::abort();
		}

		TestDevice m_device;
		Plugin m_plugin;

	private:
		float m_left[BlockSize] = {};
		float m_right[BlockSize] = {};
		TAudioInputs m_in{};
		TAudioOutputs m_out{};
	};

	void testLoopWrapInsideBlock()
	{
		LoopHost host;
		const HostLoop loop{true, 4.0, 5.0};
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;

		// the loop ends 500 samples into the second block
		const double start = loop.ppqEnd - (LoopHost::BlockSize + 500) * q;
		host.block(start, loop);

		host.note(100, 60);		// the old pass
		host.note(500, 62);		// the first note of the new pass, on the wrap sample
		host.block(start + LoopHost::BlockSize * q, loop);

		// the host reports the jump back now, 12 samples into the new pass
		host.note(0, 64);
		host.block(loop.ppqStart + 12 * q, loop);
		host.block(loop.ppqStart + (12 + LoopHost::BlockSize) * q, loop);

		// one jump, on the sample before the wrap, not a second one when the host reports it
		expect(host.m_device.m_transportEvents.size() == 1);
		const auto& marker = host.m_device.m_transportEvents.front();
		expect(marker.offset == 499);

		// the old pass before it, the new pass behind it and in its generation
		expect(host.indexOfKey(60) < host.indexOfMarker(0));
		expect(host.indexOfMarker(0) < host.indexOfKey(62));
		expect(host.received(60).transportGeneration < marker.transportGeneration);
		expect(host.received(62).transportGeneration == marker.transportGeneration);
		expect(host.received(64).transportGeneration == marker.transportGeneration);
	}

	void testShortLoopWrapsTwiceInOneBlock()
	{
		LoopHost host;
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;
		const HostLoop loop{true, 8.0, 8.0 + 200 * q};	// 200 samples long

		host.block(loop.ppqStart - LoopHost::BlockSize * q, loop);

		host.note(200, 60);
		host.note(400, 62);
		host.block(loop.ppqStart, loop);	// wraps at 200 and 400

		const auto& markers = host.m_device.m_transportEvents;
		expect(markers.size() == 2);
		expect(markers[0].offset == 199);
		expect(markers[1].offset == 399);
		expect(host.received(60).transportGeneration == markers[0].transportGeneration);
		expect(host.received(62).transportGeneration == markers[1].transportGeneration);
		expect(host.indexOfMarker(0) < host.indexOfKey(60));
		expect(host.indexOfKey(60) < host.indexOfMarker(1));
		expect(host.indexOfMarker(1) < host.indexOfKey(62));

		// the next block wraps at 88, 288 and 488, and does not start with a jump of its own
		host.block(loop.ppqStart + (LoopHost::BlockSize - 400) * q, loop);
		expect(markers.size() == 5);
		expect(markers[2].offset == 87);
		expect(markers[4].offset == 487);
	}

	// A host that ends its block at the loop end: the jump is at the start of the next block, as without a loop
	void testLoopWrapAtBlockEnd()
	{
		LoopHost host;
		const HostLoop loop{true, 4.0, 5.0};
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;

		host.block(loop.ppqEnd - 2 * LoopHost::BlockSize * q, loop);
		host.block(loop.ppqEnd - LoopHost::BlockSize * q, loop);

		host.note(0, 62);
		host.block(loop.ppqStart, loop);

		expect(host.m_device.m_transportEvents.size() == 1);
		expect(host.indexOfMarker(0) < host.indexOfKey(62));
		expect(host.received(62).transportGeneration == host.m_device.m_transportEvents.front().transportGeneration);
	}

	// A host that reports a loop but plays on past its end. The marker is spent, a second one would only silence
	// the device once more
	void testLoopNotTakenIsNoJump()
	{
		LoopHost host;
		const HostLoop loop{true, 4.0, 5.0};
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;

		const double start = loop.ppqEnd - (LoopHost::BlockSize + 500) * q;
		host.block(start, loop);
		host.block(start + LoopHost::BlockSize * q, loop);
		host.block(start + 2 * LoopHost::BlockSize * q, loop);	// past the loop end
		host.block(start + 3 * LoopHost::BlockSize * q, loop);

		expect(host.m_device.m_transportEvents.size() == 1);
	}

	// A tracker stretches its timeline instead of the tempo: OpenMPT plays a pattern delay or swing by moving the
	// position slower or faster than the tempo it reports. That is no jump, each one silenced the device
	void testStretchedTimelineIsNoJump()
	{
		LoopHost host;
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;

		double ppq = 0.0;
		for (const double rate : {1.0, 0.5, 0.5, 0.0, 0.0, 0.25, 1.5, 2.0, 2.0, 0.75, 1.0})
		{
			host.block(ppq, {});
			ppq += rate * LoopHost::BlockSize * q;
		}

		expect(host.m_device.m_transportEvents.empty());
	}

	// Still a jump: back by any amount, and forward by more than the block could have stretched to
	void testSeeksAreJumps()
	{
		constexpr auto q = 1.0 / LoopHost::SamplesPerQuarter;
		const auto seek = [&](const double _by)
		{
			LoopHost host;
			host.block(4.0, {});
			host.block(4.0 + LoopHost::BlockSize * q + _by, {});
			return host.m_device.m_transportEvents.size();
		};

		expect(seek(-0.02 - LoopHost::BlockSize * q) == 1);	// back to just before where the last block started
		expect(seek(-1.0) == 1);
		expect(seek(-4.0) == 1);	// back to the start, a bounce for example
		expect(seek(1.0) == 1);
		expect(seek(16.0) == 1);
	}

	// The firmware takes the first clock after Start for the downbeat, so that clock has to fall on the host's
	// next quarter, and on the start itself when the host starts on one. It came a quarter late there once,
	// which put the downbeat of everything synced to it on the host's second beat
	void testMidiClockStartsOnTheNextQuarter()
	{
		// samples from Start to the first clock, for a host that starts playing at _ppqPos
		auto firstClockAfterStart = [](const double _ppqPos)
		{
			StampingDevice device;
			Plugin plugin(&device, [](auto* _d) { return _d; });
			plugin.setHostSamplerate(44100.0f, 0.0f);
			plugin.setBlockSize(64);

			constexpr float bpm = 120.0f;
			constexpr double quartersPerSample = bpm / 60.0 / 44100.0;

			float left[64] = {};
			float right[64] = {};
			TAudioInputs in{};
			TAudioOutputs out{};
			out[0] = left;
			out[1] = right;

			// a little over a quarter at 120 bpm, 22050 samples
			for (int block = 0; block < 400; ++block)
				plugin.process(in, out, 64, bpm, _ppqPos + block * 64 * quartersPerSample, true, true);

			const auto& sent = device.m_midiSent;
			const auto start = std::find_if(sent.begin(), sent.end(), [](const SMidiEvent& _e) { return _e.a == M_START; });
			const auto clock = std::find_if(sent.begin(), sent.end(), [](const SMidiEvent& _e) { return _e.a == M_TIMINGCLOCK; });
			expect(start != sent.end() && clock != sent.end());
			return static_cast<int64_t>(clock->offset) - static_cast<int64_t>(start->offset);
		};

		auto near = [](const int64_t _samples, const int64_t _expected) { return std::abs(_samples - _expected) <= 2; };

		expect(near(firstClockAfterStart(0.0), 0));
		expect(near(firstClockAfterStart(3.0), 0));
		expect(near(firstClockAfterStart(1.5), 11025));
		expect(near(firstClockAfterStart(0.75), 5512));

		// float error in the host's position is still the quarter, not a quarter later
		expect(near(firstClockAfterStart(3.0 + 1e-9), 0));
		expect(near(firstClockAfterStart(3.0 - 1e-9), 0));
	}

	// A host that plays at 120 bpm and jumps while playing. Records where the device got Stop, Start and the clocks
	class ClockHost
	{
	public:
		static constexpr float Samplerate = 44100.0f;
		static constexpr float Bpm = 120.0f;
		static constexpr uint32_t BlockSize = 512;
		static constexpr double Q = Bpm / 60.0 / Samplerate;	// quarters per sample

		ClockHost() : m_plugin(&m_device, [](auto* _d) { return _d; })
		{
			m_plugin.setHostSamplerate(Samplerate, 0.0f);
			m_plugin.setBlockSize(BlockSize);
			m_out[0] = m_left;
			m_out[1] = m_right;
		}

		// returns the absolute sample the block starts at
		int64_t block(const double _ppq, const HostLoop& _loop = {})
		{
			const auto start = m_samples;
			m_plugin.process(m_in, m_out, BlockSize, Bpm, _ppq, true, true, _loop);
			m_samples += BlockSize;
			return start;
		}

		// the n-th event with this status, as an absolute sample, the extra latency taken out
		int64_t nth(const uint8_t _status, const size_t _n) const
		{
			size_t n = 0;
			for (const auto& e : m_device.m_midiSent)
			{
				if (e.a == _status && n++ == _n)
					return static_cast<int64_t>(e.offset) - static_cast<int64_t>(m_device.getExtraLatencySamples());
			}
			return -1;
		}

		// the first clock at or after _sample
		int64_t clockFrom(const int64_t _sample) const
		{
			for (const auto& e : m_device.m_midiSent)
			{
				const auto at = static_cast<int64_t>(e.offset) - static_cast<int64_t>(m_device.getExtraLatencySamples());
				if (e.a == M_TIMINGCLOCK && at >= _sample)
					return at;
			}
			return -1;
		}

		size_t count(const uint8_t _status) const
		{
			return static_cast<size_t>(std::count_if(m_device.m_midiSent.begin(), m_device.m_midiSent.end(),
				[&](const SMidiEvent& _e) { return _e.a == _status; }));
		}

		StampingDevice m_device;
		Plugin m_plugin;

	private:
		int64_t m_samples = 0;
		float m_left[BlockSize] = {};
		float m_right[BlockSize] = {};
		TAudioInputs m_in{};
		TAudioOutputs m_out{};
	};

	// A seek while playing starts the clock over from where the host is now. It ran on, off the host's grid, and the
	// firmware went on counting from the old position
	void testMidiClockFollowsASeek()
	{
		ClockHost host;
		double ppq = 0.0;
		for (int i = 0; i < 8; ++i, ppq += ClockHost::BlockSize * ClockHost::Q)
			host.block(ppq);

		const auto at = host.block(8.5);	// half a quarter before beat 9

		expect(host.count(M_START) == 2);
		expect(host.count(M_STOP) == 1);
		expect(host.nth(M_STOP, 0) == at);
		expect(host.nth(M_START, 1) == at);

		// the first clock after it on beat 9, not where the old run would have put it
		for (int i = 1; i < 30; ++i)
			host.block(8.5 + i * ClockHost::BlockSize * ClockHost::Q);
		expect(std::abs(host.clockFrom(at) - (at + 11025)) <= 2);
	}

	// A loop wrap inside a block starts the clock over on its sample, the first clock of the new pass on the loop start
	void testMidiClockFollowsALoopWrap()
	{
		ClockHost host;
		const HostLoop loop{true, 4.0, 5.0};

		// the loop ends 300 samples into the second block
		const double start = loop.ppqEnd - (ClockHost::BlockSize + 300) * ClockHost::Q;
		host.block(start, loop);
		const auto second = host.block(start + ClockHost::BlockSize * ClockHost::Q, loop);
		host.block(loop.ppqStart + (ClockHost::BlockSize - 300) * ClockHost::Q, loop);	// the host reports it

		expect(host.count(M_START) == 2);
		expect(host.count(M_STOP) == 1);
		expect(host.nth(M_START, 1) == second + 299);
		expect(std::abs(host.clockFrom(second + 299) - (second + 300)) <= 1);
	}

	// A device's reply goes back to whoever asked and to the editor. A Virus on the physical port stored both RAM banks
	// that the editor had asked the emulator for. What the device plays goes wherever the routing sends it
	void testRepliesGoBackToWhoAsked()
	{
		ReplyingDevice device;

		auto request = [](const MidiEventSource _source)
		{
			SMidiEvent ev(_source);
			ev.sysex = {0xf0, 0x02, 0xf7};
			return ev;
		};

		std::vector<SMidiEvent> midiOut;
		float buffer[8] = {};
		float* const ptr = buffer;
		const TAudioInputs in = {ptr, ptr, nullptr, nullptr};
		const TAudioOutputs out = {ptr, ptr};

		device.process(in, out, 8, {request(MidiEventSource::Editor), request(MidiEventSource::Physical)}, midiOut);

		expect(midiOut.size() == 3);
		const auto& editorReply = midiOut[0];
		const auto& physicalReply = midiOut[1];
		const auto& note = midiOut[2];

		expect(editorReply.replyTo == MidiEventSource::Editor);
		expect(physicalReply.replyTo == MidiEventSource::Physical);
		expect(note.replyTo == MidiEventSource::Unknown);

		MidiRoutingMatrix matrix;
		matrix.setEnabled(MidiEventSource::Device, MidiEventSource::Host, MidiRoutingMatrix::EventType::All, true);

		expect(matrix.enabled(editorReply, MidiEventSource::Editor));
		expect(!matrix.enabled(editorReply, MidiEventSource::Physical));
		expect(!matrix.enabled(editorReply, MidiEventSource::Host));

		// a librarian on the physical port gets its answer, the editor sees it too
		expect(matrix.enabled(physicalReply, MidiEventSource::Physical));
		expect(matrix.enabled(physicalReply, MidiEventSource::Editor));
		expect(!matrix.enabled(physicalReply, MidiEventSource::Host));

		expect(matrix.enabled(note, MidiEventSource::Physical));
		expect(matrix.enabled(note, MidiEventSource::Host));

		// the routing still decides whether a reply may go there at all
		matrix.setEnabled(MidiEventSource::Device, MidiEventSource::Physical, MidiRoutingMatrix::EventType::SysEx, false);
		expect(!matrix.enabled(physicalReply, MidiEventSource::Physical));
	}

	// What a firmware answers later is a reply to whoever asked, like what a device answers in C++. A JP-8000 on the
	// physical port got its system area written with the firmware's answer to the editor's RQ1
	void testFirmwareRepliesGoBackToWhoAsked()
	{
		FirmwareDevice device;

		std::vector<SMidiEvent> midiOut;
		float buffer[4096] = {};
		float* const ptr = buffer;
		const TAudioInputs in = {ptr, ptr, nullptr, nullptr};
		const TAudioOutputs out = {ptr, ptr};

		auto process = [&](const std::vector<SMidiEvent>& _midiIn = {})
		{
			device.process(in, out, std::size(buffer), _midiIn, midiOut);
		};

		auto request = [](const MidiEventSource _source, const uint8_t _command, const uint8_t _n)
		{
			SMidiEvent ev(_source);
			ev.sysex = {0xf0, _command, _n, 0xf7};
			return ev;
		};

		auto find = [&](const std::initializer_list<uint8_t> _sysex) -> const SMidiEvent&
		{
			const auto it = std::find_if(midiOut.begin(), midiOut.end(), [&](const SMidiEvent& _e)
			{
				return std::equal(_e.sysex.begin(), _e.sysex.end(), _sysex.begin(), _sysex.end());
			});
			expect(it != midiOut.end());
			return *it;
		};

		// the editor's request answered in C++ looks like the firmware's answer to the physical port's: it stays the
		// editor's, and the firmware's answer is the physical port's
		process({request(MidiEventSource::Editor, 0x11, 1), request(MidiEventSource::Physical, 0x11, 2),
			request(MidiEventSource::Physical, 0x11, 4), request(MidiEventSource::Editor, 0x15, 4),
			request(MidiEventSource::Editor, 0x13, 5)});

		expect(midiOut.size() == 1);
		expect(find({0xf0, 0x12, 4, 0xf7}).replyTo == MidiEventSource::Editor);

		// asked for by nobody
		device.m_firmwareOut.push_back({0xf0, 0x12, 3, 0xf7});

		process();

		expect(midiOut.size() == 5);
		expect(find({0xf0, 0x12, 1, 0xf7}).replyTo == MidiEventSource::Editor);
		expect(find({0xf0, 0x12, 2, 0xf7}).replyTo == MidiEventSource::Physical);
		expect(find({0xf0, 0x12, 4, 0xf7}).replyTo == MidiEventSource::Physical);
		expect(find({0xf0, 0x14, 5, 0x00, 0xf7}).replyTo == MidiEventSource::Editor);
		expect(find({0xf0, 0x12, 3, 0xf7}).replyTo == MidiEventSource::Unknown);

		MidiRoutingMatrix matrix;
		expect(!matrix.enabled(find({0xf0, 0x12, 1, 0xf7}), MidiEventSource::Physical));
		expect(matrix.enabled(find({0xf0, 0x12, 2, 0xf7}), MidiEventSource::Physical));
		expect(matrix.enabled(find({0xf0, 0x12, 3, 0xf7}), MidiEventSource::Physical));

		// a complete answer ends its request: the same dump again is nobody's
		device.m_firmwareOut.push_back({0xf0, 0x12, 1, 0xf7});

		process();

		expect(midiOut.size() == 2);
		expect(find({0xf0, 0x14, 5, 0x01, 0xf7}).replyTo == MidiEventSource::Editor);
		expect(find({0xf0, 0x12, 1, 0xf7}).replyTo == MidiEventSource::Unknown);

		// an answer that takes a while is still one, a request that nothing answers for a few seconds is forgotten
		auto answerAfter = [&](const uint8_t _n, const float _seconds)
		{
			process({request(MidiEventSource::Editor, 0x11, _n)});
			device.m_firmwareOut.clear();

			for (size_t samples = 0; samples < static_cast<size_t>(_seconds * device.getSamplerate()); samples += std::size(buffer))
				process();

			device.m_firmwareOut.push_back({0xf0, 0x12, _n, 0xf7});
			process();
			return find({0xf0, 0x12, _n, 0xf7}).replyTo;
		};

		expect(answerAfter(6, 2.0f) == MidiEventSource::Editor);
		expect(answerAfter(7, 4.0f) == MidiEventSource::Unknown);
	}

	// Resets on transport: counts its resets and the audio processed before each
	class ResettingDevice final : public TestDevice
	{
	public:
		std::vector<size_t> m_resets;	// samples processed before each reset
		std::vector<size_t> m_settled;	// the same, once each reset's settle was done
		size_t m_processed = 0;
		uint32_t m_settleMs = 0;
		float m_level = 0.0f;			// what it puts out, until the next reset

		bool canResetOnTransport() const override { return true; }

	protected:
		uint32_t getResetOnTransportSettleMs() const override { return m_settleMs; }
		void processAudio(const TAudioInputs& _in, const TAudioOutputs& _out, const size_t _size) override
		{
			m_processed += _size;
			for (size_t i = 0; i < _size; ++i)
				_out[0][i] = _out[1][i] = m_level + (_in[0] ? _in[0][i] : 0.0f);
		}
		void resetOnTransport() override
		{
			m_resets.push_back(m_processed);
			m_level = 0.0f;
		}
		void resetOnTransportSettled() override { m_settled.push_back(m_processed); }
	};

	void testResetOnPlayStart()
	{
		ResettingDevice device;
		device.setNonRealtime(true);
		device.setResetOnTransport(true);

		float left[64] = {}, right[64] = {};
		TAudioInputs in{};
		TAudioOutputs out{};
		out[0] = left;
		out[1] = right;

		// a block as Plugin::process() hands it over: maybe a marker first, then where the host is
		auto block = [&](const bool _marker, const bool _playing)
		{
			std::vector<SMidiEvent> midi;
			if (_marker)
				midi.emplace_back(MidiEventSource::Internal).type = MidiEventType::TransportDiscontinuity;
			auto& transport = midi.emplace_back(MidiEventSource::Internal);
			transport.type = MidiEventType::HostTransport;
			transport.transport.isPlaying = _playing;
			std::vector<SMidiEvent> midiOut;
			device.process(in, out, 64, midi, midiOut);
		};

		// before the reset the device runs on for the fade of its old output, 20 ms
		const auto fade = static_cast<size_t>(device.getSamplerate() / 50);

		block(false, false);	// stopped
		block(true, true);		// play: reset, before the block
		expect(device.m_resets == std::vector<size_t>{64 + fade});
		block(false, true);
		block(true, true);		// a seek or a loop wrap while playing: the tails ring on
		block(true, false);		// stop: as well
		block(true, false);		// a seek while stopped
		expect(device.m_resets.size() == 1);

		block(true, true);		// play again
		expect(device.m_resets.size() == 2 && device.m_resets.back() == 64 * 6 + fade * 2);

		// turned off, a start does not reset
		device.setResetOnTransport(false);
		block(true, false);
		block(true, true);
		expect(device.m_resets.size() == 2);

		// the settle runs that long in silence after the reset, before the block
		device.setResetOnTransport(true);
		device.m_settleMs = 10;
		block(true, false);
		const auto before = device.m_processed;
		block(true, true);
		const auto settle = static_cast<size_t>(device.getSamplerate() / 100);
		expect(device.m_resets.size() == 3 && device.m_resets.back() == before + fade);
		expect(device.m_processed == before + fade + settle + 64);
		expect(device.m_settled.size() == 3 && device.m_settled.back() == before + fade + settle);

		// what the device put out before the reset fades out over the first 20 ms of the play, instead of stopping
		// from one sample to the next
		device.m_settleMs = 0;
		block(true, false);
		device.m_level = 1.0f;
		std::vector<float> played;
		block(true, true);
		played.insert(played.end(), left, left + 64);
		while (played.size() < fade + 64)
		{
			block(false, true);
			played.insert(played.end(), left, left + 64);
		}
		expect(played.front() > 0.999f);
		expect(std::fabs(played[fade / 2] - 0.5f) < 0.01f);
		for (size_t i = 1; i < fade; ++i)
			expect(played[i] <= played[i - 1] && played[i - 1] - played[i] < 0.002f);
		expect(played[fade] == 0.0f && played.back() == 0.0f);

		device.setNonRealtime(false);
		device.m_settleMs = 4000;
		device.m_level = 1.0f;
		block(true, false);
		const auto beforeLive = device.m_processed;
		const auto settledCount = device.m_settled.size();
		float input[64] = {0.25f};
		in[0] = input;
		block(true, true);
		expect(device.m_processed == beforeLive + 1 + 64 && device.m_resets.back() == beforeLive);
		expect(device.m_settled.size() == settledCount && left[0] == 1.25f);
	}
} // namespace

int main()
{
	baseLib::disableErrorDialogs();

	testTransportMarkerBypassesSendMidi();
	testStampOffsetCountsProcessedSamples();
	testDeviceRunner();
	testChunkedSysexReachesDeviceOnce();
	testMissingInputDoesNotHearMissingOutput();
	testLoopWrapInsideBlock();
	testShortLoopWrapsTwiceInOneBlock();
	testLoopWrapAtBlockEnd();
	testLoopNotTakenIsNoJump();
	testStretchedTimelineIsNoJump();
	testSeeksAreJumps();
	testMidiClockStartsOnTheNextQuarter();
	testMidiClockFollowsASeek();
	testMidiClockFollowsALoopWrap();
	testRepliesGoBackToWhoAsked();
	testFirmwareRepliesGoBackToWhoAsked();
	testResetOnPlayStart();
	return 0;
}
