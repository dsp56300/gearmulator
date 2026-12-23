#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "mqdsp.h"
#include "mqmc.h"
#include "mqtypes.h"
#include "rom.h"

#include "dsp56kEmu/dspthread.h"

#include "dsp56kBase/sharedaudiobuffer.h"
#include "dsp56kBase/sharedaudioreducer.h"

#include "qpic.h"

#include "hardwareLib/sciMidi.h"

#include "wLib/wHardware.h"

namespace mqLib
{
	// the Q's voice DSPs and its FX DSP use 18 of the 32 slots of a TDM frame
	static constexpr uint32_t g_qActiveSlots = 18;

	class Hardware : public wLib::Hardware
	{
	public:
		// _qVoiceExpansion: a Q with the voice expansion board, DSPs D and E
		explicit Hardware(const ROM& _rom, DeviceModel _model = DeviceModel::mQ, bool _qVoiceExpansion = false);
		~Hardware();

		void process();

		MqMc& getUC() { return m_uc; }
		MqDsp& getDSP(uint32_t _index = 0) { return *m_dsps[_index]; }
		uint64_t getUcCycles() const { return m_uc.getCycles(); }

		auto& getAudioInputs() { return m_audioInputs; }
		auto& getAudioOutputs() { return m_audioOutputs; }

		dsp56k::DSPThread& getDspThread(uint32_t _index = 0) { return m_dsps[_index]->thread(); }

		uint32_t getDspCount() const { return static_cast<uint32_t>(m_dsps.size()); }
		bool useMultipleDsps() const { return m_useMultipleDsps; }

		// the Q's voice DSPs D and E are there, 32 voices instead of 16
		bool hasExpansionDsps() const { return m_expansionDsps; }

		// the voice DSP at the head of the chain, which receives the ADC frame: B, or D with the voice expansion
		uint32_t getChainHeadDsp() const { return m_expansionDsps ? 3 : 1; }

		void processAudio(uint32_t _frames, uint32_t _latency = 0);

		void ensureBufferSize(uint32_t _frames);

		void setBootMode(BootMode _mode);

		bool isValid() const { return m_rom.isValid(); }

		bool isBootCompleted() const { return m_bootCompleted; }
		DeviceModel getModel() const { return m_model; }
		void resetMidiCounter();

		void initVoiceExpansion();

		// Called once initVoiceExpansion() has fully handed the ESAI chain to
		// steady state. Gates the Q's UC<->DSP clock sync (see processUcCycle).
		void setVoiceExpansionReady() { m_voiceExpansionReady = true; }

		QPic* getQPic() { return m_qPic.get(); }

		// Start DSP threads (for Q mode — called after boot ROM completes)
		void startDspThreads();

		hwLib::SciMidi& getMidi() override
		{
			return m_midi;
		}

		mc68k::Mc68k& getUc() override
		{
			return m_uc;
		}

	private:
		void setupEsaiListener();
		void hdiProcessUCtoDSPNMIIrq();
		void processUcCycle();
		void setGlobalDefaultParameters();

		const ROM m_rom;
		const DeviceModel m_model;
		const bool m_useMultipleDsps;
		const bool m_expansionDsps;

		bool m_requestNMI = false;
		bool m_allDspsBooted = false;
		bool m_voiceExpansionReady = false;	// gates UC<->DSP sync (set after VE init)

		// Q: what the voice DSPs B and C send to the FX DSP A in one frame, the words A receives in the active slots
		struct QBusFrame
		{
			std::array<dsp56k::Audio::RxSlot, g_qActiveSlots> slots;
			uint32_t slotCount;
		};

		struct QBusReduce
		{
			void operator()(QBusFrame& _dst, const QBusFrame& _src) const
			{
				for (uint32_t s = 0; s < _src.slotCount; ++s)
				{
					for (size_t w = 0; w < _dst.slots[s].size(); ++w)
						_dst.slots[s][w] += _src.slots[s][w];
				}
				_dst.slotCount = std::max(_dst.slotCount, _src.slotCount);
			}
		};

		using QBusCarry = std::array<dsp56k::Audio::RxSlot, g_qActiveSlots>;

		static QBusFrame toQBusFrame(const dsp56k::Audio::TxFrame& _tx, QBusCarry& _carry, uint32_t _delay, uint32_t _mutedSlots);
		void initQBus();

		// Q: the voice DSPs (B, C and with the expansion D, E) render side by side on their own threads, their frames
		// are added up and go to A. At most 8 frames wait for A and one voice DSP runs at most 8 frames ahead of the
		// others, so they stay within 8 frames of A like they did when processAudio moved every frame along, see initQBus
		static constexpr uint32_t QBusCapacity = 8;
		static constexpr uint32_t QMaxVoiceDsps = 4;
		dsp56k::SharedAudioReducer<QBusFrame, QBusCapacity, QMaxVoiceDsps, QBusReduce> m_qBus;
		dsp56k::SharedAudioBuffer<dsp56k::Audio::RxFrame, QBusCapacity, 1> m_qFxInput;
		std::array<uint32_t, QMaxVoiceDsps> m_qBusLanes{};		// per voice DSP, index 0 = B
		uint32_t m_qFxInputConsumer = 0;
		std::array<QBusCarry, QMaxVoiceDsps> m_qTxCarry{};		// each one written by the thread of its voice DSP only
		dsp56k::TWord m_qInputPrevR = 0;	// external input for C, which reads the right side one frame after the left

		MqMc m_uc;
		TAudioInputs m_audioInputs;
		TAudioOutputs m_audioOutputs;
		std::vector<std::unique_ptr<MqDsp>> m_dsps;

		hwLib::SciMidi m_midi;
		std::unique_ptr<QPic> m_qPic;
	};
}
