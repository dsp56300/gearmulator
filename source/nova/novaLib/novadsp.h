#pragma once

#include "novahdi08.h"
#include "novatypes.h"
#include "dsp56kEmu/dsp.h"
#include "dsp56kEmu/hdi08queue.h"
#include "dsp56kEmu/peripherals.h"

#include "dsp56kEmu/dspBootCode.h"

#include <atomic>

namespace nova
{
	class Hardware;

	class Dsp
	{
	public:
		Dsp(Hardware& _hardware, const DspConfig& _config);
		~Dsp();

		Dsp(Dsp&&) = delete;
		Dsp(const Dsp&) = delete;
		Dsp& operator = (Dsp&&) = delete;
		Dsp& operator = (const Dsp&) = delete;

		auto& getUcHdi08() { return m_ucHdi08; }
		auto& getDspHdi08() const { return m_hdi08; }

		// UC->DSP write queue. All post-boot data words and host-flag changes go through this so the UC
		// never blocks waiting for the DSP to drain its RX; it is drained (exec) whenever the DSP makes
		// room (readRxCallback) and whenever the UC writes into it.
		auto& getHostQueue() { return m_hostQueue; }

		void writeHostFlags(uint8_t _flag0, uint8_t _flag1);

		// changes with every word and flag the UC writes, reading an answer takes a write as well
		uint32_t getHostAccessCount() const { return m_hostAccessCount.load(std::memory_order_acquire); }

		const auto& getName() const { return m_name; }

		dsp56k::IPeripherals& getPeriphX()
		{
			if(m_use56303)
				return m_periphX56303;
			return m_periphX56362;
		}

		void drainEssi1();
		void feedEssi1(const dsp56k::TWord* _left, const dsp56k::TWord* _right, uint32_t _frames);
		void prefillEssi1(uint32_t _frames);

		// While the firmware boots, the audio interfaces run on their own: every frame they read is empty and whatever
		// they write is dropped. A DSP must never wait for audio then - the H8 waits inside an HDI08 write until the DSP
		// took the word - and topping up their ring buffers from the boot thread took nearly all of that thread, whose
		// job is to run the H8: most of a boot on macOS went there (BUG-10431). Once booted, Hardware hands each
		// interface over to the audio pipeline, one time.
		void setNetAudioCallbacks(dsp56k::Audio::ReadRxCallback _rx, dsp56k::Audio::WriteTxCallback _tx);
		// The 56303's ESSI1, the codec, goes back to its ring buffers, which feedEssi1 fills
		void useEssi1RingBuffers();
		// How many frames the network audio interface ran on its own so far, 0 while the DSP is not running yet
		uint64_t getBootFrames() const { return m_netAudioPort.freeFrames.load(std::memory_order_relaxed); }

		bool hasBooted() const { return m_boot.finished(); }
		// Raise the DSP worker thread from its boot-time priority (Normal on Linux/Windows, High on macOS -
		// never Highest during boot; see onDspBootFinished) to the realtime band once steady-state audio
		// starts. Called from Hardware::processAudio on the first block.
		void raiseThreadPriorityToRealtime() { m_dspThreadPrioStage.store(1, std::memory_order_relaxed); }

		bool is56303() const { return m_use56303; }

		const auto& getConfig() const { return m_config; }
		auto& getHardware() const { return m_hardware; }

		dsp56k::Audio& getNetAudio()
		{
			if(m_use56303)
				return m_periphX56303.getEssi0();
			return m_periphX56362.getEsai();
		}

		auto& getMemory() { return m_memory; }

		// identifies the program the DSP has booted
		uint32_t getProgramHash() const;

	private:
		// The callbacks of an audio interface once it is handed over. The DSP thread calls the interface's callback all
		// the time, so it is installed before the thread exists and never replaced: it runs free until the ones here
		// are published, with one atomic store, and they are never touched again after that.
		struct AudioPort
		{
			dsp56k::Audio::ReadRxCallback rx;
			dsp56k::Audio::WriteTxCallback tx;
			std::atomic<bool> handedOver{false};
			std::atomic<uint64_t> freeFrames{0};	// frames it ran on its own, the DSP's clock during the boot
		};

		void onDspBootFinished();
		static void runFree(dsp56k::Audio& _audio, AudioPort& _port);
		static void handOver(AudioPort& _port, dsp56k::Audio::ReadRxCallback _rx, dsp56k::Audio::WriteTxCallback _tx);

		Hardware& m_hardware;
		const DspConfig m_config;
		const std::string m_name;
		bool m_use56303;

		AudioPort m_netAudioPort;
		AudioPort m_essi1Port;

		dsp56k::PeripheralsNop m_periphNop;
		dsp56k::Peripherals56362 m_periphX56362;
		dsp56k::Peripherals56303 m_periphX56303;
		dsp56k::HDI08& m_hdi08;
		dsp56k::EsxiClock& m_esxiClock;
		dsp56k::Memory m_memory;
		dsp56k::DSP m_dsp;

		std::unique_ptr<dsp56k::DSPThread> m_thread;

		dsp56k::DspBoot m_boot;
		Hdi08 m_ucHdi08;
		dsp56k::HDI08Queue m_hostQueue;
		std::atomic<uint32_t> m_hostAccessCount{0};

		// DSP-thread realtime-raise handshake: 0 = still at boot priority (set at thread start, see
		// onDspBootFinished), 1 = Hardware requested the raise to RT Highest, 2 = raised. The DSPThread
		// callback (on the DSP thread) performs the raise; Hardware requests it on the first audio block.
		std::atomic<int> m_dspThreadPrioStage{0};
	};
}
