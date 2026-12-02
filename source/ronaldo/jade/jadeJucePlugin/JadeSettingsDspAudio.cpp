#include "JadeSettingsDspAudio.h"

#include "JadeProcessor.h"

#include "jucePluginEditorLib/pluginEditor.h"

#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"

#include "RmlUi/Core/Element.h"

namespace jadeJucePlugin
{
	SettingsDspAudio::SettingsDspAudio(jucePluginEditorLib::Editor& _editor, Rml::Element* _root)
	{
		auto& processor = dynamic_cast<AudioPluginAudioProcessor&>(_editor.getProcessor());

		auto* btRoot = juceRmlUi::helper::findChild(_root, "btAnalogEmulation", false);
		if (btRoot)
		{
			auto* bt = juceRmlUi::helper::findChild(btRoot, "button");
			juceRmlUi::ElemButton::setChecked(bt, processor.isAnalogEmulationEnabled());

			juceRmlUi::EventListener::AddClick(btRoot, [bt, &processor]
			{
				const auto newState = !processor.isAnalogEmulationEnabled();
				processor.setAnalogEmulation(newState);
				juceRmlUi::ElemButton::setChecked(bt, processor.isAnalogEmulationEnabled());
			});
		}

	}
}
