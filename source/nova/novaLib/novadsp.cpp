#include "novadsp.h"

#include "novahardware.h"
#include "novatypes.h"
#include "dsp56kDebugger/debugger.h"

#include "dsp56kEmu/dspthread.h"
#include "dsp56kBase/audioworkgroup.h"
#include "dsp56kBase/threadtools.h"

#include <cassert>
#include <thread>

namespace nova
{
	namespace
	{
		const dsp56k::DefaultMemoryValidator g_memoryValidator;

		constexpr uint32_t g_memSizeP      = 0x02000;
		constexpr uint32_t g_memSizeXY     = 0x80000;
		constexpr uint32_t g_extMemAddress = 0x20000;

		constexpr uint32_t getDspHdi08BaseAddress(const uint32_t _dspIndex)
		{
			return g_dsp0Addr + g_dspOffset * _dspIndex;
		}
	}

	Dsp::Dsp(Hardware& _hardware, const DspConfig& _config)
		: m_hardware(_hardware)
		, m_config(_config)
		, m_name(std::string("DSP " ) + _config.name)
		, m_use56303(_config.chip == DspType::Dsp56303)
		, m_hdi08(m_use56303 ? m_periphX56303.getHI08() : m_periphX56362.getHDI08())
		, m_esxiClock(m_use56303 ? static_cast<dsp56k::EsxiClock&>(m_periphX56303.getEssiClock()) : static_cast<dsp56k::EsxiClock&>(m_periphX56362.getEsaiClock()))
		, m_memory(g_memoryValidator, g_memSizeP, g_memSizeXY, g_extMemAddress)
		, m_dsp(m_memory, &getPeriphX(), &m_periphNop)
		, m_boot(m_dsp)
		, m_ucHdi08(*this, getDspHdi08BaseAddress(_config.baseAddressOffset))
	{
		m_ucHdi08.setTxCallback([this](const dsp56k::TWord _word)
		{
			if(m_boot.hdiWriteTX(_word))
				onDspBootFinished();
		});

		m_esxiClock.setExternalClockFrequency(15'000'000);	// UC gets 16 Mhz but DSPs 15 Mhz, probably from the AV9110

		m_esxiClock.setSamplerate(g_samplerate * 8);

		if (m_use56303)
		{
			m_esxiClock.setEsaiDivider(&m_periphX56303.getEssi0(), 0);
			m_esxiClock.setEsaiDivider(&m_periphX56303.getEssi1(), 7);
			runFree(m_periphX56303.getEssi1(), m_essi1Port);
		}
		runFree(getNetAudio(), m_netAudioPort);

		auto config = m_dsp.getJit().getConfig();

		config.dynamicFastInterrupts = true;	// initial PC is at $000000
		config.dynamicPeripheralAddressing = false;
		config.linkJitBlocks = true;
//		config.maxInstructionsPerBlock = 1;
		config.aguSupportBitreverse = false;
		config.aguSupportMultipleWrapModulo = true;

		m_dsp.getJit().setConfig(config);
	}

	Dsp::~Dsp()
	{
		m_thread.reset();
	}

	void Dsp::runFree(dsp56k::Audio& _audio, AudioPort& _port)
	{
		_audio.setReadRxCallback([&_port](uint64_t& _frameIndex, dsp56k::Audio::RxFrame& _frame)
		{
			if(_port.handedOver.load(std::memory_order_acquire))
				return _port.rx(_frameIndex, _frame);
			_frame = {};
			++_frameIndex;

			const auto frames = _port.freeFrames.load(std::memory_order_relaxed) + 1;
			_port.freeFrames.store(frames, std::memory_order_relaxed);

			// A DSP running on its own takes a whole core. Let the others have their turn now and then: the H8
			// only gets as far as the slowest DSP (Hardware::waitForDspsDuringBoot), and with several instances
			// booting at once there are more such threads than cores.
			if(!(frames & 63))
				std::this_thread::yield();
		});

		_audio.setWriteTxCallback([&_port](uint64_t& _frameIndex, const dsp56k::Audio::TxFrame& _frame)
		{
			if(_port.handedOver.load(std::memory_order_acquire))
				return _port.tx(_frameIndex, _frame);
			++_frameIndex;
		});
	}

	void Dsp::handOver(AudioPort& _port, dsp56k::Audio::ReadRxCallback _rx, dsp56k::Audio::WriteTxCallback _tx)
	{
		assert(!_port.handedOver.load() && "an audio interface is handed over once, the DSP thread may be calling its callbacks");
		_port.rx = std::move(_rx);
		_port.tx = std::move(_tx);
		_port.handedOver.store(true, std::memory_order_release);
	}

	void Dsp::setNetAudioCallbacks(dsp56k::Audio::ReadRxCallback _rx, dsp56k::Audio::WriteTxCallback _tx)
	{
		handOver(m_netAudioPort, std::move(_rx), std::move(_tx));
	}

	void Dsp::useEssi1RingBuffers()
	{
		// what an ESSI does with its ring buffers by default
		auto& essi1 = m_periphX56303.getEssi1();

		handOver(m_essi1Port, [&essi1](uint64_t& _frameIndex, dsp56k::Audio::RxFrame& _frame)
		{
			_frame = essi1.getAudioInputs().pop_front();
			++_frameIndex;
		},
		[&essi1](uint64_t& _frameIndex, const dsp56k::Audio::TxFrame& _frame)
		{
			essi1.getAudioOutputs().push_back(_frame);
			++_frameIndex;
		});
	}

	void Dsp::drainEssi1()
	{
		auto& a = m_periphX56303.getEssi1();
		while(!a.getAudioInputs().full())
			a.writeEmptyAudioIn(1);
		while(!a.getAudioOutputs().empty())
			a.getAudioOutputs().pop_front();
	}

	void Dsp::feedEssi1(const dsp56k::TWord* _left, const dsp56k::TWord* _right, const uint32_t _frames)
	{
		auto& a = m_periphX56303.getEssi1();

		// ESSI1 is configured with 2 timeslots (L/R), 32-bit
		a.processAudioInput<dsp56k::TWord>(_frames, 0, [&](const uint32_t _f, dsp56k::Audio::RxFrame& _frame)
		{
			_frame.resize(2);
			_frame[0][0] = _left[_f];
			_frame[1][0] = _right[_f];
		});

		// drain ESSI1 output (we don't use it)
		while(!a.getAudioOutputs().empty())
			a.getAudioOutputs().pop_front();
	}

	void Dsp::prefillEssi1(const uint32_t _frames)
	{
		m_periphX56303.getEssi1().writeEmptyAudioIn(_frames);
	}

	void Dsp::writeHostFlags(const uint8_t _flag0, const uint8_t _flag1)
	{
		m_hostQueue.writeHostFlags(_flag0, _flag1);
		m_hostAccessCount.fetch_add(1, std::memory_order_release);
	}

	uint32_t Dsp::getProgramHash() const
	{
		// FNV-1a over the words
		uint32_t hash = 0x811c9dc5;
		for(uint32_t i = 0; i < m_boot.getLength(); ++i)
			hash = (hash ^ m_memory.get(dsp56k::MemArea_P, m_boot.getInitialPC() + i)) * 0x01000193;
		return hash;
	}

	void Dsp::onDspBootFinished()
	{
		m_hostQueue.addHDI08(getDspHdi08());

		m_ucHdi08.setTxCallback([this](const dsp56k::TWord _word)
		{
			m_hostQueue.writeRX(&_word, 1);
			m_hostAccessCount.fetch_add(1, std::memory_order_release);
		});

		m_ucHdi08.initDspCallbacks();

		// set DSP to busy already now because if the DSP boot is too slow the UC assumes it has finished booting already
		m_hdi08.writeControlRegister(1<<dsp56k::HDI08::HCR_HF3);

#if defined(_DEBUG) && defined(_WIN32)
		// Debug aid only: writes ~130 KB of disassembly per DSP (nine files, every boot) into the process
		// working directory - inside a plugin host that is the DAW's cwd, so keep it out of release builds.
		m_memory.saveAssembly((m_name + "_Pmem.asm").c_str(), m_boot.getInitialPC(), m_boot.getLength(), true, false, &getPeriphX(), &m_periphNop);
#endif

		// Boot-time DSP-thread priority - never Highest here. The boot loop (Hardware::hasBooted) drives the
		// H8 firmware to the idle screen on the boot thread; if the 9 DSP workers run ABOVE it they starve it
		// and the firmware never reaches idle (a permanent wedge on aarch64 Linux, a ~2min "boot" on macOS;
		// Windows only survives because its scheduler anti-starvation-boosts the main thread). So run the
		// workers level with the boot thread: Normal on Linux/Windows. On macOS threads are placed on P/E
		// cores by QoS band, so the workers need High (USER_INITIATED) just to reach the P-cores - Normal
		// (DEFAULT) banishes them to the E-cores where even the initial DSP boot stalls at ~6/9 - and Hardware
		// boosts the boot thread to High too so it shares the P-cores (see novahardware.cpp). The callback
		// below raises the workers to Highest (RT) at steady-state. Setting Highest here and lowering later
		// does NOT work: macOS won't clear the RT time-constraint on the way down, leaving the thread demoted
		// on the E-cores - which is exactly why the boot priority is applied at thread start, not lowered into.
#ifdef __APPLE__
		constexpr auto bootPrio = dsp56k::ThreadPriority::High;
#else
		constexpr auto bootPrio = dsp56k::ThreadPriority::Normal;
#endif

		// Raise to the realtime band once Hardware requests it (raiseThreadPriorityToRealtime, on the first
		// steady-state audio block). We only ever raise from the boot priority, never lower - see bootPrio
		// above for why. Runs on the DSP thread every loop iteration.
		//
		// It goes to the constructor, which installs it before the worker starts. Installed afterwards, it needs
		// the mutex the worker holds while it runs, and a worker can block while holding it: the output DSP
		// empties its audio input ring and waits for more, which only this boot loop delivers - and the boot
		// loop was the thread waiting for the mutex. The plugin hung while it was created, in Logic's plugin
		// validation for example (BUG-10406, BUG-10399).
		const auto raisePriority = [this](const uint32_t)
		{
			// A DSP thread joins the audio workgroup of the host (macOS) only if it starts in the realtime band, which
			// ours does not, see bootPrio. So it joins here once raised: outside the workgroup, Apple Silicon keeps it
			// on the efficiency cores while the host looks idle, and the emulation runs late (BUG-10560). One per
			// thread, so that it leaves the workgroup on its own thread when the thread ends.
			thread_local dsp56k::AudioWorkgroup::Member workgroup;

			const auto stage = m_dspThreadPrioStage.load(std::memory_order_relaxed);
			if(stage == 1)
			{
				dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::Highest);
				m_dspThreadPrioStage.store(2, std::memory_order_relaxed);
			}
			else if(stage == 2)
			{
				workgroup.update();
			}
		};

#if DSP56300_DEBUGGER
		if(m_name.find("U31") != std::string::npos)
			m_thread.reset(new dsp56k::DSPThread(m_dsp, m_name.c_str(),
				std::make_shared<dsp56kDebugger::Debugger>(m_dsp), bootPrio, raisePriority));
		else
#endif
		m_thread.reset(new dsp56k::DSPThread(m_dsp, m_name.c_str(), {}, bootPrio, raisePriority));

		m_thread->setLogToStdout(false);

		m_hardware.onDspBooted(*this);
	}
}
