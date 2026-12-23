#pragma once

#include "jucePluginEditorLib/partbutton.h"
#include "jucePluginEditorLib/pluginEditor.h"
#include "baseLib/event.h"
#include "juce_events/juce_events.h"
#include "soniqVxLib/sysexRemoteControl.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ensoniqJuce { class Lcd; }
namespace pluginLib { class Parameter; }
namespace jucePluginEditorLib { class FirmwareSelector; }

namespace soniqVxJucePlugin
{
    class Controller;
    class Editor final : public jucePluginEditorLib::Editor, private juce::Timer
    {
    public:
        Editor(jucePluginEditorLib::Processor& processor, const jucePluginEditorLib::Skin& skin);
        ~Editor() override;

        void create() override;
        void onRmlContextCreated(juceRmlUi::RmlComponent&, Rml::Context&) override;
        bool supportsParameterLinkIcons() const override { return false; }
        bool supportsParameterTooltips() const override { return false; }
        void addPatchMenuEntries(juceRmlUi::Menu& menu) override;

    private:
        void bindNavigationButtons();
        void setPatchTitle(const std::string& name);
        void requestFrame();
        void stopAudition();
        void timerCallback() override { stopAudition(); }
        void linkVoices(int mask);
        using Voice = std::vector<std::pair<std::string, int>>;
        Voice readVoice(int voice, int firstPage, int lastPage) const;

        Controller& m_controller;
        std::unique_ptr<ensoniqJuce::Lcd> m_lcd;
        Rml::Element* m_patchTitle = nullptr;
        std::unique_ptr<jucePluginEditorLib::PartButton> m_patchPartButton;
        std::unique_ptr<jucePluginEditorLib::FirmwareSelector> m_firmwareSelector;
        baseLib::EventListener<std::string> m_onPatchNameChanged;
        baseLib::EventListener<> m_programLoaded;
        baseLib::EventListener<int> m_played;
        baseLib::EventListener<uint8_t> m_patchSelectChanged;
        baseLib::EventListener<soniqVxLib::SysexRemoteControl::VfdStateData> m_displayChanged;
        soniqVxLib::SysexRemoteControl::VfdStateData m_display{};
        uint32_t m_programRevision = 0, m_keyRevision = 0, m_displayRevision = 0;
        int m_playing = -1;
        bool m_patchHeld = false, m_watchDisplay = false, m_followKeys = false;
        Voice m_clipboard;
        std::vector<std::pair<pluginLib::Parameter*, pluginLib::Parameter*>> m_links;
        int m_menuChoice = 0;
    };
}
