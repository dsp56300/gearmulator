#pragma once

#include <string>
#include <vector>

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

#include "baseLib/event.h"

namespace sxxJucePlugin
{
	class Controller;
	class Processor;

	class PatchManager : public jucePluginEditorLib::patchManager::PatchManager
	{
	public:
		explicit PatchManager(Processor& _processor);

		// Inherited via PatchManager
		bool requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, uint64_t _userData) override;
		bool loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t _program) override;
		pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& _sysex,
			const std::string& _defaultPatchName) override;
		pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& _patch,
			const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const override;
		bool parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data,
			const std::string& _filename) override;
		bool activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;
		uint32_t getRomDataVersion() const override;

		// Opens the factory presets in the browser, unless it shows the folder of a selected patch. False while the
		// browser does not list them yet
		bool showFactoryPresets();

	private:
		static pluginLib::patchDB::DataSource factoryPresets();

		// A bank only stays once it loaded: added again when a reboot found the ROM
		void addFactoryPresets();

		// Name of an algorithm as THIS device calls it. Taken from the device's own
		// parameter description, not the SRV-330's table.
		std::string algorithmName(uint8_t _algorithm) const;

		Processor& m_processor;
		Controller& m_controller;

		// Copied once on construction so initializePatch, which the patch DB calls on
		// its loader thread, does not have to reach into the parameter tree.
		std::vector<std::string> m_algorithmNames;

		baseLib::EventListener<uint32_t> m_onFirmwareChanged;
	};
}
