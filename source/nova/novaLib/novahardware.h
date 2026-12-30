#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "novamc.h"
#include "novarom.h"
#include "novavoicefeed.h"

#include "dsp56kBase/sharedaudiobuffer.h"
#include "dsp56kBase/sharedaudioreducer.h"
#include "dsp56kEmu/audio.h"

#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#include <smmintrin.h>	// SSE 4.1
#elif defined(__aarch64__) || defined(__ARM_ARCH_8) || defined(_M_ARM64)
#include "baseLib/sse2neon.h"	// maps the SSE intrinsics below to ARM NEON
#endif

namespace synthLib
{
	class AsyncWriter;
}

namespace nova
{
	// Sums DSP56k TxFrames from the voice/FX DSPs into a full-precision (non-wrapping) accumulator. Samples
	// are 24-bit two's complement in the low 24 bits, so each incoming frame is sign-extended to int32 before
	// being added. The accumulator (_dst) is seeded with zero by SharedAudioReducer and is only ever summed
	// here, so it must NOT be re-sign-extended. Saturation back to signed 24-bit is applied once, after all
	// producers are summed, in the reducer completion callbacks (clampTo24Bit) - "sum then saturate".
	struct ReduceTxFrameSse
	{
		inline void operator()(dsp56k::Audio::TxFrame& _dst, const dsp56k::Audio::TxFrame& _src) const
		{
			const auto srcSize = _src.size();
			if(srcSize > _dst.size())
				_dst.resize(srcSize);

			auto* dst = reinterpret_cast<__m128i*>(&_dst[0][0]);
			const auto* src = reinterpret_cast<const __m128i*>(&_src[0][0]);
			const auto count = (srcSize * dsp56k::Audio::TxRegisterCount) >> 2;

			for(uint32_t i = 0; i < count; ++i)
			{
				// sign-extend the incoming 24-bit samples, then add into the full-precision accumulator
				const __m128i s = _mm_srai_epi32(_mm_slli_epi32(_mm_loadu_si128(src + i), 8), 8);
				_mm_storeu_si128(dst + i, _mm_add_epi32(_mm_loadu_si128(dst + i), s));
			}
		}
	};

	// Saturate a full-precision voice/FX sum back to the DSP's signed 24-bit output width. Applied once, after
	// all producers have been summed (see ReduceTxFrameSse). Returns the 24-bit two's-complement value.
	inline dsp56k::TWord clampTo24Bit(const dsp56k::TWord _v)
	{
		auto s = static_cast<int32_t>(_v);
		if(s > 0x7fffff)
			s = 0x7fffff;
		else if(s < -0x800000)
			s = -0x800000;
		return static_cast<dsp56k::TWord>(s) & 0x00ffffff;
	}
}

namespace nova
{
	class Dsp;

	class Hardware
	{
	public:
		Hardware(const std::vector<uint8_t>& _romData = {}, const std::string& _romName = {});
		~Hardware();

		Hardware(Hardware&&) = delete;
		Hardware(const Hardware&) = delete;
		Hardware& operator = (Hardware&&) = delete;
		Hardware& operator = (const Hardware&) = delete;

		bool isValid() const { return m_rom.isValid(); }
		bool isBeingDestroyed() const { return m_destroy; }

		auto& getRom() { return m_rom; }
		auto& getMidi() { return m_mc.getMidi(); }
		auto& getFrontPanel() { return m_mc.getFrontPanel(); }
		auto& getFlash() { return m_mc.getFlash(); }

		void exec();

		void resetDsps();

		void processAudio(uint32_t _frames);

		// Voice DSPs that have no voice to play stand still, see VoiceFeed. On by default
		void setPauseIdleVoiceDsps(const bool _pause) { m_voiceFeed.setPauseIdle(_pause); }

		auto& getAudioInputs() { return m_inputs; }
		auto& getAudioOutputs() { return m_outputs; }

		void onDspBooted(const Dsp& _dsp);
		bool hasBooted() const { return m_bootFinished; }
		void bootFinished();

		uint64_t getTotalFrameCount() const { return m_totalFrameCount.load(std::memory_order_relaxed); }
		// The boot takes longer than any firmware needs that will ever get there. Whatever waits during the boot gives up
		bool hasBootTimedOut() const { return std::chrono::steady_clock::now() > m_bootDeadline; }

		void waitForFrameCountChanged(uint64_t _lastCount);

		// Producer/H8 back-pressure (bound #2). The H8 runs on its own thread and would otherwise fall
		// arbitrarily far behind the audio during offline rendering, dispatching MIDI at a scheduling-
		// dependent frame. notifyMcProgress reports how far the H8 has actually advanced (from Mc::syncToDSPs)
		// and releases the producer stall in processAudio.
		void notifyMcProgress(int64_t _mcFrameCount);

	private:
		void ucThreadFunc();
		void ensureAudioBufferSize(uint32_t _size);
		void waitForDspsDuringBoot();
		void processAudio(const dsp56k::TWord** _inputs, dsp56k::TWord** _outputs, uint32_t _frames);

		Rom m_rom;
		Mc m_mc;

		std::vector<std::unique_ptr<Dsp>> m_dsps;
		std::vector<Dsp*> m_voiceDsps;
		std::vector<Dsp*> m_fxDsps;
		std::vector<Dsp*> m_ioDsps;

		std::unique_ptr<std::thread> m_ucThread;
		bool m_destroy = false;

		uint32_t m_dspResetCount = 0;
		uint32_t m_bootedDspCount;

		// Per DSP of m_dsps, the H8 cycle count at which its audio interface was first seen running during the boot, -1
		// until then. Valid for the DSPs of reset number m_bootDspStartResetCount.
		std::vector<int64_t> m_bootDspStart;
		uint32_t m_bootDspStartResetCount = ~0u;
		bool m_bootFinished = false;
		std::chrono::steady_clock::time_point m_bootDeadline;	// set by the constructor before anything waits for a DSP
		bool m_dspPrioRaisedAfterBoot = false;	// macOS: raise DSP threads from High to RT on the first audio block

		TAudioInputs m_inputs;
		TAudioOutputs m_outputs;

		std::vector<std::array<dsp56k::TWord, 16>> m_ioOutputs0;
		std::vector<std::array<dsp56k::TWord, 16>> m_ioOutputs2;

		// Device-specific IO-DSP output-slot base (left/right channel start slots in the ESSI0 TX0 frame).
		uint32_t m_outSlotBaseLeft = 2;
		uint32_t m_outSlotBaseRight = 10;

		// IO feedback ring buffer — decouples IO output from async callbacks.
		// Host pushes after reading IO output. Two consumers:
		// [0] host (for voice input), [1] voice completion (for FX input)
		using IoFeedbackFrame = std::array<dsp56k::TWord, 16>;
		dsp56k::SharedAudioBuffer<IoFeedbackFrame, 128> m_ioFeedbackBuffer;
		uint32_t m_ioFeedbackHostConsumer = 0;
		uint32_t m_ioFeedbackCallbackConsumer = 0;

		std::atomic<uint64_t> m_totalFrameCount{0};	// 32 bits last for 30 hours only
		std::mutex m_frameCountMutex;
		std::condition_variable m_frameCountChanged;

		// Bound #2 producer throttle: keep the audio thread within g_mcCatchupThreshold frames of the H8.
		std::mutex m_mcCatchupMutex;
		std::condition_variable m_mcCatchupCv;
		int64_t m_mcProcessedFrameCount = 0;	// frame the H8 has actually reached (guarded by m_mcCatchupMutex)

		VoiceFeed m_voiceFeed;

		// Holds every frame VoiceFeed lets the voice DSPs be ahead: with all of them idle it is the audio thread that puts
		// the frames in here, which must not wait, as it takes the output the FX DSPs produce from them
		static constexpr uint32_t FxInputCapacity = 64;
		static_assert(FxInputCapacity > VoiceFeed::MaxLead);
		dsp56k::SharedAudioBuffer<dsp56k::Audio::RxFrame, FxInputCapacity> m_fxInput;
		dsp56k::SharedAudioReducer<dsp56k::Audio::TxFrame, 16, 16, ReduceTxFrameSse> m_fxOutput;

		dsp56k::SharedAudioBuffer<dsp56k::Audio::RxFrame, 16> m_ioInput;
		dsp56k::SharedAudioBuffer<dsp56k::Audio::TxFrame, 16> m_ioOutput;
		uint32_t m_ioInputConsumer = 0;
		uint32_t m_ioOutputConsumer = 0;

		std::vector<uint32_t> m_fxConsumerIds;
		std::vector<uint32_t> m_fxProducerIds;

		void setupVoiceDspCallbacks();
		void setupFxDspCallbacks();
	};
}
