#pragma once

#include <memory>
#include <mutex>

#include "jucePluginEditorLib/pluginProcessor.h"
#include "soniqVxLib/rom.h"

namespace soniqVxJucePlugin
{
    class AudioPluginAudioProcessor : public jucePluginEditorLib::Processor
    {
    public:
        AudioPluginAudioProcessor();

        jucePluginEditorLib::PluginEditorState* createEditorState() override;
        synthLib::Device* newDevice(const synthLib::DeviceCreateParams& params) override;
        void getRemoteDeviceParams(synthLib::DeviceCreateParams& params) const override;

        pluginLib::Controller* createController() override;

        // the ROM the firmware selection points to, see pluginLib::Processor::getFirmwareIndex()
        const soniqVxLib::Rom& getSelectedRom() const;
        // a copy, a reboot appends to the list
        std::vector<const soniqVxLib::Rom*> getRoms() const;

    private:
        std::vector<std::string> findNewFirmwareImages() override;

        // Append only, each ROM in an allocation of its own: a state loaded on the host's thread uses them while a
        // reboot appends the ROMs it found
        std::vector<std::unique_ptr<const soniqVxLib::Rom>> m_roms;
        mutable std::mutex m_romsMutex;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioPluginAudioProcessor)
    };
}
