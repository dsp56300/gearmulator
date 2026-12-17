#include "readmePage.h"

#include "pluginManagerLib/markdown.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/StringUtilities.h"

#include <JuceHeader.h>

namespace pluginManager
{
	ReadmePage::ReadmePage(Rml::ElementDocument& _doc, juceRmlUi::RmlComponent& _rmlComponent)
		: m_rmlComponent(_rmlComponent)
		, m_page(_doc.GetElementById("readme-page"))
		, m_back(_doc.GetElementById("readme-back"))
		, m_name(_doc.GetElementById("readme-name"))
		, m_status(_doc.GetElementById("readme-status"))
		, m_text(_doc.GetElementById("readme-text"))
	{
		// One listener for all links, which are made anew with every README.
		if (m_text)
		{
			juceRmlUi::EventListener::Add(m_text, Rml::EventId::Click, [](Rml::Event& _event)
			{
				for (auto* element = _event.GetTargetElement(); element; element = element->GetParentNode())
				{
					const auto href = element->GetAttribute<Rml::String>("href", "");

					if (href.empty())
						continue;

					// What a browser is for and nothing else: the text comes from a server.
					if (href.rfind("https://", 0) == 0 || href.rfind("http://", 0) == 0 || href.rfind("mailto:", 0) == 0)
						juce::URL(href).launchInDefaultBrowser();

					return;
				}
			});
		}
	}

	ReadmePage::~ReadmePage()
	{
		*m_alive = false;
	}

	void ReadmePage::show(const Product& _product, const PluginManager& _pluginManager)
	{
		const auto name = _product.name.empty() ? _product.product : _product.name;

		if (m_name)
			m_name->SetInnerRML(Rml::StringUtilities::EncodeRml(name + " - README"));

		if (m_text)
			m_text->SetInnerRML({});

		setStatus("Loading...");

		const auto request = ++m_request;

		_pluginManager.fetchReadmeAsync(_product.product,
			[this, alive = m_alive, request](const bool _success, const std::string& _markdown, const std::string& _error)
		{
			if (!*alive || request != m_request)
				return;

			juceRmlUi::RmlInterfaces::ScopedAccess sa(m_rmlComponent);

			setStatus(_success ? std::string() : _error);

			if (_success && m_text)
			{
				m_text->SetInnerRML(markdown::toRml(_markdown) + "<div class=\"scroll-end\"/>");
				m_text->SetScrollTop(0);
			}

			m_rmlComponent.enqueueUpdate();
		});
	}

	void ReadmePage::setStatus(const std::string& _text) const
	{
		if (m_status)
			m_status->SetInnerRML(Rml::StringUtilities::EncodeRml(_text));
	}
}
