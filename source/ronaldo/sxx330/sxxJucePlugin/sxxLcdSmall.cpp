#include "sxxLcdSmall.h"

#include "hardwareLib/lcdfonts.h"

namespace sxxJucePlugin
{
	SxxLcdSmall::SxxLcdSmall(Rml::Element* _parent): Lcd(_parent, 3, 1, 1.0f)
	{
	}

	const uint8_t* SxxLcdSmall::getCharacterData(const uint8_t _character) const
	{
		return hwLib::getCharacterData(_character);
	}
}
