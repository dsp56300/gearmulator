#pragma once

#include "sxxController.h"

#include "jucePluginEditorLib/lcd.h"

#include "baseLib/event.h"

#include "synthLib/frontPanelSysex.h"

#include <string>

namespace juceRmlUi { class RmlComponent; }

namespace sxxJucePlugin
{
	class SxxLcdSmall;
	class Processor;

	class SxxLcd : public jucePluginEditorLib::Lcd
	{
	public:
		SxxLcd(Rml::Element* _parent, SxxLcdSmall* _lcdSmall, Processor& _processor);

		const uint8_t* getCharacterData(uint8_t _character) const override;

	protected:
		void onClicked() override;

	private:
		// An editor over the display for the name of the patch in the edit buffer
		void renamePatch();

		// The PROGRAM digits are the user defined characters 0-2, drawn by the firmware. It loads every patch through
		// User Program 100, so while it shows 100 they get the number of the factory preset the patch came from
		void updateProgramDigits();

		// over the display's first line, where the firmware shows the name: the rename editor's parent, the skin
		// styles it through .lcdPatchName
		Rml::Element* m_patchNameArea = nullptr;

		SxxLcdSmall* m_lcdSmall;
		juceRmlUi::RmlComponent* m_rmlComponent;
		Processor& m_processor;

		std::array<uint8_t, 64> m_firmwareCgRam{};

		baseLib::EventListener<> m_onProgramChanged;
		baseLib::EventListener<uint32_t, uint32_t, std::vector<uint8_t>> m_onLcdText;
		baseLib::EventListener<std::array<uint8_t, synthLib::fp::g_cgRamSize>> m_onLcdCgRam;
	};
}
