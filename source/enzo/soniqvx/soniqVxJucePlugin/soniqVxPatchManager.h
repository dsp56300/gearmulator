#pragma once

#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "soniqVxLib/soniqVxMidiTypes.h"

#include "baseLib/event.h"

#include <functional>
#include <mutex>
#include <vector>

namespace soniqVxJucePlugin
{
    class AudioPluginAudioProcessor;
    class Controller;

    class PatchManager : public jucePluginEditorLib::patchManager::PatchManager
    {
    public:
        explicit PatchManager(AudioPluginAudioProcessor& processor);
        ~PatchManager() override;

        bool requestPatchForPart(pluginLib::patchDB::Data& data, uint32_t part, uint64_t userData) override;
        bool loadRomData(pluginLib::patchDB::DataList& results, uint32_t bank, uint32_t program) override;
        bool parseFileData(pluginLib::patchDB::DataList& results, const pluginLib::patchDB::Data& data, const std::string& filename) override;
        pluginLib::patchDB::PatchPtr initializePatch(pluginLib::patchDB::Data&& sysex, const std::string& defaultPatchName) override;
        pluginLib::patchDB::Data applyModifications(const pluginLib::patchDB::PatchPtr& patch, const pluginLib::FileType& fileType, pluginLib::ExportType exportType) const override;
        uint32_t getCurrentPart() const override;
        bool activatePatch(const pluginLib::patchDB::PatchPtr& patch, uint32_t part) override;
        bool sendDataSourceToMidiOutput(const pluginLib::patchDB::DataSourceNodePtr& dataSource) const override;

        void refreshCurrentPartDumpAsync(const std::function<void(const pluginLib::patchDB::PatchPtr&)>& onComplete);
        void refreshAndSaveCurrentPartToLocalStorageAsync(const pluginLib::patchDB::DataSourceNodePtr& localStorageDataSource);

    private:
        static std::string createDefaultName(const pluginLib::patchDB::Data& sysex, const std::string& fallback);

        // the banks of the firmwares listed since the last call, a reboot appends the ones it found
        void addRomBanks();

        Controller& m_controller;
        AudioPluginAudioProcessor& m_processor;

        std::mutex m_romBanksMutex;
        // the factory programs of every firmware found, a bank of kProgramCount each, by data source bank index
        std::vector<pluginLib::patchDB::DataList> m_romBanks;
        size_t m_romCount = 0; // the firmwares whose banks were added
        std::vector<std::vector<synthLib::SysexBuffer>> m_knownPrograms;

        baseLib::EventListener<uint32_t> m_onFirmwareChanged;
    };
}
