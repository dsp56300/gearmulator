#include "tempoSyncUi.h"
#include "pluginEditor.h"
#include "pluginProcessor.h"
#include "jucePluginLib/tempoSync.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlHelper.h"
#include "juceRmlUi/rmlMenu.h"
#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/Event.h"

namespace jucePluginEditorLib
{
	TempoSyncUi::TempoSyncUi(Editor& _editor, pluginLib::TempoSync& _sync) : m_editor(_editor), m_sync(_sync)
	{
		auto* root = m_editor.getRmlRootElement();
		const auto callback = [this](Rml::Event& _event) { event(_event); };
		m_mouseDown.add(root, Rml::EventId::Mousedown, callback, true);
		m_drag.add(root, Rml::EventId::Drag, callback, true);
		m_wheel.add(root, Rml::EventId::Mousescroll, callback, true);
		m_doubleClick.add(root, Rml::EventId::Dblclick, callback, true);
		m_update.set(m_editor.getRmlComponent()->evPreUpdate, [this](juceRmlUi::RmlComponent*) { refresh(); });
		refresh();
	}

	TempoSyncUi::~TempoSyncUi() { m_lifetime.reset(); }

	void TempoSyncUi::event(Rml::Event& _event)
	{
		auto* element = _event.GetTargetElement();
		for (; element; element = element->GetParentNode())
		{
			const auto note = element->GetAttribute<Rml::String>("tempo-param", "");
			const auto name = note.empty() ? element->GetAttribute<Rml::String>("param", "") : note;
			for (const auto& control : m_sync.controls())
			{
				if (control->name != name)
					continue;
				const auto parameter = control->parameter;
				const bool menuEvent = _event.GetId() == Rml::EventId::Mousedown
					&& (!note.empty() || juceRmlUi::helper::isContextMenu(_event));
				if (!menuEvent)
				{
					if (_event.GetId() != Rml::EventId::Mousedown)
						m_sync.select(parameter, 0); // a drag also cancels at a quantization boundary
					return;
				}
				_event.StopImmediatePropagation();
				juceRmlUi::Menu menu;
				std::weak_ptr<int> lifetime = m_lifetime;
				const auto select = [this, lifetime, parameter](uint8_t _division)
				{
					if (lifetime.expired())
						return;
					m_sync.select(parameter, _division);
					m_sync.process(m_sync.bpm());
					m_editor.getProcessor().updateHostDisplay(
						juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
					refresh();
				};
				menu.addEntry("Free", control->division == 0, [select] { select(0); });
				menu.addSeparator();
				for (size_t i = 0; i < pluginLib::TempoSync::Divisions.size(); ++i)
				{
					const auto division = uint8_t(i + 1);
					menu.addEntry(pluginLib::TempoSync::Divisions[i].name,
						m_sync.available(*control) && m_sync.inRange(*control, division), control->division == division,
						[select, division] { select(division); });
				}
				menu.runModal(_event, 8);
				return;
			}
		}
	}

	void TempoSyncUi::refresh()
	{
		Rml::ElementList labels;
		m_editor.getRmlRootElement()->QuerySelectorAll(labels, "[tempo-label]");
		for (auto* label : labels)
			for (const auto& control : m_sync.controls())
			{
				if (label->GetAttribute<Rml::String>("tempo-label", "") != control->name)
					continue;
				const uint8_t division = control->division;
				std::string text;
				if (division)
				{
					text = pluginLib::TempoSync::Divisions[division - 1].name;
					if (!m_sync.available(*control))
						text += " (inactive)";
					else if (!m_sync.inRange(*control, division))
						text += " (limit)";
				}
				if (label->GetInnerRML() != text)
					label->SetInnerRML(text);
			}
	}
}
