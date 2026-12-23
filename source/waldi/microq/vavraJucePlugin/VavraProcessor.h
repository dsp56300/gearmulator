#pragma once

#include "mqJucePlugin/PluginProcessor.h"

namespace vavraJucePlugin
{
	class VavraProcessor : public mqJucePlugin::AudioPluginAudioProcessor
	{
	public:
		VavraProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
	};
}
