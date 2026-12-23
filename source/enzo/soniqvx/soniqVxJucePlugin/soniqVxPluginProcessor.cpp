#include "soniqVxPluginProcessor.h"

#include <algorithm>

#include "soniqVxController.h"
#include "soniqVxPatchManager.h"
#include "soniqVxPluginEditorState.h"

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"

#include "jucePluginEditorLib/pluginEntry.h"
#include "jucePluginLib/processorPropertiesInit.h"
#include "baseLib/binarystream.h"
#include "synthLib/deviceException.h"
#include "soniqVxLib/device.h"
#include "soniqVxLib/romloader.h"

namespace
{
    constexpr auto* g_romsMissing = "No ROM set found. SoniqVX runs the OS of a VFX (2.10b, 2.30), VFX-SD (1.33, 2.00), SD-1 (3.00b) or SD-1/32 (4.02, 4.10): both OS EPROMs, plus the wave ROMs u34, u35 and u36, and for an SD-1 also u37 and u38. ROMs are recognized by their content, file names do not matter.";

}

namespace soniqVxJucePlugin
{
    AudioPluginAudioProcessor::AudioPluginAudioProcessor()
        : Processor(BusesProperties()
                        .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                        .withInput("Input", juce::AudioChannelSet::stereo(), true),
                    {},
                    pluginLib::initProcessorProperties())
    {
        // "ROM " v1: the firmware name
        FirmwareChunk chunk{"ROM ", 1};
        chunk.write = [this](baseLib::BinaryStream& _s, const uint32_t _index)
        {
            const std::lock_guard lock(m_romsMutex);
            _s.write(m_roms[_index]->getName());
        };
        chunk.find = [this](baseLib::BinaryStream& _s, uint32_t) -> std::optional<uint32_t>
        {
            const auto name = _s.readString();

            const std::lock_guard lock(m_romsMutex);
            for (uint32_t i = 0; i < m_roms.size(); ++i)
            {
                if (m_roms[i]->getName() == name)
                    return i;
            }
            return {};
        };
        // newest first, so the default, index 0, is the most capable OS found
        setFirmwareImages(findNewFirmwareImages(), std::move(chunk));

        setResamplerMode(synthLib::Resampler::Mode::MameHq);

        getPlugin().setMidiClockEnabled(false);

        setPatchManager(new PatchManager(*this));
    }

    jucePluginEditorLib::PluginEditorState* AudioPluginAudioProcessor::createEditorState()
    {
        return new PluginEditorState(*this);
    }

    synthLib::Device* AudioPluginAudioProcessor::newDevice(const synthLib::DeviceCreateParams& params)
    {
        auto* device = new soniqVxLib::Device(params);
        if (!device->isValid())
        {
            delete device;
            throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romsMissing);
        }

        return device;
    }

    void AudioPluginAudioProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& params) const
    {
        Processor::getRemoteDeviceParams(params);

        const auto& rom = getSelectedRom();
        if (!rom.isValid())
            throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_romsMissing);

        params.romData = rom.getData();
        params.romName = rom.getName();
    }

    pluginLib::Controller* AudioPluginAudioProcessor::createController()
    {
        return new Controller(*this);
    }

    const soniqVxLib::Rom& AudioPluginAudioProcessor::getSelectedRom() const
    {
        const std::lock_guard lock(m_romsMutex);
        if (getFirmwareIndex() >= m_roms.size())
        {
            static soniqVxLib::Rom empty;
            return empty;
        }

        return *m_roms[getFirmwareIndex()];
    }

    std::vector<const soniqVxLib::Rom*> AudioPluginAudioProcessor::getRoms() const
    {
        const std::lock_guard lock(m_romsMutex);
        std::vector<const soniqVxLib::Rom*> roms;
        for (const auto& rom : m_roms)
            roms.push_back(rom.get());
        return roms;
    }

    std::vector<std::string> AudioPluginAudioProcessor::findNewFirmwareImages()
    {
        std::vector<std::string> names;

        // findROMs() builds one ROM set per firmware
        for (auto& rom : soniqVxLib::RomLoader::findROMs())
        {
            const auto listed = std::any_of(m_roms.begin(), m_roms.end(), [&rom](const auto& _listed)
            {
                return _listed->getFirmware() == rom.getFirmware();
            });

            if (listed)
                continue;

            names.push_back(rom.getName());

            const std::lock_guard lock(m_romsMutex);
            m_roms.push_back(std::make_unique<const soniqVxLib::Rom>(std::move(rom)));
        }
        return names;
    }
}

TUS_PLUGIN_ENTRY(soniqVxJucePlugin::AudioPluginAudioProcessor)
