#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#include "dsp56kBase/sharedaudiobuffer.h"
#include "dsp56kEmu/audio.h"

namespace dsp56k
{
	class Memory;
}

namespace nova
{
	class Dsp;

	// The LFOs of the voices of one DSP. They run on while a voice does not sound, and one that is not retriggered by a
	// note keeps its place to the beat that way. A DSP that got no frames for a while continues them where they would be.
	class IdleLfos
	{
	public:
		static constexpr uint32_t VoiceCount = 4;
		static constexpr uint32_t LfoCount = VoiceCount * 2;

		// _phaseAddr: Y address of the first LFO of the first voice. 0 = not known, the rates never become valid
		explicit IdleLfos(const uint32_t _phaseAddr) : m_phaseAddr(_phaseAddr) {}

		// Once per frame while nothing changes the LFOs, measures how fast they run
		void measure(const dsp56k::Memory& _memory);
		void restartMeasurement();
		bool ratesValid() const { return m_ratesValid; }

		void advance(dsp56k::Memory& _memory, uint64_t _frames);

	private:
		uint32_t getPhaseAddr(uint32_t _lfo) const;

		const uint32_t m_phaseAddr;
		std::array<uint32_t, LfoCount> m_lastPhase{};
		std::array<uint64_t, LfoCount> m_travel{};		// over the frames measured so far
		std::array<uint64_t, LfoCount> m_rate{};		// phase per MeasureFrames frames
		uint32_t m_measuredFrames = 0;
		bool m_ratesValid = false;
		uint32_t m_random = 0x2545f491;
	};

	// Feeds the voice DSPs and sums their output, frame by frame and in order.
	//
	// A voice DSP calculates its four voices all the time, sounding or not. One that has nothing to play is no longer
	// fed: its thread blocks waiting for input and the sum does not wait for it. The firmware asks a DSP for the
	// envelope of each of its sounding voices, every 25 ms or so, and leaves it alone otherwise. So a DSP the H8 has
	// not written to for a while and that puts out silence has no voice to play. The next access of the H8 wakes it.
	//
	// The voice DSPs get no further ahead of the FX DSPs than MaxLead frames, more input waits here. What the H8 writes
	// takes effect in the frame a voice DSP is at, so their lead is part of the latency from a note to its sound.
	class VoiceFeed
	{
	public:
		using RxFrame = dsp56k::Audio::RxFrame;
		using TxFrame = dsp56k::Audio::TxFrame;
		using SumCallback = std::function<void(const TxFrame&)>;

		static constexpr uint32_t MaxLead = 48;

		// Called for one frame after the other, on the thread that completes it: a voice DSP's, or one that calls push() or
		// setConsumedFrames(). So the callback must not wait for anything these threads provide
		void setSumCallback(SumCallback _callback) { m_sumCallback = std::move(_callback); }

		// All DSPs have to be added before the first frame is pushed
		size_t addDsp(Dsp& _dsp);

		// Off = all voice DSPs are fed all the time. Any thread, at any time
		void setPauseIdle(const bool _pause) { m_pauseIdle.store(_pause, std::memory_order_relaxed); }

		// audio thread: a frame of input for all voice DSPs
		void push(const RxFrame& _frame);

		// FX DSP threads: how many of the sums all of them have taken
		void setConsumedFrames(uint64_t _count);

		// DSP threads
		RxFrame pop(size_t _index);
		void addFrame(size_t _index, const TxFrame& _frame);

		void terminate();

		// frames a DSP was not fed, for tests
		uint64_t getSkippedFrames(const size_t _index) const { return m_voiceDsps[_index]->totalSkipped.load(std::memory_order_relaxed); }

	private:
		static constexpr uint32_t Capacity = 128;	// frames that may be under way, more than Hardware ever has
		static constexpr uint32_t MinBatch = 8;		// the FX DSPs hand on frames in groups, waking a thread is not free

		struct VoiceDsp
		{
			explicit VoiceDsp(Dsp& _dsp);

			Dsp& dsp;

			dsp56k::SharedAudioBuffer<RxFrame, Capacity> input;
			const uint32_t consumer;

			// DSP thread
			IdleLfos lfos;
			uint32_t hostAccessCount = 0;
			uint32_t quietFrames = 0;		// since the last access of the H8
			uint32_t silentFrames = 0;

			// from the DSP thread: nothing to play, as long as the H8 does not access the DSP again
			std::atomic<bool> idle{false};
			std::atomic<uint32_t> idleHostAccessCount{0};

			// to the DSP thread: the input frame in front of which that many frames were skipped
			uint64_t skippedFrames = 0;		// guarded by m_mutex
			std::atomic<uint64_t> wakeFrame{~0ull};
			std::atomic<uint64_t> wakeSkippedFrames{0};
			std::atomic<uint64_t> totalSkipped{0};

			// guarded by m_mutex: the frames it was fed for but has not delivered yet
			std::array<uint64_t, Capacity> owed{};
			uint64_t owedRead = 0;
			uint64_t owedWrite = 0;

			// and what it delivered before it was fed: a DSP sends a frame, then waits for its next input
			std::array<TxFrame, 4> early;
			uint32_t earlyCount = 0;
		};

		struct Sum
		{
			TxFrame frame;
			uint32_t pending = 0;			// DSPs that have to deliver yet
		};

		void feedFrames();
		void feedFrame(const RxFrame& _frame);
		void completeFrames();

		std::vector<std::unique_ptr<VoiceDsp>> m_voiceDsps;
		std::atomic<bool> m_pauseIdle{true};

		std::mutex m_mutex;

		std::vector<uint8_t> m_fed;						// per DSP, for the frame at hand
		std::array<RxFrame, Capacity> m_inputs;
		uint64_t m_inputWrite = 0;
		std::atomic<uint64_t> m_fedFrames{0};			// of the input, the rest waits
		std::atomic<uint64_t> m_consumedFrames{0};
		std::array<Sum, Capacity> m_sums;
		uint64_t m_sumRead = 0;							// sums are numbered like the input, m_fedFrames is their end
		SumCallback m_sumCallback;

		std::atomic<bool> m_terminated{false};
	};
}
