#include "soniqVxPatchManager.h"

#include "soniqVxController.h"
#include "soniqVxPluginProcessor.h"

#include "jucePluginLib/filetype.h"
#include "jucePluginLib/patchdb/patchmodifications.h"

#include "jucePluginEditorLib/pluginProcessor.h"
#include "juce_cryptography/hashing/juce_MD5.h"

#include "baseLib/filesystem.h"
#include "synthLib/midiToSysex.h"

#include "juceUiLib/messageBox.h"
#include "soniqVxLib/firmware.h"
#include "soniqVxLib/soniqVxDiskImage.h"
#include "soniqVxLib/soniqVxSysex.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace soniqVxJucePlugin
{
    namespace
    {
    }

    static constexpr std::initializer_list<jucePluginEditorLib::patchManager::GroupType> g_groupTypes =
    {
        jucePluginEditorLib::patchManager::GroupType::Favourites,
        jucePluginEditorLib::patchManager::GroupType::Factory,
        jucePluginEditorLib::patchManager::GroupType::LocalStorage,
        jucePluginEditorLib::patchManager::GroupType::DataSources,
    };

    PatchManager::PatchManager(AudioPluginAudioProcessor& processor)
        : jucePluginEditorLib::patchManager::PatchManager(processor, g_groupTypes, jucePluginEditorLib::patchManager::LayoutType::Grid)
        , m_controller(static_cast<Controller&>(processor.getController()))
        , m_processor(processor)
    {
        PatchManager::startLoaderThread();

        // retained, adds the banks of the firmwares found so far right away
        m_onFirmwareChanged.set(processor.evFirmwareChanged, [this](uint32_t)
        {
            addRomBanks();
        });
    }

    void PatchManager::addRomBanks()
    {
        // The banks of every firmware found, not only the selected one: the program format is the same in all of
        // them. Firmwares with the same factory programs share their banks
        std::vector<pluginLib::patchDB::DataSource> romBanks;

        {
            // the loader thread reads m_romBanks (loadRomData)
            const std::lock_guard lock(m_romBanksMutex);

            const auto roms = m_processor.getRoms();

            for (; m_romCount < roms.size(); ++m_romCount)
            {
                const auto& rom = *roms[m_romCount];
                auto programs = rom.getFactoryPrograms();

                if (programs.empty() || std::find(m_knownPrograms.begin(), m_knownPrograms.end(), programs) != m_knownPrograms.end())
                    continue;

                const std::string model = soniqVxLib::getModelName(rom.getFirmware()->traits.model);
                const auto bankCount = (programs.size() + soniqVxLib::kProgramCount - 1) / soniqVxLib::kProgramCount;

                for (size_t b = 0; b < bankCount; ++b)
                {
                    pluginLib::patchDB::DataList bank;
                    const auto end = std::min(programs.size(), (b + 1) * soniqVxLib::kProgramCount);
                    for (auto i = b * soniqVxLib::kProgramCount; i < end; ++i)
                        bank.emplace_back(programs[i]);

                    pluginLib::patchDB::DataSource ds;
                    ds.type = pluginLib::patchDB::SourceType::Rom;
                    ds.bank = static_cast<uint32_t>(m_romBanks.size());
                    ds.name = bankCount > 1 ? model + " Factory Bank " + std::to_string(b + 1) : model + " Factory";
                    ds.midiBankNumber = ds.bank;
                    ds.romName = model;

                    m_romBanks.push_back(std::move(bank));
                    romBanks.push_back(std::move(ds));
                }

                m_knownPrograms.push_back(std::move(programs));
            }
        }

        for (const auto& ds : romBanks)
            addDataSource(ds);
    }

    PatchManager::~PatchManager()
    {
        stopLoaderThread();
    }

    bool PatchManager::requestPatchForPart(pluginLib::patchDB::Data& data, uint32_t part, uint64_t userData)
    {
        return m_controller.requestPatchForPart(data, part, userData);
    }

    bool PatchManager::loadRomData(pluginLib::patchDB::DataList& results, uint32_t bank, uint32_t program)
    {
        const std::lock_guard lock(m_romBanksMutex);

        if (bank >= m_romBanks.size() || m_romBanks[bank].empty())
            return false;

        results = m_romBanks[bank];
        return true;
    }

    bool PatchManager::parseFileData(pluginLib::patchDB::DataList& results, const pluginLib::patchDB::Data& data, const std::string& filename)
    {
        const auto diskResult = soniqVxLib::disk::extractPatchSysex(results, data);
        if (diskResult == soniqVxLib::disk::ExtractResult::Success)
            return true;
        if (diskResult == soniqVxLib::disk::ExtractResult::Invalid)
            return false;

        pluginLib::patchDB::DataList parsed;
        if (!jucePluginEditorLib::patchManager::PatchManager::parseFileData(parsed, data, filename))
            return soniqVxLib::sysex::appendRawProgramBlocksAsSysex(results, data);

        bool parsedAny = false;

        for (const auto& sysex : parsed)
        {
            if (soniqVxLib::sysex::splitBulkDump(results, sysex))
            {
                parsedAny = true;
                continue;
            }

            if (soniqVxLib::sysex::isFrame(sysex))
            {
                results.push_back(sysex);
                parsedAny = true;
            }
        }

        if (parsedAny)
            return true;

        if (soniqVxLib::sysex::appendRawProgramBlocksAsSysex(results, data))
            return true;

        // Fallback to base behavior for non-Ensoniq sysex containers.
        results = std::move(parsed);
        return !results.empty();
    }

    pluginLib::patchDB::PatchPtr PatchManager::initializePatch(pluginLib::patchDB::Data&& sysex, const std::string& defaultPatchName)
    {
        if (sysex.size() < 2 || sysex.front() != 0xf0 || sysex.back() != 0xf7)
            return {};

        auto patch = std::make_shared<pluginLib::patchDB::Patch>();
        patch->sysex = std::move(sysex);
        patch->name = createDefaultName(patch->sysex, defaultPatchName);

        const juce::MD5 md5(patch->sysex.data(), static_cast<int>(patch->sysex.size()));
        static_assert(sizeof(juce::MD5) >= sizeof(pluginLib::patchDB::PatchHash));
        memcpy(patch->hash.data(), md5.getChecksumDataArray(), std::size(patch->hash));

        return patch;
    }

    pluginLib::patchDB::Data PatchManager::applyModifications(const pluginLib::patchDB::PatchPtr& patch, const pluginLib::FileType& fileType, pluginLib::ExportType exportType) const
    {
        (void)fileType;
        (void)exportType;

        // a name given in the browser goes into the program, which is all the synth and an export see
        const auto mods = patch->modifications;
        if (!mods || mods->name.empty() || !soniqVxLib::sysex::isSingleProgramDump(patch->sysex))
            return patch->sysex;

        std::vector<uint8_t> program;
        if (!soniqVxLib::sysex::decodeNibbledPayload(patch->sysex, program) ||
            program.size() < soniqVxLib::kProgramNameOffset + soniqVxLib::kProgramNameSize)
            return patch->sysex;

        const auto name = soniqVxLib::sysex::sanitizeProgramName(mods->name);
        for (size_t i = 0; i < soniqVxLib::kProgramNameSize; ++i)
            program[soniqVxLib::kProgramNameOffset + i] = static_cast<uint8_t>(i < name.size() ? name[i] : ' ');

        auto dump = soniqVxLib::sysex::encodeProgramDump(program, patch->sysex[3]);
        return dump.empty() ? patch->sysex : dump;
    }

    uint32_t PatchManager::getCurrentPart() const
    {
        return m_controller.getCurrentPart();
    }

    bool PatchManager::activatePatch(const pluginLib::patchDB::PatchPtr& patch, uint32_t part)
    {
        return m_controller.sendSingle(applyModifications(patch, pluginLib::FileType::Empty, pluginLib::ExportType::EmuHardware), part);
    }

    bool PatchManager::sendDataSourceToMidiOutput(const pluginLib::patchDB::DataSourceNodePtr& dataSource) const
    {
        if (!dataSource)
            return false;

        if (dataSource->type != pluginLib::patchDB::SourceType::File)
            return jucePluginEditorLib::patchManager::PatchManager::sendDataSourceToMidiOutput(dataSource);

        pluginLib::patchDB::Data fileData;
        if (!baseLib::filesystem::readFile(fileData, dataSource->name) || fileData.empty())
            return false;

        pluginLib::patchDB::DataList sysex;
        const auto diskResult = soniqVxLib::disk::extractPatchSysex(sysex, fileData);
        if (diskResult == soniqVxLib::disk::ExtractResult::Invalid)
            return false;
        if (diskResult == soniqVxLib::disk::ExtractResult::NotRecognized)
        {
            synthLib::MidiToSysex::extractSysexFromData(sysex, fileData);
            if (sysex.empty())
                soniqVxLib::sysex::appendRawProgramBlocksAsSysex(sysex, fileData);
        }

        return !sysex.empty() && sendMidiMessages(sysex);
    }

    void PatchManager::refreshCurrentPartDumpAsync(const std::function<void(const pluginLib::patchDB::PatchPtr&)>& onComplete)
    {
        const auto part = getCurrentPart();

        pluginLib::patchDB::Data data;
        if (!m_controller.requestPatchForPart(data, part, 0) || data.empty())
        {
            if (onComplete)
                onComplete({});
            return;
        }

        auto patch = initializePatch(std::move(data), {});
        if (!patch)
        {
            if (onComplete)
                onComplete({});
            return;
        }

        updateStateAsync(part, patch);

        if (onComplete)
            onComplete(patch);
    }

    void PatchManager::refreshAndSaveCurrentPartToLocalStorageAsync(const pluginLib::patchDB::DataSourceNodePtr& localStorageDataSource)
    {
        const auto part = static_cast<int>(getCurrentPart());

        refreshCurrentPartDumpAsync([this, part, localStorageDataSource](const pluginLib::patchDB::PatchPtr& patch)
        {
            if (!patch)
            {
                auto message = std::string("Unable to fetch a fresh SD-1 program dump from the synth.");
                if (const auto errorText = m_controller.getLastDumpErrorText(); !errorText.empty())
                    message += "\nLast SD-1 response: " + errorText + ".";

                genericUI::MessageBox::showOk(genericUI::MessageBox::Icon::Warning,
                    getProcessor().getProperties().name + " - Save failed",
                    message);
                return;
            }

            if (localStorageDataSource)
            {
                copyPatchesToLocalStorage(localStorageDataSource, {patch}, part);
                return;
            }

            pluginLib::patchDB::DataSource ds;
            ds.name = "User Bank";
            ds.type = pluginLib::patchDB::SourceType::LocalStorage;
            ds.origin = pluginLib::patchDB::DataSourceOrigin::Manual;
            ds.timestamp = std::chrono::system_clock::now();

            addDataSource(ds, false, [this, patch, part](const bool created, const std::shared_ptr<pluginLib::patchDB::DataSourceNode>& newDs)
            {
                if (!created || !newDs)
                    return;

                copyPatchesToLocalStorage(newDs, {patch}, part);
            });
        });
    }

    std::string PatchManager::createDefaultName(const pluginLib::patchDB::Data& sysex, const std::string& fallback)
    {
        if (!fallback.empty())
            return fallback;

        if (const auto name = soniqVxLib::sysex::extractProgramName(sysex); !name.empty())
            return name;

        return "Imported Patch " + std::to_string(static_cast<int>(sysex.size()));
    }
}
