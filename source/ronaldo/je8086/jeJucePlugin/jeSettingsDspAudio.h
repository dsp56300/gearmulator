#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "jucePluginEditorLib/settingsDeviceSpecific.h"

namespace Rml
{
	class Element;
}

namespace juceRmlUi
{
	class ElemButton;
}

namespace jucePluginEditorLib
{
	class Editor;
}

namespace jeJucePlugin
{
	class AudioPluginAudioProcessor;

	// The JE-8086 part of the DSP & Audio settings page: the number of threads that run the DSPs
	class SettingsDspAudio : public jucePluginEditorLib::SettingsDeviceSpecific
	{
	public:
		SettingsDspAudio(jucePluginEditorLib::Editor& _editor, Rml::Element* _root);

	private:
		void updateButtons() const;

		AudioPluginAudioProcessor& m_processor;
		std::vector<std::pair<uint32_t, juceRmlUi::ElemButton*>> m_buttons;
	};
}
