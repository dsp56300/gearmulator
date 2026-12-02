#pragma once

#include "jucePluginEditorLib/settingsDeviceSpecific.h"

namespace Rml
{
	class Element;
}

namespace jucePluginEditorLib
{
	class Editor;
}

namespace jadeJucePlugin
{
	// Jade's slice of the DSP/Audio settings page (rendered into the shared
	// page's containerDeviceSpecific): the opt-in analog output path.
	class SettingsDspAudio : public jucePluginEditorLib::SettingsDeviceSpecific
	{
	public:
		SettingsDspAudio(jucePluginEditorLib::Editor& _editor, Rml::Element* _root);
	};
}
