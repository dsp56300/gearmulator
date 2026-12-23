#pragma once

#include <mutex>

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "baseLib/event.h"

#include "novaLib/novarom.h"

namespace novaJucePlugin
{
	class Controller;
	class NovaAudioProcessor;

	class PatchManager : public jucePluginEditorLib::patchManager::PatchManager
	{
	public:
		enum class PatchType
		{
			Invalid,
			Program,		// single program: main (0x00) [+ extended (0x1E)]
			Performance,	// multi: performance main (0x05) + arp (0x1B) + extended (0x20)
			Arrangement		// performance + all 8 part programs
		};

		explicit PatchManager(NovaAudioProcessor& _processor);

		bool requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, uint64_t _userData) override;
		bool loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t _program) override;
		pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName) override;
		pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const override;
		bool activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;
		bool parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename) override;

		PatchType detectPatchType(const pluginLib::patchDB::Data& _sysex) const;

		// Prev / Next: the neighbour of the part's patch in the list it was selected from, or, with nothing selected to
		// step from, the patch next to the one the display shows, in its ROM bank
		bool step(uint32_t _part, int _offset);

		static constexpr uint64_t g_userDataArrangement = 1;

	private:
		bool activateProgram(const pluginLib::patchDB::Data& _sysex, uint32_t _part);
		bool activateArrangement(const pluginLib::patchDB::Data& _compound);

		// Registers the factory banks of _rom, replacing the banks of the ROM that was selected before
		void addRomPatches(const nova::Rom* _rom);

		NovaAudioProcessor& m_processor;
		Controller& m_controller;

		// Factory presets extracted from the ROM flash, indexed by bank (8 program + 4 performance banks). The loader
		// thread reads them, selecting another ROM replaces them.
		std::vector<nova::Rom::PresetBank> m_romBanks;
		std::mutex m_romBanksMutex;
		std::vector<pluginLib::patchDB::DataSource> m_romDataSources;
		baseLib::EventListener<uint32_t> m_onRomChanged;
	};
}
