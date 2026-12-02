#pragma once

#include <atomic>

#include "jucePluginEditorLib/pluginProcessor.h"
#include "jucePluginLib/tempoSync.h"

#include "sxxLib/types.h"
#include "sxxLib/patch.h"
#include "sxxLib/rom.h"

namespace sxxJucePlugin
{
	class Processor : public jucePluginEditorLib::Processor
	{
	public:
		Processor(const BusesProperties& _busesProperties,
		          const juce::PropertiesFile::Options& _configOptions,
		          const pluginLib::Processor::Properties& _properties,
		          sxxLib::DeviceType _model);

		sxxLib::DeviceType getModel() const { return m_model; }

		// The ROMs that belong to THIS device, already filtered by model. The editor
		// must display these and not a fresh RomLoader scan, which returns the whole
		// family and made an SDX-330 report the SDE-330's firmware as loaded.
		const std::vector<sxxLib::Rom>& getRoms() const { return m_roms; }

		synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;

	    pluginLib::Controller* createController() override;

		int getNumPrograms() override;
		int getCurrentProgram() override;
		void setCurrentProgram(int _index) override;
		const juce::String getProgramName(int _index) override;

		// Load factory preset _index into the edit buffer, also when it is the current one already, to undo edits
		void loadFactoryProgram(int _index);

		// Load a patch that is not a factory preset into the edit buffer. _romPatch is a raw block of the device's patch
		// length. This and loadFactoryProgram are the only ways to load a patch, so the program number cannot go stale
		void loadCustomPatch(const std::vector<uint8_t>& _romPatch);

		// The number of the factory preset in the edit buffer, from 1, -1 for any other patch. Every patch is loaded
		// through the scratch slot, User Program 100, so the firmware's own display always reads 100
		int getDisplayProgramNumber() const;

		// Whether the patch in the edit buffer was edited since it was loaded. Loading a patch clears it
		bool isProgramModified() const { return m_programModified.load(); }
		void setProgramModified(bool _modified);

		// Message thread. The program number changed, or whether it is modified
		baseLib::Event<> evDisplayProgramChanged;

		const std::vector<sxxLib::Patch>& getPatches() const { return m_patches; }

		// Index into m_patches of the first factory preset that uses _algorithm (0..57),
		// or -1 if none does. Built once at construction. The algorithm dropdown switches
		// algorithm by loading one of these real, valid presets — the firmware's CSP hangs
		// if asked to reprogram from a synthetic/incomplete parameter set, so a full valid
		// program is the only safe way in. 25 of the 58 algorithms have no factory preset.
		int findFirstProgramByAlgorithm(uint8_t _algorithm) const;

		double getTailLengthSeconds() const override;

		// Delay times and modulation rates that follow the host's tempo, picked with the note next to them, the way
		// CandyVerb has it: none of the units has a tempo of its own for them. The D-330's taps that have a note of
		// the unit's own follow its Tempo Source instead
		pluginLib::TempoSync& tempoSync() { return m_tempoSync; }

		// the D-330 note whose presence in the program leaves a time to the unit's own tempo, -1 for none
		static int unitNoteFor(sxxLib::DeviceType _model, uint8_t _parameter);

	protected:
		uint32_t getDefaultLatencyBlocks() override;

		void processBpm(float _bpm) override { m_tempoSync.process(_bpm); }

		// a state or a preset of the host brings its own choices, one without any has free running times
		void setStateInformation(const void* _data, int _size) override
		{
			m_tempoSync.clear();
			jucePluginEditorLib::Processor::setStateInformation(_data, _size);
		}
		// pluginLib::Processor loads a host preset like a state
		void setCurrentProgramStateInformation(const void* _data, int _size) override
		{
			setStateInformation(_data, _size);
		}

		void saveChunkData(baseLib::BinaryStream& _s) override;
		void loadChunkData(baseLib::ChunkReader& _cr) override;

	private:
		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Processor)

		// The program changes on whatever thread the host calls from, evDisplayProgramChanged fires on the message thread
		class ProgramChangeNotifier final : public juce::AsyncUpdater
		{
		public:
			explicit ProgramChangeNotifier(Processor& _processor) : m_processor(_processor) {}
			~ProgramChangeNotifier() override { cancelPendingUpdate(); }
			void handleAsyncUpdate() override { m_processor.evDisplayProgramChanged(); }
		private:
			Processor& m_processor;
		};

		// The edit buffer holds a patch that is not a factory preset
		void setCustomProgram();

		void findRoms();
		std::vector<std::string> findNewFirmwareImages() override;

		const sxxLib::DeviceType m_model;
		// Found again by a reboot while there is none, filled then and never changed again. Read on the message thread,
		// where the host asks for its programs too, and by the patch manager's loader thread once it reloads its factory
		// bank after that
		std::vector<sxxLib::Rom> m_roms;
		std::vector<sxxLib::Patch> m_patches;
		std::vector<int> m_algorithmToProgram;	// algorithm (0..57) -> first m_patches index, or -1
		// The factory preset in the edit buffer, -1 for a patch that is none (the host may ask for it from any thread).
		// Edits keep it: the project restores an edited preset under its number
		std::atomic<int> m_currentProgram{-1};
		std::atomic<bool> m_programModified{false};
		ProgramChangeNotifier m_programChangeNotifier{*this};
		pluginLib::TempoSync m_tempoSync;
	};
}
