#include "jeSettingsDspAudio.h"

#include "jePluginProcessor.h"

#include "jucePluginEditorLib/pluginEditor.h"

#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Element.h"

#include <string>

namespace jeJucePlugin
{
	SettingsDspAudio::SettingsDspAudio(jucePluginEditorLib::Editor& _editor, Rml::Element* _root)
		: m_processor(dynamic_cast<AudioPluginAudioProcessor&>(_editor.getProcessor()))
	{
		auto* entry = juceRmlUi::helper::findChild(_root, "espThreadsEntry", false);
		if (!entry)
			return;

		auto* parent = entry->GetParentNode();

		for (uint32_t threads = 1; threads <= m_processor.getMaxEspThreads(); ++threads)
		{
			auto clone = entry->Clone();
			clone->SetId("");
			clone->RemoveProperty("display");

			auto* buttonContainer = juceRmlUi::helper::findChild(clone.get(), "espThreadsButton");
			auto* button = juceRmlUi::helper::findChildT<juceRmlUi::ElemButton>(buttonContainer, "button");
			auto* label = juceRmlUi::helper::findChild(buttonContainer, "label");

			std::string text = std::to_string(threads);
			if (threads == 1)
				text += " (Default)";
			label->SetInnerRML(text);

			m_buttons.emplace_back(threads, button);

			juceRmlUi::EventListener::Add(buttonContainer, Rml::EventId::Click, [this, threads](Rml::Event& _event)
			{
				_event.StopPropagation();
				m_processor.setEspThreads(threads);
				updateButtons();
			});

			parent->InsertBefore(std::move(clone), entry);
		}

		parent->RemoveChild(entry);
		updateButtons();
	}

	void SettingsDspAudio::updateButtons() const
	{
		const auto current = m_processor.getEspThreads();
		for (const auto& [threads, button] : m_buttons)
			button->setChecked(threads == current);
	}
}
