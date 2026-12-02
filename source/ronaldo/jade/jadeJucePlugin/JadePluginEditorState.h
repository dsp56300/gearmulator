#pragma once

#include <memory>

#include "jucePluginEditorLib/pluginEditorState.h"

namespace jadeJucePlugin
{
	class AudioPluginAudioProcessor;

	class PluginEditorState : public jucePluginEditorLib::PluginEditorState
	{
	public:
		explicit PluginEditorState(AudioPluginAudioProcessor& _processor);
		~PluginEditorState() override;

	private:
		jucePluginEditorLib::Editor* createEditor(const jucePluginEditorLib::Skin& _skin) override;
		void initContextMenu(juceRmlUi::Menu& _menu) override;

		// Alive flag for the delayed menu actions (callAsync safety).
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
	};
}
