#pragma once

#include "mqJucePlugin/PluginProcessor.h"

namespace goldfingerJucePlugin
{
	class GoldfingerProcessor : public mqJucePlugin::AudioPluginAudioProcessor
	{
	public:
		GoldfingerProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
	};
}
