#pragma once

#include "jucePluginEditorLib/settingsDeviceSpecific.h"

namespace Rml
{
	class Element;
}

namespace novaJucePlugin
{
	class NovaAudioProcessor;

	// What BlueGiant adds to the DSP & Audio settings page
	class SettingsDspAudio : public jucePluginEditorLib::SettingsDeviceSpecific
	{
	public:
		SettingsDspAudio(NovaAudioProcessor& _processor, Rml::Element* _root);
	};
}
