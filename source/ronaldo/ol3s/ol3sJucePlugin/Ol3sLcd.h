#pragma once

#include "baseLib/event.h"

#include "synthLib/frontPanelSysex.h"

#include "jucePluginEditorLib/lcd.h"
#include "jucePluginLib/controller.h"

namespace juceRmlUi
{
	class RmlComponent;
}

namespace ol3sJucePlugin
{
	class Ol3sController;

	// SE-70's HD44780 LCD (16x2), fed by the device's front panel frames
	class Ol3sLcd : public jucePluginEditorLib::Lcd
	{
	public:
		Ol3sLcd(Ol3sController& _controller, juceRmlUi::RmlComponent& _rmlComponent, Rml::Element* _parent);

		const uint8_t* getCharacterData(uint8_t _character) const override;

	private:
		// Clicking the display opens an inline patch rename instead of the
		// framework's override-text flash — see Ol3sLcd.cpp.
		void onClicked() override;

		Ol3sController&          m_controller;
		juceRmlUi::RmlComponent& m_rmlComponent;
		// True while the firmware shows the play screen (the main patch view),
		// tracked from the device's PanelMode messages.
		bool                     m_playScreen = false;

		baseLib::EventListener<uint32_t, uint32_t, std::vector<uint8_t>> m_onLcdText;
		baseLib::EventListener<std::array<uint8_t, synthLib::fp::g_cgRamSize>> m_onLcdCgRam;
		baseLib::EventListener<int32_t, int32_t, uint8_t> m_onLcdCursor;
		baseLib::EventListener<uint8_t, synthLib::SysexBuffer> m_onProduct;
	};
}
