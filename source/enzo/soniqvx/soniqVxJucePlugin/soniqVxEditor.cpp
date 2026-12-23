#include "soniqVxEditor.h"

#include "soniqVxController.h"
#include "soniqVxPatchManager.h"
#include "ensoniqJucePluginCommon/ensoniqLcd.h"

#include "jucePluginEditorLib/firmwareSelector.h"
#include "jucePluginEditorLib/patchmanager/patchmanager.h"
#include "jucePluginEditorLib/pluginProcessor.h"
#include "juceRmlPlugin/rmlPlugin.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlMenu.h"

#include "jucePluginLib/parameter.h"
#include "jucePluginLib/parameterdescriptions.h"
#include "jucePluginLib/parameterlinks.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/StringUtilities.h"

namespace soniqVxJucePlugin
{
    Editor::Editor(jucePluginEditorLib::Processor& processor, const jucePluginEditorLib::Skin& skin)
        : jucePluginEditorLib::Editor(processor, skin)
        , m_controller(dynamic_cast<Controller&>(processor.getController()))
    {
    }

    Editor::~Editor()
    {
        stopAudition();
        linkVoices(0);
        m_patchSelectChanged.reset();
        if (m_patchHeld)
            m_controller.sendPatchSelect(soniqVxLib::kPatchSelectNone);
    }

    void Editor::stopAudition()
    {
        stopTimer();
        if (m_playing >= 0)
            m_controller.auditionKey(m_playing, false);
        m_playing = -1;
    }

    void Editor::requestFrame()
    {
        getRmlPlugin()->requestLuaFrame(getRmlComponent()->getContext());
    }

    void Editor::create()
    {
        // Guard against editor-open SysEx storms: while the RML tree is created and bound,
        // we temporarily suppress UI-originated parameter sends in the controller.
        m_controller.beginUiInitialization();
        jucePluginEditorLib::Editor::create();

        m_patchTitle = findChild("PatchName", false);
        if (m_patchTitle)
        {
            setPatchTitle(m_controller.getPatchName());

            m_patchPartButton = std::make_unique<jucePluginEditorLib::PartButton>(m_patchTitle, *this);
            m_patchPartButton->initalize(m_controller.getCurrentPart());

            juceRmlUi::EventListener::Add(m_patchTitle, Rml::EventId::Dblclick, [this](const Rml::Event& _event)
            {
                if (_event.GetTargetElement() != _event.GetCurrentElement())
                    return;

                // the name itself, not the element's RML: that has "&amp;" for an "&" in the name
                new juceRmlUi::InplaceEditor(m_patchTitle, Rml::StringUtilities::StripWhitespace(m_controller.getPatchName()),
                    [this](const std::string& _text)
                    {
                        auto text = Rml::StringUtilities::StripWhitespace(_text);
                        if (text.empty())
                            return;
                        m_controller.changePatchName(text);
                    });
            });
        }

        m_onPatchNameChanged.set(m_controller.evPatchNameChanged, [this](const std::string& name)
        {
            setPatchTitle(name);
        });

        m_lcd = std::make_unique<ensoniqJuce::Lcd>(*this, m_controller.getSysexRemote());
        bindNavigationButtons();
        m_firmwareSelector = std::make_unique<jucePluginEditorLib::FirmwareSelector>(
            *this, findChild<juceRmlUi::ElemComboBox>("romselector", false));

        // The skin processes these notifications on the next RML update. A burst of
        // MIDI notes needs one redraw and the most recent key.
        m_programLoaded.set(m_controller.evProgramLoaded, [this]
        {
            stopAudition();
            ++m_programRevision;
            m_menuChoice = 0;
            linkVoices(0);
            requestFrame();
        });
        m_played.set(m_controller.evKeyPlayed, [this](int)
        {
            if (!m_followKeys)
                return;
            ++m_keyRevision;
            requestFrame();
        });
        // Keys the host set are not the editor's to release when it closes. soniq.patchSelect() claims its own again.
        m_patchSelectChanged.set(m_controller.evPatchSelectChanged, [this](uint8_t)
        {
            m_patchHeld = false;
            requestFrame();
        });
        m_displayChanged.set(m_controller.getSysexRemote().evVfdStateChanged, [this](const auto& data)
        {
            m_display = data;
            ++m_displayRevision;
            if (m_watchDisplay)
                requestFrame();
        });
        m_controller.endUiInitialization();
    }

    void Editor::bindNavigationButtons()
    {
        addClick("Prev", [this](Rml::Event&)
        {
            getPatchManager()->selectPrevPreset(m_controller.getCurrentPart());
        });

        addClick("Next", [this](Rml::Event&)
        {
            getPatchManager()->selectNextPreset(m_controller.getCurrentPart());
        });

        addClick("Load", [this](Rml::Event&)
        {
            if (auto* pm = getPatchManager())
                pm->bringToFront();
        });

        addClick("Save", [this](Rml::Event& _event)
        {
            juceRmlUi::Menu menu;
            const auto& patchName = m_controller.getPatchName();
            const auto name = patchName.empty() ? std::string("patch") : "'" + patchName + "'";
            if (getPatchManager()->createSaveMenuEntries(menu, name))
                menu.runModal(_event);
        });

        addClick("Menu", [this](Rml::Event& _event)
        {
            openMenu(_event);
        });
    }

    void Editor::addPatchMenuEntries(juceRmlUi::Menu& _menu)
    {
        _menu.addEntry("Init Patch", [this] { m_controller.initPatch(); });
    }

    Editor::Voice Editor::readVoice(const int voice, const int firstPage, const int lastPage) const
    {
        Voice values;
        for (const auto& d : m_controller.getParameterDescriptions().getDescriptions())
        {
            if (d.isNonPartSensitive() || d.page < firstPage || d.page > lastPage)
                continue;
            if (auto* p = m_controller.getParameter(d.name, voice))
                values.emplace_back(d.name, p->getUnnormalizedValue());
        }
        return values;
    }

    void Editor::linkVoices(const int mask)
    {
        auto& links = m_controller.getParameterLinks();
        for (const auto& [source, target] : m_links)
            links.remove(source, target);
        m_links.clear();

        const auto primary = m_controller.getCurrentPart();
        if (!mask || primary >= m_controller.voiceCount())
            return;
        for (const auto& d : m_controller.getParameterDescriptions().getDescriptions())
        {
            if (d.isNonPartSensitive())
                continue;
            auto* source = m_controller.getParameter(d.name, primary);
            for (int v = 0; v < m_controller.voiceCount(); ++v)
            {
                if (v == primary || !(mask & (1 << v)))
                    continue;
                auto* target = m_controller.getParameter(d.name, v);
                // Relative links preserve the differences between voices.
                if (source && target && links.add(source, target, false))
                    m_links.emplace_back(source, target);
            }
        }
    }

    void Editor::setPatchTitle(const std::string& name)
    {
        if (!m_patchTitle)
            return;
        m_patchTitle->SetInnerRML(Rml::StringUtilities::EncodeRml(name.empty() ? std::string("Untitled Program") : name));
    }
}
