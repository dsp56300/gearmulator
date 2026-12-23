#pragma once

#include "jucePluginEditorLib/pluginEditorState.h"

namespace juce
{
	class Component;
}

namespace novaJucePlugin
{
	class NovaAudioProcessor;

	class NovaEditorState : public jucePluginEditorLib::PluginEditorState
	{
	public:
		explicit NovaEditorState(NovaAudioProcessor& _processor);
		void initContextMenu(juceRmlUi::Menu& _menu) override;
	private:
		jucePluginEditorLib::Editor* createEditor(const jucePluginEditorLib::Skin& _skin) override;
	};
}
