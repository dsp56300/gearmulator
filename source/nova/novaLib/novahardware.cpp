#include "novahardware.h"

#include <algorithm>
#include <chrono>
#include <limits>

#include "novaromloader.h"

#include "novadsp.h"
#include "novasyncutil.h"
#include "novatypes.h"

#include "dsp56kBase/audioworkgroup.h"
#include "dsp56kBase/threadtools.h"

#include "synthLib/deviceException.h"
#include "synthLib/wavWriter.h"

namespace nova
{
	namespace
	{
		// Bound #2: the maximum number of frames the audio producer may run ahead of the H8 before it
		// stalls in processAudio. 16 mirrors mq/xt's g_syncHaltDspEsaiThreshold and stays well within
		// nova's ~96-frame pipeline latency, so throttling never starves the output.
		constexpr int64_t g_mcCatchupThreshold = 16;

		// The audio pipeline is primed with this many frames before the first processAudio (6 buffering
		// points x 16: voiceIn + voiceReducer + fxIn + fxReducer + ioIn + ioOut). processAudio also splits
		// each host block into chunks of at most this size, so the output pop is always covered by primed
		// frames and never blocks. On a block larger than the prefill an unchunked pop would block the
		// feeder thread mid-block with nobody left to feed the chain, deadlocking it under slow-build timing.
		constexpr uint32_t g_prefillFrames = 96;

		// processAudio hands the chain at most this many frames at a time
		constexpr uint32_t g_chunkFrames = 8;

		Rom initRom(const std::vector<uint8_t>& _romData, const std::string& _romName)
		{
			if (_romData.empty())
				return RomLoader::findRom();
			auto data = _romData;
			Rom rom(std::move(data), _romName);
			if (rom.isValid())
				return rom;
			return RomLoader::findRom();
		}

		// Sn2 and Nova2 share the same memory map and differ only in their DSP configuration
		// (Nova II: 1 IO + 3 voice + 2 FX = 6 DSPs; SN2: 1 IO + 6 voice + 2 FX = 9). Pick the list
		// at runtime from the loaded ROM so a single build can boot either device variant.
		const std::initializer_list<DspConfig>& dspConfigsForDevice(const DeviceType _type)
		{
			switch(_type)
			{
			case DeviceType::Nova2:	return DeviceProps<DeviceType::Nova2>::DspConfigs;
			default:				return DeviceProps<DeviceType::Sn2>::DspConfigs;
			}
		}

		// The IO DSP packs the stereo DAC channels into its ESSI0 TX0 frame after a few leading unused slots;
		// the number of leading slots is set by the IO DSP firmware and differs per device. Left channels start
		// at 'left', the matching right channels 8 slots later at 'right'. Verified empirically by playing a
		// main-output (1/2) patch and observing which TX0 slot carries the signal: SN2 -> 2/10, Nova II -> 3/11
		// (the Nova II leaves one extra leading slot, so its main output sits one slot later). Only the main
		// pair is empirically confirmed for the Nova II; the higher pairs follow the same +1 bank layout.
		struct OutputSlotBase { uint32_t left; uint32_t right; };
		OutputSlotBase outputSlotBase(const DeviceType _type)
		{
			switch(_type)
			{
			case DeviceType::Nova2:	return {3, 11};
			default:				return {2, 10};
			}
		}
	}

	Hardware::Hardware(const std::vector<uint8_t>& _romData, const std::string& _romName)
	: m_rom(initRom(_romData, _romName))
	, m_mc(*this)
	{
		if (!m_rom.isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "Firmware not found");

		// Pick the device-specific IO-DSP output slot layout once (avoids re-deriving it in the audio path).
		const auto slotBase = outputSlotBase(m_rom.getDeviceType());
		m_outSlotBaseLeft = slotBase.left;
		m_outSlotBaseRight = slotBase.right;

		// Pre-size the host audio IO buffers up front. If the boot loop below bails on its timeout the
		// Hardware is left half-initialised but the host can still call processAudio; with size-0 buffers
		// that faults (OOB in Device::processAudio). Sizing here guarantees valid buffers on every path.
		ensureAudioBufferSize(32768);

		// First reset at early boot only starts the first DSP
		// Second reset starts all DSPs
		// Debug builds emulate the DSPs far more slowly, so a legitimate boot takes much longer than a
		// Release boot (~10-15s); give Debug a correspondingly larger safety-net window before bailing.
		// The Release window is far above a normal boot on purpose: a ROM whose flash does not yet hold a
		// current OS (an OS-only image, e.g. while novaRomBuild builds a ROM from scratch) makes the firmware
		// copy the whole OS into flash before it even reaches its idle screen, which takes about a minute.
#ifdef NDEBUG
		constexpr auto bootTimeout = std::chrono::seconds(180);
#else
		constexpr auto bootTimeout = std::chrono::seconds(600);
#endif
		// The boot loop drives the H8 firmware to the idle screen on THIS thread while the 9 DSP worker
		// threads run concurrently. On Apple Silicon threads are placed on P/E cores by QoS band: the DSP
		// workers run at High (USER_INITIATED) to reach the P-cores, so a Normal-QoS boot thread is parked
		// on the E-cores while they saturate the P-cores and the H8 starves - the firmware never reaches
		// idle (~2min "boot"). Join their band for the duration of the boot, then restore. No-op off macOS:
		// Linux/Windows have no P/E split and the workers run Normal there (see Dsp::onDspBootFinished).
		const auto savedBootThreadPrio = dsp56k::ThreadTools::getCurrentThreadPriorityRaw();
#ifdef __APPLE__
		dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::High);
#endif
		m_bootDeadline = std::chrono::steady_clock::now() + bootTimeout;
		bool bootTimedOut = false;
		for(uint32_t i = 1; !hasBooted(); ++i)
		{
			exec();

			if((i & 0xf) == 0)
				waitForDspsDuringBoot();

			// Safety net: a mismatched DSP configuration (e.g. the wrong device variant for this ROM)
			// can leave the firmware spinning forever without ever reaching the idle screen. Bail out
			// instead of hanging the caller; hasBooted() stays false and the half-initialised object is
			// safe to destroy (no uc thread / pipeline was set up yet). The clock is read now and then only,
			// reading it costs about as much as an H8 instruction.
			if((i & 0xfff) == 0 && hasBootTimedOut())
			{
				LOG("BOOT TIMEOUT: device did not reach idle screen in time");
				bootTimedOut = true;
				break;
			}
		}

		dsp56k::ThreadTools::setCurrentThreadPriorityRaw(savedBootThreadPrio);

		if(bootTimedOut)
			return;

		m_ioFeedbackHostConsumer = m_ioFeedbackBuffer.addConsumer();
		m_ioFeedbackCallbackConsumer = m_ioFeedbackBuffer.addConsumer();

		setupVoiceDspCallbacks();
		setupFxDspCallbacks();

		// IO DSP: small input + output buffers create backpressure.
		// When IO output fills → IO blocks → IO stops consuming input →
		// IO input fills → FX completion blocks → voice blocks.
		// Each stage holds ~16 frames, ready to run when processAudio reads.
		m_ioInputConsumer = m_ioInput.addConsumer();
		m_ioOutputConsumer = m_ioOutput.addConsumer();
		for(auto* dsp : m_ioDsps)
		{
			dsp->setNetAudioCallbacks([this](uint64_t& _frameIndex, dsp56k::Audio::RxFrame& _frame)
			{
				_frame = m_ioInput.pop(m_ioInputConsumer);
				++_frameIndex;
			},
			[this](uint64_t& _frameIndex, const dsp56k::Audio::TxFrame& _frame)
			{
				m_ioOutput.push(_frame);
				++_frameIndex;
			});
			dsp->useEssi1RingBuffers();
		}

		// Prefill the pipeline so all stages have data ready on the first processAudio (see g_prefillFrames).
		constexpr uint32_t prefillFrames = g_prefillFrames;

		for (auto* dsp : m_ioDsps)
			dsp->prefillEssi1(prefillFrames);

		// One chunk more for the IO feedback: processAudio pushes a chunk's feedback only once it has read that chunk's
		// IO output, while the voice DSPs need their feedback for the chunk before they can produce it
		for (uint32_t i = 0; i < prefillFrames + g_chunkFrames; ++i)
			m_ioFeedbackBuffer.push({});

		for (uint32_t i = 0; i < prefillFrames; ++i)
			m_voiceInput.push({});

		m_ucThread.reset(new std::thread([this]
		{
			ucThreadFunc();
		}));
	}

	Hardware::~Hardware()
	{
		m_destroy = true;
		notifyAll(m_frameCountMutex, m_frameCountChanged);
		notifyAll(m_mcCatchupMutex, m_mcCatchupCv);	// release the bound #2 producer throttle
		m_voiceInput.terminate();
		m_voiceOutput.terminate();
		m_fxInput.terminate();
		m_fxOutput.terminate();
		m_ioFeedbackBuffer.terminate();
		m_ioInput.terminate();
		m_ioOutput.terminate();

		// Terminate IO DSP ring buffers so callback chain threads stuck
		// pushing to IO ESSI0 can unblock
		for(auto* dsp : m_ioDsps)
			dsp->getNetAudio().terminate();

		if(m_ucThread)
		{
			m_ucThread->join();
			m_ucThread.reset();
		}

		m_dsps.clear();
	}

	void Hardware::exec()
	{
		m_mc.exec();

		static volatile bool g_dumpEsai = false;

		if(g_dumpEsai)
		{
			g_dumpEsai = false;

			for (const auto& dspPtr : m_dsps)
			{
				auto& dsp = *dspPtr;

				if(!dsp.hasBooted())
					continue;

				if(auto* p = dynamic_cast<dsp56k::Peripherals56362*>(&dsp.getPeriphX()))
				{
					auto& esai = p->getEsai();

					LOG('[' << dsp.getName() << "] TCCR: " << esai.getTccrAsString());
					LOG('[' << dsp.getName() << "] RCCR: " << esai.getRccrAsString());
					LOG('[' << dsp.getName() << "] TCR:  " << esai.getTcrAsString());
					LOG('[' << dsp.getName() << "] RCR:  " << esai.getRcrAsString());
				}
				else if(auto* p1 = dynamic_cast<dsp56k::Peripherals56303*>(&dsp.getPeriphX()))
				{
					auto& essi0 = p1->getEssi0();
					auto& essi1 = p1->getEssi1();

					LOG('[' << dsp.getName() << "] ESSI0 CRA: " << essi0.getCraAsString());
					LOG('[' << dsp.getName() << "] ESSI1 CRA: " << essi1.getCraAsString());
					LOG('[' << dsp.getName() << "] ESSI0 CRB: " << essi0.getCrbAsString());
					LOG('[' << dsp.getName() << "] ESSI1 CRB: " << essi1.getCrbAsString());
				}
			}
		}
	}

	void Hardware::waitForDspsDuringBoot()
	{
		// During the boot the H8 runs no further ahead of the DSPs than on the hardware: every frame a DSP's audio
		// interface runs grants it the H8 cycles of one frame, as the audio does once booted (Mc::syncToDSPs), counted
		// from when the DSP was first seen running, and the DSP furthest behind decides. The firmware's waits for a DSP
		// are counted in H8 cycles: racing ahead of a DSP thread the OS had let wait for its turn, it gave up on a DSP
		// that was there and then waited forever for one of the expansion board (BUG-10431).
		constexpr int64_t cyclesPerFrame = 16'000'000 / g_samplerate;
		constexpr int64_t lead = 16 * cyclesPerFrame;

		if(m_bootDspStartResetCount != m_dspResetCount)
		{
			m_bootDspStart.assign(m_dsps.size(), -1);
			m_bootDspStartResetCount = m_dspResetCount;
		}

		while(!m_destroy)
		{
			const auto h8 = static_cast<int64_t>(m_mc.getCycles());
			auto allowed = std::numeric_limits<int64_t>::max();

			for(size_t i = 0; i < m_dsps.size(); ++i)
			{
				const auto frames = static_cast<int64_t>(m_dsps[i]->getBootFrames());
				if(!frames)
					continue;
				if(m_bootDspStart[i] < 0)
					m_bootDspStart[i] = h8;
				allowed = std::min(allowed, m_bootDspStart[i] + frames * cyclesPerFrame + lead);
			}

			// a DSP that stopped would hold the H8 for good
			if(h8 < allowed || hasBootTimedOut())
				return;

			std::this_thread::yield();
		}
	}

	void Hardware::resetDsps()
	{
		// the H8 reaches the DSPs through the bus, which must not keep the old ones
		auto& dspBus = m_mc.getDspBus();
		dspBus.clear();

		m_dsps.clear();
		m_voiceDsps.clear();
		m_fxDsps.clear();
		m_ioDsps.clear();

		m_bootedDspCount = 0;

		for (const auto& config : dspConfigsForDevice(m_rom.getDeviceType()))
		{
			if constexpr (!g_useExpansion)
			{
				if(config.expansion)
					continue;
			}

			m_dsps.emplace_back(std::make_unique<Dsp>(*this, config));

			dspBus.setHdi08(config.baseAddressOffset, &m_dsps.back()->getUcHdi08());

			auto* dsp = m_dsps.back().get();

			switch (dsp->getConfig().usage)
			{
			case DspUsage::Invalid:	break;
			case DspUsage::Io:		m_ioDsps.push_back(dsp);		break;
			case DspUsage::Voice:	
				m_voiceDsps.push_back(dsp);
				break;
			case DspUsage::Fx:		m_fxDsps.push_back(dsp);		break;
			}
		}

		++m_dspResetCount;
	}

	void Hardware::processAudio(uint32_t _frames)
	{
		ensureAudioBufferSize(_frames);

		for (auto& output : m_outputs)
			std::fill(output.begin(), output.end(), 0);

		dsp56k::TWord* outputs[8]
		{
			m_outputs[0].data(),
			m_outputs[1].data(),
			m_outputs[2].data(),
			m_outputs[3].data(),
			m_outputs[4].data(),
			m_outputs[5].data(),
			m_outputs[6].data(),
			m_outputs[7].data()
		};

		const dsp56k::TWord* inputs[2]
		{
			m_inputs[0].data(),
			m_inputs[1].data()
		};

		while(_frames)
		{
			const auto size = std::min(_frames, g_chunkFrames);
			_frames -= size;

			processAudio(inputs, outputs, size);

			m_totalFrameCount += size;
			notifyOne(m_frameCountMutex, m_frameCountChanged);

			// Bound #2: keep the audio producer within g_mcCatchupThreshold frames of the H8 so MIDI note
			// dispatch tracks the audio position instead of the H8 (on its own thread) lagging by a
			// scheduling-dependent amount during offline / CPU-bound rendering. The H8 no longer blocks on a
			// DSP (the HDI08 queue is non-blocking), so this only ever waits on the H8's own progress, which
			// notifyMcProgress signals.
			{
				std::unique_lock lock(m_mcCatchupMutex);
				m_mcCatchupCv.wait(lock, [this]
				{
					return m_destroy
						|| static_cast<int64_t>(m_totalFrameCount.load(std::memory_order_relaxed)) - m_mcProcessedFrameCount <= g_mcCatchupThreshold;
				});
			}

			for (auto& o : outputs)
				o += size;
			for (auto& i : inputs)
				i += size;
		}
	}

	void Hardware::processAudio(const dsp56k::TWord** _inputs, dsp56k::TWord** _outputs, const uint32_t _frames)
	{
		// First steady-state audio block: raise the DSP threads from boot-time QoS (High) to the realtime
		// band now that ring-buffer pacing exists (see Dsp::onDspBootFinished for why boot runs non-RT).
		if(!m_dspPrioRaisedAfterBoot)
		{
			m_dspPrioRaisedAfterBoot = true;
			for(const auto& dsp : m_dsps)
				dsp->raiseThreadPriorityToRealtime();
		}

		// Process the block in chunks no larger than the pipeline prefill. The output pop below drains the
		// primed frames and then has to wait for the chain to produce more — but the feeder is this same
		// thread, so on a block larger than the prefill it would fill the inter-stage buffers past capacity
		// and then block inside the pop mid-block with nobody left to feed the chain, deadlocking the
		// producer/consumer chain under slow (Debug) timing. Chunking to <= g_prefillFrames keeps every
		// stage's in-flight data within the primed occupancy, so no buffer overflows and no pop blocks.
		for(uint32_t base = 0; base < _frames; base += g_prefillFrames)
		{
			const uint32_t n = (_frames - base < g_prefillFrames) ? (_frames - base) : g_prefillFrames;

			// Feed IO DSP ESSI1 with host audio input (codec path)
			for (auto* dsp : m_ioDsps)
				dsp->feedEssi1(_inputs[0] + base, _inputs[1] + base, n);

			// Push voice input — triggers the full callback chain
			for(uint32_t f = 0; f < n; ++f)
			{
				const auto ioFb = m_ioFeedbackBuffer.pop(m_ioFeedbackHostConsumer);
				dsp56k::Audio::RxFrame frame{};
				frame.resize(16);
				for(uint32_t s = 0; s < 16; ++s)
					frame[s][1] = ioFb[s];
				m_voiceInput.push(frame);
			}

			// Read IO output — covered by primed frames (chunk <= g_prefillFrames), so it never blocks. What the IO
			// DSP sends to the voice and FX DSPs (the audio inputs among it) goes into the feedback ring right away,
			// every frame in order. Pushing a chunk's worth from the previous chunk's output instead dropped or
			// repeated frames whenever two chunks differed in size, which the host's block sizes make them do -
			// audible as crackling on the audio inputs and the vocoder (BUG-10433).
			for(uint32_t f = 0; f < n; ++f)
			{
				const auto frame = m_ioOutput.pop(m_ioOutputConsumer);
				auto& out0 = m_ioOutputs0[base + f];
				auto& out2 = m_ioOutputs2[base + f];
				IoFeedbackFrame feedback;

				for(uint32_t s = 0; s < frame.size(); ++s)
				{
					out0[s] = frame[s][0];
					feedback[s] = frame[s][1];
					out2[s] = frame[s][2];
				}
				m_ioFeedbackBuffer.push(feedback);
			}
		}

		// Extract the 4 stereo output pairs (8 channels) from the IO DSP's ESSI0 TX0 frame: four left channels
		// at consecutive slots from m_outSlotBaseLeft, four right channels from m_outSlotBaseRight (8 slots
		// later) — two 8-slot DAC banks with a device-specific number of leading unused slots (see
		// outputSlotBase: SN2 2/10, Nova II 3/11). Output pair p = slots (baseL+p) and (baseR+p).
		for(uint32_t p = 0; p < 4; ++p)
		{
			for(uint32_t f = 0; f < _frames; ++f)
			{
				_outputs[2 * p    ][f] = m_ioOutputs0[f][m_outSlotBaseLeft + p];	// left
				_outputs[2 * p + 1][f] = m_ioOutputs0[f][m_outSlotBaseRight + p];	// right
			}
		}
	}

	void Hardware::waitForFrameCountChanged(const uint64_t _lastCount)
	{
		std::unique_lock lock(m_frameCountMutex);
		m_frameCountChanged.wait(lock, [this, _lastCount]
		{
			return m_totalFrameCount.load(std::memory_order_relaxed) != _lastCount || m_destroy;
		});
	}

	void Hardware::notifyMcProgress(const int64_t _mcFrameCount)
	{
		{
			std::lock_guard lock(m_mcCatchupMutex);
			m_mcProcessedFrameCount = _mcFrameCount;
		}
		m_mcCatchupCv.notify_one();
	}

	void Hardware::setupVoiceDspCallbacks()
	{
		m_voiceConsumerIds.reserve(m_voiceDsps.size());
		m_voiceProducerIds.reserve(m_voiceDsps.size());

		// Set the reducer completion callback BEFORE any per-DSP write callback (which calls addFrame), so a
		// DSP thread that is already running can never invoke an unset std::function. Voice reducer
		// completion: pop IO feedback from the ring buffer and combine with the voice sum to build FX input.
		m_voiceOutput.setCompletionCallback([this](const uint64_t, const dsp56k::Audio::TxFrame& _voiceSum)
		{
			if(m_destroy)
				return;
			const auto ioFb = m_ioFeedbackBuffer.pop(m_ioFeedbackCallbackConsumer);

			dsp56k::Audio::RxFrame fxFrame{};
			fxFrame.resize(16);

			for(uint32_t s = 0; s < 16; ++s)
			{
				fxFrame[s][1] = ioFb[s];
				fxFrame[s][2] = clampTo24Bit(_voiceSum[s][0]);
			}

			m_fxInput.push(fxFrame);
		});

		// Register ALL producers/consumers before installing ANY callback. The DSP threads are already
		// free-running, so a TX callback starts calling addFrame the moment it is installed - if later
		// iterations were still registering producers, the completion count would change under running
		// producers and the reducer accounting breaks (see SharedAudioReducer::addProducer).
		for(size_t i = 0; i < m_voiceDsps.size(); ++i)
		{
			m_voiceConsumerIds.push_back(m_voiceInput.addConsumer());
			m_voiceProducerIds.push_back(m_voiceOutput.addProducer());
		}

		for(size_t i = 0; i < m_voiceDsps.size(); ++i)
		{
			auto* dsp = m_voiceDsps[i];
			const auto consumerId = m_voiceConsumerIds[i];
			const auto producerId = m_voiceProducerIds[i];

			dsp->setNetAudioCallbacks([this, consumerId](uint64_t&, dsp56k::Audio::RxFrame& _frame)
			{
				_frame = m_voiceInput.pop(consumerId);
			},
			[this, producerId](uint64_t&, const dsp56k::Audio::TxFrame& _frame)
			{
				m_voiceOutput.addFrame(producerId, _frame);
			});
		}
	}

	void Hardware::setupFxDspCallbacks()
	{
		m_fxConsumerIds.reserve(m_fxDsps.size());
		m_fxProducerIds.reserve(m_fxDsps.size());

		// Set the reducer completion callback BEFORE any per-DSP write callback (see setupVoiceDspCallbacks).
		// FX reducer completion: push the summed FX output to the IO input buffer (the small buffer creates
		// backpressure when the IO output is full).
		m_fxOutput.setCompletionCallback([this](const uint64_t, const dsp56k::Audio::TxFrame& _fxSum)
		{
			if(m_destroy)
				return;
			dsp56k::Audio::RxFrame frame{};
			frame.resize(16);
			for(uint32_t s = 0; s < 16; ++s)
				frame[s][0] = clampTo24Bit(_fxSum[s][0]);
			m_ioInput.push(frame);
		});

		// Two passes for the same reason as setupVoiceDspCallbacks: every producer must exist before the
		// first TX callback goes live.
		for(size_t i = 0; i < m_fxDsps.size(); ++i)
		{
			m_fxConsumerIds.push_back(m_fxInput.addConsumer());
			m_fxProducerIds.push_back(m_fxOutput.addProducer());
		}

		for(size_t i = 0; i < m_fxDsps.size(); ++i)
		{
			auto* dsp = m_fxDsps[i];
			const auto consumerId = m_fxConsumerIds[i];
			const auto producerId = m_fxProducerIds[i];

			dsp->setNetAudioCallbacks([this, consumerId](uint64_t& _frameIndex, dsp56k::Audio::RxFrame& _frame)
			{
				_frame = m_fxInput.pop(consumerId);
				++_frameIndex;
			},
			[this, producerId](uint64_t& _frameIndex, const dsp56k::Audio::TxFrame& _frame)
			{
				m_fxOutput.addFrame(producerId, _frame);
				++_frameIndex;
			});
		}
	}

	void Hardware::onDspBooted(const Dsp& _dsp)
	{
		++m_bootedDspCount;
	}

	void Hardware::bootFinished()
	{
		m_bootFinished = true;
	}

	void Hardware::ucThreadFunc()
	{
		dsp56k::ThreadTools::setCurrentThreadName("H8/3003");
		dsp56k::ThreadTools::setCurrentThreadPriority(dsp56k::ThreadPriority::Highest);

		// The audio waits for the H8 (bound #2), so it belongs to the audio workgroup of the host (macOS) as much as
		// the DSPs do. Outside of it, Apple Silicon keeps it on the efficiency cores while the host looks idle (BUG-10560)
		dsp56k::AudioWorkgroup::Member workgroup;

		while(!m_destroy)
		{
			workgroup.update();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
			m_mc.exec();
		}

		// Do not reset m_destroy here: it is set true only in ~Hardware, and every teardown wait relies on it
		// staying true (bound-#2 m_mcCatchupCv, waitForFrameCountChanged, the HF3 boot spin in Hdi08, and
		// nova::Mc::syncToDSPs). Un-setting it re-arms those waits mid-destruction and deadlocks the thread
		// join / DSP teardown - the C++ MC path hits it because cppFxInit is still streaming HDI into shutdown.
	}

	void Hardware::ensureAudioBufferSize(const uint32_t _size)
	{
		if(m_outputs.front().size() >= _size)
			return;

		for (auto& input : m_inputs)
			input.resize(_size, 0);

		for (auto& output : m_outputs)
			output.resize(_size, 0);

		m_ioOutputs0.resize(_size);
		m_ioOutputs2.resize(_size);
	}
}
