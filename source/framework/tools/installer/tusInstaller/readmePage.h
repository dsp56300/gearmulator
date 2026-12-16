#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "pluginManagerLib/pluginManager.h"

namespace Rml
{
	class Element;
	class ElementDocument;
}

namespace juceRmlUi { class RmlComponent; }

namespace pluginManager
{
	// One product's README, which says what it needs - the ROMs first of all - and how to use it.
	// Where the text comes from is PluginManager::fetchReadme, what RmlUi makes of its Markdown is
	// markdown::toRml. A click on a link opens it in the browser.
	//
	// Called the way InstallerDocument calls the other pages, with RmlUi access already taken.
	class ReadmePage
	{
	public:
		ReadmePage(Rml::ElementDocument& _doc, juceRmlUi::RmlComponent& _rmlComponent);
		~ReadmePage();

		// Asks for the README and shows it once it is here.
		void show(const Product& _product, const PluginManager& _pluginManager);

		Rml::Element* getBackButton() const { return m_back; }
		Rml::Element* getPage() const { return m_page; }

	private:
		void setStatus(const std::string& _text) const;

		juceRmlUi::RmlComponent& m_rmlComponent;

		Rml::Element* m_page = nullptr;
		Rml::Element* m_back = nullptr;
		Rml::Element* m_name = nullptr;
		Rml::Element* m_status = nullptr;
		Rml::Element* m_text = nullptr;

		// Only the answer to the newest request is shown, as on the changelog page.
		uint32_t m_request = 0;
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
