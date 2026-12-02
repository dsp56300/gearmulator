#pragma once

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "baseLib/event.h"

namespace ol3sJucePlugin
{
	class Ol3sController;
	class Ol3sProcessor;

	class Ol3sPatchManager final : public jucePluginEditorLib::patchManager::PatchManager
	{
	public:
		explicit Ol3sPatchManager(Ol3sProcessor& _processor);

		bool requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, uint64_t _userData) override;
		bool loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t _program) override;
		pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& _sysex,
			const std::string& _defaultPatchName) override;
		pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& _patch,
			const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const override;
		bool activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;

	private:
		// the factory presets of the controller, once there are any: a reboot finds a ROM that was copied into the
		// roms folder after the plugin was loaded
		void addFactoryBanks();

		Ol3sController& m_controller;
		baseLib::EventListener<uint32_t> m_onFirmwareChanged;
	};
}
