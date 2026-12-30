#include "novaSettingsDspAudio.h"

#include "novaPluginProcessor.h"

#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Element.h"

namespace novaJucePlugin
{
	SettingsDspAudio::SettingsDspAudio(NovaAudioProcessor& _processor, Rml::Element* _root)
	{
		auto* container = juceRmlUi::helper::findChild(_root, "btPauseIdleVoiceDsps");
		auto* button = juceRmlUi::helper::findChild(container, "button");

		juceRmlUi::ElemButton::setChecked(button, _processor.isPauseIdleVoiceDspsEnabled());

		juceRmlUi::EventListener::AddClick(container, [button, &_processor]
		{
			_processor.setPauseIdleVoiceDsps(!_processor.isPauseIdleVoiceDspsEnabled());
			juceRmlUi::ElemButton::setChecked(button, _processor.isPauseIdleVoiceDspsEnabled());
		});
	}
}
