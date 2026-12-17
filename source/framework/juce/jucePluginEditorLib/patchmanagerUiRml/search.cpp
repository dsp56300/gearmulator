#include "search.h"

#include <algorithm>

#include "dsp56kBase/logging.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Elements/ElementFormControlInput.h"

namespace jucePluginEditorLib::patchManagerRml
{
	Search::Search(Rml::ElementFormControlInput* _input) : m_input(_input)
	{
		// the clear button lies over the right end of the input (tus_patchmanager.rml), shown while the input holds a text
		m_clear = juceRmlUi::helper::findChild(_input->GetParentNode(), _input->GetId() + "-clear");
		m_clear->SetProperty(Rml::PropertyId::Visibility, Rml::Property(Rml::Style::Visibility::Hidden));

		juceRmlUi::EventListener::Add(_input, Rml::EventId::Change, [this](Rml::Event&)
		{
			setText(m_input->GetValue());
		});

		juceRmlUi::EventListener::Add(m_clear, Rml::EventId::Click, [this](const Rml::Event& _event)
		{
			constexpr auto modifiers = Rml::Input::KM_CTRL | Rml::Input::KM_SHIFT | Rml::Input::KM_ALT | Rml::Input::KM_META;

			if ((juceRmlUi::helper::getKeyModifiers(_event) & modifiers) && m_onClearAll)
				m_onClearAll();
			else
				clear();
		});

		juceRmlUi::EventListener::Add(m_clear, Rml::EventId::Dblclick, [this](Rml::Event&)
		{
			if (m_onClearAll)
				m_onClearAll();
		});
	}

	void Search::clear()
	{
		if (m_input->GetValue().empty())
			return;

		m_input->SetValue({});

		// SetValue sends no Change, which filters and shows the placeholder again
		m_input->DispatchEvent(Rml::EventId::Change, Rml::Dictionary());
	}

	std::string Search::lowercase(const std::string& _s)
	{
		auto t = _s;
		std::transform(t.begin(), t.end(), t.begin(), tolower);
		return t;
	}

	void Search::onTextChanged(const std::string& _text)
	{
	}

	void Search::setText(const std::string& _text)
	{
		m_clear->SetProperty(Rml::PropertyId::Visibility, Rml::Property(_text.empty() ? Rml::Style::Visibility::Hidden : Rml::Style::Visibility::Visible));

		const auto t = lowercase(_text);

		if (m_text == t)
			return;

		m_text = t;
		onTextChanged(t);
	}
}
