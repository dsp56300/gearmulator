#pragma once

#include <optional>
#include "jucePluginLib/tempoSync.h"
#include <atomic>

#include "digiSpaceLib/rom.h"
#include "jucePluginEditorLib/pluginProcessor.h"

namespace digiSpaceJucePlugin
{
	class DigiSpaceProcessor : public jucePluginEditorLib::Processor
	{
	public:
		DigiSpaceProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
		synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;
		pluginLib::Controller* createController() override;
		double getTailLengthSeconds() const override { return 10.0; } // echo feedback near self-oscillation at full intensity
		bool getStateForSaving(std::vector<uint8_t>& _state) override;
		void getCurrentProgramStateInformation(juce::MemoryBlock& _data) override;

		int getNumPrograms() override { return int(digiSpaceLib::Rom::FactoryMemoryCount); }
		int getCurrentProgram() override { return m_currentProgram; }
		void setCurrentProgram(int _index) override;
		const juce::String getProgramName(int _index) override;
		void changeProgramName(int, const juce::String&) override {}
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
		// Found again by a reboot while missing, on the message thread, where the reboot reads it
		std::optional<digiSpaceLib::Rom::Found> m_rom;
		std::atomic<int> m_currentProgram{0};

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DigiSpaceProcessor)
	};
}
