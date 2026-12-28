#pragma once

#include "wJucePlugin/wPatchManager.h"

namespace jucePluginEditorLib
{
	class Processor;
}

namespace mqJucePlugin
{
	class Controller;

	class PatchManager : public wJucePlugin::PatchManager
	{
	public:
		// userData for save operations: what the saved patch contains, g_userDataArrangement for an Arrangement
		static constexpr uint64_t SaveTypeSingle = 0;
		static constexpr uint64_t SaveTypePattern = 1;

		explicit PatchManager(jucePluginEditorLib::Processor& _processor);

		// PatchManager overrides
		bool requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, uint64_t _userData) override;
		pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName) override;
		pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const override;
		bool activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;
		bool parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename) override;

		void addPatchMenuEntries(juceRmlUi::Menu& _menu, const pluginLib::patchDB::PatchPtr& _patch) override;

	protected:
		bool createProgramChangeEvents(std::vector<synthLib::SMidiEvent>& _events, const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::patchDB::Data& _data, uint32_t _part) const override;
		void onProgramChangeLoaded(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;

		DumpType getDumpType(const pluginLib::patchDB::Data& _dump) const override;
		// the Xphorm target of a Q sound
		bool isAttachedToSound(const pluginLib::patchDB::Data& _dump) const override;
		void finishDump(pluginLib::patchDB::Data& _dump, DumpType _type) const override;
		pluginLib::patchDB::Data createPartSound(uint8_t _part) const override;
		// a sound and the Xphorm target that it was saved with, if any
		void activateSound(Sound& _sound, uint8_t _part) override;

	private:
		bool activateSingle(const pluginLib::patchDB::Data& _sysex, uint32_t _part);
		bool activateDrum(const pluginLib::patchDB::Data& _drum);

		Controller& m_controller;
	};
}
