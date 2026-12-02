#pragma once

#include "jucePluginEditorLib/lcd.h"

namespace sxxJucePlugin
{
	class SxxLcdSmall : public jucePluginEditorLib::Lcd
	{
	public:
		explicit SxxLcdSmall(Rml::Element* _parent);

		const uint8_t* getCharacterData(uint8_t _character) const override;

	protected:
		// the PROGRAM digits do not react to clicks
		void onClicked() override {}
	};
}
