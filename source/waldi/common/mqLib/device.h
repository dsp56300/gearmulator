#pragma once

#include "microq.h"
#include "mqstate.h"

#include "wLib/wDevice.h"

namespace dsp56k
{
	class EsaiClock;
}

namespace mqLib
{
	class Device : public wLib::Device
	{
	public:
		Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;
		uint32_t getInternalLatencyMidiToOutput() const override;
		uint32_t getInternalLatencyInputToOutput() const override;
		float getSamplerate() const override;
		bool isValid() const override;
		bool getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type, const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		bool canModifyDspClock() const override { return true; }

		MicroQ& getMicroQ() { return m_mq; }

		// When enabled, host transport (MIDI Start/Continue/Stop) is forwarded to the Q so
		// its step sequencer follows the host. Off by default because a free-running host
		// transport would otherwise start the sequencer on load. No effect on the microQ.
		void setSeqTransportSync(const bool _enabled) { m_seqTransportSync = _enabled; }

		// Q only: step sequencer run state, regardless of whether it was started from the UI or host transport
		bool isSeqRunning() const { return m_mq.isSeqRunning(); }

	protected:
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;

		dsp56k::EsxiClock* getDspEsxiClock() const override;

		void receiveMidiBytes(std::vector<uint8_t>& _bytes) override { m_mq.receiveMidi(_bytes); }
		void sendMidiToSynth(const synthLib::SMidiEvent& _ev) override;
		bool stateReceive(wLib::Responses& _responses, const synthLib::SMidiEvent& _ev, wLib::State::Origin _origin) override;

	private:
		void sendLcd(std::vector<synthLib::SMidiEvent>& _dst);
		void sendLcdCgRam(std::vector<synthLib::SMidiEvent>& _dst);
		void sendLeds(std::vector<synthLib::SMidiEvent>& _dst);

		MicroQ						m_mq;
		State						m_state;
		const bool					m_isQ;
		bool						m_seqTransportSync = false;
	};
}
