#pragma once

#include "jucePluginEditorLib/pluginEditorState.h"

namespace jucePluginEditorLib
{
    class Editor;
    struct Skin;
}

namespace soniqVxJucePlugin
{
    class AudioPluginAudioProcessor;

    class PluginEditorState : public jucePluginEditorLib::PluginEditorState
    {
    public:
        explicit PluginEditorState(AudioPluginAudioProcessor& processor);
        void initContextMenu(juceRmlUi::Menu& menu) override;

    private:
        jucePluginEditorLib::Editor* createEditor(const jucePluginEditorLib::Skin& skin) override;
    };
}
