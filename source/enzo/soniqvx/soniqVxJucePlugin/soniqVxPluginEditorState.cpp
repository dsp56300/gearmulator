#include "soniqVxPluginEditorState.h"

#include "soniqVxEditor.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "soniqVxPluginProcessor.h"


#include "jucePluginEditorLib/pluginEditor.h"
#include "jucePluginEditorLib/midiPorts.h"

#include "juceRmlUi/rmlMenu.h"

#include "skins.h"

namespace soniqVxJucePlugin
{
    PluginEditorState::PluginEditorState(AudioPluginAudioProcessor& processor)
        : jucePluginEditorLib::PluginEditorState(processor, processor.getController(), g_includedSkins)
    {
        loadDefaultSkin();
    }

    void PluginEditorState::initContextMenu(juceRmlUi::Menu& menu)
    {
        jucePluginEditorLib::PluginEditorState::initContextMenu(menu);

        // Init Patch sits with the clipboard entries (Editor::addPatchMenuEntries)
        jucePluginEditorLib::MidiPorts::createMidiPortsMenu(menu, m_processor.getMidiPorts(), [this](juceRmlUi::Menu& _ports)
        {
            // the patch being edited, as a program dump, to the output selected above, for a real unit
            auto* editor = getEditor();
            auto* patchManager = editor ? editor->getPatchManager() : nullptr;
            _ports.addEntry("Send patch to MIDI", patchManager && patchManager->hasMidiOutput(), false, [patchManager]
            {
                if (const auto patch = patchManager->requestPatchForPart(patchManager->getCurrentPart()))
                    patchManager->sendPatchToMidiOutput(patch);
            });
        });
    }

    jucePluginEditorLib::Editor* PluginEditorState::createEditor(const jucePluginEditorLib::Skin& skin)
    {
        return new soniqVxJucePlugin::Editor(m_processor, skin);
    }
}
