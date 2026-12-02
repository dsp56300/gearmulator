#pragma once

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

#include "firmwareHacks.h"
#include "jadetypes.h"
#include "state.h"

#include "synthLib/device.h"

namespace synthLib
{
	template<typename TBoard> class BoardThread;
}

namespace jadeLib
{
	class Jade;

	class Device : public synthLib::Device
	{
	public:
		explicit Device(const synthLib::DeviceCreateParams& _params);
		~Device() override;

		Device(const Device&) = delete;
		Device& operator=(const Device&) = delete;

		float    getSamplerate() const override;
		bool     isValid() const override;
		bool     getState(std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool     setState(const std::vector<uint8_t>& _state, synthLib::StateType _type) override;
		bool     getStateWithPendingMidi(std::vector<uint8_t>& _state, synthLib::StateType _type,
		                                 const std::vector<synthLib::SMidiEvent>& _pendingMidi) override;
		uint32_t getChannelCountIn() override;
		uint32_t getChannelCountOut() override;
		bool     setDspClockPercent(uint32_t _percent) override;
		uint32_t getDspClockPercent() const override;
		uint64_t getDspClockHz() const override;

		uint32_t getInternalLatencyMidiToOutput() const override;
		uint32_t getInternalLatencyInputToOutput() const override;

		// Post-DAC analog output path emulation (LF shelf + reconstruction
		// response). Off by default, live-switchable, no reboot needed.
		void setAnalogEmulation(bool _enabled) const;
		bool getAnalogEmulation() const;

	protected:
		void readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut) override;
		void processAudio(const synthLib::TAudioInputs& _inputs, const synthLib::TAudioOutputs& _outputs, size_t _samples) override;
		bool sendMidi(const synthLib::SMidiEvent& _ev, std::vector<synthLib::SMidiEvent>& _response) override;
		void onTransportDiscontinuity(const synthLib::SMidiEvent& _ev) override;

	private:
		std::unique_ptr<Jade> m_jade;
		std::unique_ptr<synthLib::BoardThread<Jade>> m_thread;

		std::vector<synthLib::SMidiEvent> m_midiIn;
		std::vector<synthLib::SMidiEvent> m_midiOut;

		// The FX plugin (g_deviceFlagAudioInput): stereo input through the effects, no MIDI from outside
		bool m_audioInput = false;
		std::vector<std::pair<int32_t, int32_t>> m_input;

		// The Input knob's step (g_inputGainSteps), from the InputGain frames that pass through: the editor's
		// (sendMidi) and the state blob's (setState). Saved at the end of the blob, the FX plugin only. Atomic: a host
		// may save from another thread than the audio thread
		std::atomic<uint8_t> m_inputGainStep{g_inputGainUnity};
		uint8_t m_appliedInputGainStep = g_inputGainUnity;
		float m_inputGain = 1.0f;	// from m_appliedInputGainStep
		void emitInputGain();
		bool writeState(std::vector<uint8_t>& _state, uint8_t _inputGainStep);

		// Mirror of everything that passes through: setState restores, patch
		// loads (sendMidi), and the board's own publications (readMidiOut) —
		// including the temp patch it emits on a RequestTempPatch frame and
		// after front-panel edits (Jade::emitTempPatch). The device itself
		// never reads board memory; that would race the worker thread.
		State m_state;

		// Play mode, pinned from the SetPlayMode frames that pass through
		// (setState restores, editor mode requests via sendMidi) — the same
		// mirror philosophy as m_state, and like it, valid even while frozen.
		// getState writes it into the blob so a restore boots into the saved
		// mode. Boots at Patch, where the factory reset leaves the firmware.
		// Every mode change goes through a SetPlayMode frame (the editor's
		// mode keys are intercepted in Controller::sendButton), so this never
		// drifts from the board.
		fw::PlayMode m_playMode = fw::PlayMode::Patch;
	};
}
