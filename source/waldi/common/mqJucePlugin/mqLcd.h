#pragma once

#include "mqLcdBase.h"

#include "jucePluginEditorLib/lcd.h"

#include <string>

class MqLcd final : public jucePluginEditorLib::Lcd, public MqLcdBase
{
public:
	// _pluginName is displayed in the version overlay, it differs per edition (Vavra = microQ, Goldfinger = Q)
	MqLcd(Rml::Element* _parent, std::string _pluginName);
	~MqLcd() override;

	void setText(const std::array<uint8_t, 40> &_text) override;
	void setCgRam(std::array<uint8_t, 64>& _data) override;

	bool getOverrideText(std::vector<std::vector<uint8_t>>& _lines) override;

private:
	const std::string m_pluginName;
};
