#pragma once

#include <functional>
#include <string>

namespace Rml
{
	class Element;
	class ElementFormControlInput;
}

namespace jucePluginEditorLib::patchManagerRml
{
	class Search
	{
	public:
		Search(Rml::ElementFormControlInput* _input);

		static std::string lowercase(const std::string& _s);

		virtual void onTextChanged(const std::string& _text);

		const std::string& getSearchText() const { return m_text; }

		void clear();

		// called for a double click or a click with a modifier key on the clear button, which clear all searches
		void setOnClearAll(std::function<void()> _onClearAll) { m_onClearAll = std::move(_onClearAll); }

	private:
		void setText(const std::string& _text);

		Rml::ElementFormControlInput* const m_input;
		Rml::Element* m_clear;
		std::function<void()> m_onClearAll;
		std::string m_text;
	};
}
