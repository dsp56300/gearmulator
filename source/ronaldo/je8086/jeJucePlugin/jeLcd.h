#pragma once

#include "jucePluginEditorLib/lcd.h"

namespace juceRmlUi
{
	class ElemButton;
}

namespace jeJucePlugin
{
	class Editor;

	class JeLcd : public jucePluginEditorLib::Lcd
	{
	public:
		explicit JeLcd(Editor& _editor, Rml::Element* _parent);

		bool getOverrideText(std::vector<std::string>& _lines) override;

		void setText(const std::array<char, 40>& _data);
		// the 20 x 2 cells the device shows, see jucePluginEditorLib::FrontPanel
		void setDeviceText(const std::vector<uint8_t>& _cells);
		void setParameterDisplay(const std::string& _name, const std::string& _value);

		bool isPatchMode() const;
		// the device plays its demo songs, see Editor::initContextMenu
		bool isDemo() const { return m_demo; }

		void renamePerformance() const;

	private:
		void sendPerfPatchToggle(Rml::Event& _event, bool _pressed) const;

		Editor& m_editor;
		std::array<char, 40> m_lcdText;
		juceRmlUi::ElemButton* m_btPerfPatch = nullptr;
		bool m_demo = false;
	};
}
