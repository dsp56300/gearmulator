#pragma once

#include "jucePluginEditorLib/lcd.h"
#include "baseLib/event.h"

#include <array>
#include <string>
#include <vector>

namespace novaJucePlugin
{
	class Controller;

	class NovaLcd : public jucePluginEditorLib::Lcd
	{
	public:
		NovaLcd(Controller& _controller, Rml::Element* _parent);
		~NovaLcd() override;

		void setCurrentParameter(const std::string& _name, const std::string& _value);

	private:
		void updateText();
		// Double-click handler: rename the current performance (performance mode) or program (program mode)
		// via an in-place text editor over the LCD, committing through the controller (renames the live
		// program/performance on the device). Mirrors the je8086 LCD rename.
		void renameCurrent();
		// Shown when the LCD is clicked (the base Lcd's onClicked): a "splash" with the plugin name + build
		// version, the way the other synths do it. Must fit the 22x2 LCD.
		bool getOverrideText(std::vector<std::string>& _lines) override;

		Controller& m_controller;
		baseLib::EventListener<std::array<char, 44>> m_onLcdChanged;
		std::vector<uint8_t> m_currentText;
		std::string m_paramName;
		std::string m_paramValue;
	};
}
