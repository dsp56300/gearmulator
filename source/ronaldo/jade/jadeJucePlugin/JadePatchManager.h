#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>

#include "baseLib/event.h"

#include "jadeLib/firmwareHacks.h"

#include "jucePluginEditorLib/patchmanager/patchmanager.h"

namespace jadeJucePlugin
{
	class AudioPluginAudioProcessor;
	class Controller;

	// Jade patch browser. A "patch" or "performance" is a DT1 dump
	// (several messages per record); parsing/grouping/re-addressing lives in
	// jadeLib::sysex. Selecting a patch re-addresses it to the temporary area
	// and sends it to the device, replacing the currently-playing sound.
	//
	// Besides the firmware's factory banks, every SR-JV expansion board found
	// next to the ROMs gets a data source under "Expansion Cards" (decoded by
	// jadeLib::srjv). The hardware has a single slot, so activating a patch of
	// a board that isn't fitted first reboots the emulator with that board.
	class PatchManager : public jucePluginEditorLib::patchManager::PatchManager
	{
	public:
		explicit PatchManager(AudioPluginAudioProcessor& _processor);
		~PatchManager() override;

		// pluginLib::patchDB::DB
		bool requestPatchForPart(pluginLib::patchDB::Data& _data, uint32_t _part, uint64_t _userData) override;
		bool loadRomData(pluginLib::patchDB::DataList& _results, uint32_t _bank, uint32_t _program) override;
		uint32_t getRomDataVersion() const override;
		pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& _sysex, const std::string& _defaultPatchName) override;
		pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& _patch, const pluginLib::FileType& _fileType, pluginLib::ExportType _exportType) const override;

		// Renaming the patch that is currently loaded also renames the live sound,
		// so the browser, the top bar and the LCD never disagree.
		bool renamePatch(const pluginLib::patchDB::PatchPtr& _patch, const std::string& _name) override;
		bool parseFileData(pluginLib::patchDB::DataList& _results, const pluginLib::patchDB::Data& _data, const std::string& _filename) override;
		uint32_t getCurrentPart() const override;

		// Select patch 0 of the Internal factory bank (false while the async
		// patch DB hasn't produced that search yet - retry later).
		bool selectFirstInternalPatch();

	private:
		// Re-point the browser after a play-mode change. Each mode browses a
		// different KIND of record, so the selection is per-mode; what the unit
		// is actually playing after the switch decides which one applies.
		// Follows the controller's evPlayModeChanged, with or without an editor.
		void onPlayModeChanged(jadeLib::fw::PlayMode _mode);

		bool loadExpansionPatches(pluginLib::patchDB::DataList& _results, uint32_t _index, bool _jv80Bank);

		// Bridge ROM loading to initializePatch without adding bytes to JD-990
		// dumps. The DB persists/copies the resulting category tags itself.
		std::mutex m_romCategoriesMutex;
		std::map<pluginLib::patchDB::PatchHash, uint8_t> m_romCategories;

		// Select program 0 of a data source as SELECTION CONTEXT only - nothing
		// is sent to the device (the PatchPtr overload of setSelectedPatch does
		// not activate). False while the async DB has not produced the search.
		bool selectFirstPatchOf(const pluginLib::patchDB::DataSource& _ds);

		// Browser selection remembered per play mode, so returning to a mode
		// restores the entry that belongs to it rather than leaving the other
		// mode's record highlighted.
		std::map<jadeLib::fw::PlayMode, pluginLib::patchDB::PatchKey> m_selectionByMode;
		jadeLib::fw::PlayMode m_lastPlayMode = jadeLib::fw::PlayMode::Patch;

		// True while activatePatch is running. The base setSelectedPatch calls
		// activatePatch BEFORE storing the new selection, so a mode change
		// raised from in there must not re-point the browser (onPlayModeChanged).
		bool m_activating = false;

		// Bumped whatever the browser should be showing changes. A pending
		// async first-patch search compares it on completion and drops its
		// result if anything moved on in the meantime (selectFirstPatchOf).
		uint32_t m_selectionEpoch = 0;

	private:
		// Register a ROM data source and give it a default MIDI bank, so an
		// incoming Program Change is consumed by the patch browser instead of
		// falling through to the device. Optional callback runs once the source
		// has been loaded.
		void addRomDataSource(pluginLib::patchDB::DataSource _ds, std::function<void()> _onLoaded = {});

	private:
		// Guards async callbacks against outliving this instance (the repo's
		// callAsync-safety pattern).
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

	public:
		bool activatePatch(const pluginLib::patchDB::PatchPtr& _patch, uint32_t _part) override;

	private:
		// Embed the fitted-card references a to-be-saved patch needs; honour the
		// references an activated patch carries (refit / warn). See the .cpp.
		void appendRequiredCardRefs(pluginLib::patchDB::Data& _data) const;
		void honorCardRefs(const pluginLib::patchDB::Data& _sysex) const;

	public:

		// jucePluginEditorLib::patchManager::PatchManager
		bool isExpansionDataSource(const pluginLib::patchDB::DataSource& _ds) const override;

	private:
		// A bank only stays once it loaded, so the ones of a ROM that a reboot found later are added again then
		void addRomBanks();

		AudioPluginAudioProcessor& m_jadeProcessor;
		Controller& m_controller;

		baseLib::EventListener<jadeLib::fw::PlayMode> m_playModeListener;
		bool m_romBanksLoaded = false;
		baseLib::EventListener<uint32_t> m_onFirmwareChanged;
	};
}
