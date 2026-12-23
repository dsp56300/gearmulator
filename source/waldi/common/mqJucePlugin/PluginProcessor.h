#pragma once

#include "jucePluginEditorLib/pluginProcessor.h"

#include "mqLib/mqtypes.h"

#include <mutex>
#include <string>

namespace baseLib { class BinaryStream; class ChunkReader; }

namespace mqJucePlugin
{
	// Shared processor for both editions of the synth. The concrete model is fixed by
	// the wrapper plugin (Vavra = microQ, Goldfinger = Q); this base holds everything
	// the two editions have in common.
	class AudioPluginAudioProcessor  : public jucePluginEditorLib::Processor
	{
	public:
	    AudioPluginAudioProcessor(const BusesProperties& _busesProperties, const juce::PropertiesFile::Options& _configOptions, const pluginLib::Processor::Properties& _properties, mqLib::DeviceModel _baseModel);

	    synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;

	    pluginLib::Controller* createController() override;

		// Q step sequencer: follow the host transport (start/stop with the DAW). Persisted in
		// the project state. Off by default (see mqLib::Device::setSeqTransportSync).
		bool isSeqTransportSyncEnabled() const { return m_seqTransportSync; }
		void setSeqTransportSync(bool _enabled);

		// Q only: step sequencer run state, set from the UI Start/Stop button or from host transport sync
		bool isSeqRunning();

		// Q step sequencer note learn: arm a step note parameter to be set from the next MIDI note that
		// is played. The note arrives on the midi/audio thread, it is only latched here; the editor picks
		// it up from its message thread timer and writes the parameter (see consumeLearnedNote).
		void startNoteLearn(const std::string& _paramName);
		void cancelNoteLearn();
		bool consumeLearnedNote(std::string& _paramName, uint8_t& _note);

		void addMidiEvent(const synthLib::SMidiEvent& _ev) override;

		// The concrete model. The Q is always the Q; the microQ upgrades to VE while its toggle is on.
		mqLib::DeviceModel getModel() const;

	protected:
		void saveChunkData(baseLib::BinaryStream& s) override;
		void loadChunkData(baseLib::ChunkReader& _cr) override;

	private:
		void applySeqTransportSyncToDevice();

		const mqLib::DeviceModel m_baseModel;
		bool m_seqTransportSync = false;

		std::mutex m_noteLearnMutex;
		std::string m_noteLearnParam;		// armed parameter, empty if not armed
		std::string m_noteLearnResult;		// parameter that captured a note, pending pickup by the editor
		uint8_t m_noteLearnNote = 0;
		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioPluginAudioProcessor)
	};
}
