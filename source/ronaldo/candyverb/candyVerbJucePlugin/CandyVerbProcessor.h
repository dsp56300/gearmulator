#pragma once

#include <atomic>
#include <optional>
#include "jucePluginLib/tempoSync.h"

#include "candyVerbLib/rom.h"
#include "jucePluginEditorLib/pluginProcessor.h"

namespace candyVerbJucePlugin
{
	class CandyVerbProcessor : public jucePluginEditorLib::Processor
	{
	public:
		CandyVerbProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
		synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;
		pluginLib::Controller* createController() override;
		double getTailLengthSeconds() const override { return 100.0; } // reverb time reaches 99 s

		// The host's programs are the factory memories 1-99. Choosing one sets it on the knobs; saving is the
		// host's own preset files, which carry the whole state. The list never depends on the ROM being present:
		// hosts cache it, and the LV2 presets are generated at build time.
		int getNumPrograms() override;
		int getCurrentProgram() override { return m_currentProgram; }
		void setCurrentProgram(int _index) override;
		const juce::String getProgramName(int _index) override;
		void changeProgramName(int, const juce::String&) override {}

		bool getStateForSaving(std::vector<uint8_t>& _state) override;
		void getCurrentProgramStateInformation(juce::MemoryBlock& _data) override;
		void saveChunkData(baseLib::BinaryStream& _s) override;
		void loadChunkData(baseLib::ChunkReader& _cr) override;

		pluginLib::TempoSync& tempoSync() { return m_tempoSync; }

	protected:
		void setStateInformation(const void* _data, int _size) override
		{
			m_tempoSync.clear();
			pluginLib::Processor::setStateInformation(_data, _size);
		}
		void setCurrentProgramStateInformation(const void* _data, int _size) override
		{
			setStateInformation(_data, _size);
		}
		void processBpm(float _bpm) override { m_tempoSync.process(_bpm); }
		// The board renders on the audio thread: an extra block would only delay the output.
		uint32_t getDefaultLatencyBlocks() override { return 0; }

	private:
		std::vector<std::string> findNewFirmwareImages() override;

		pluginLib::TempoSync m_tempoSync;
		// Found again by a reboot while missing, on the message thread, where the reboot reads it. The tempo synced
		// times come from it at construction only: a ROM found later has them once the plugin is loaded again
		std::optional<candyVerbLib::Rom::Found> m_rom;
		// Kept with the state: a VST3 host restores its program parameter after the state and must not find it
		// different, or JUCE loads that program over the restored patch.
		std::atomic<int> m_currentProgram{0};

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CandyVerbProcessor)
	};
}
