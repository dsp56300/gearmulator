#include "GoldfingerProcessor.h"
#include "mqJucePlugin/mqEditor.h"
#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"
#include "skins.h"

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"
#include "jucePluginLib/processorPropertiesInit.h"

namespace goldfingerJucePlugin
{
	GoldfingerProcessor::GoldfingerProcessor() :
	    AudioPluginAudioProcessor(BusesProperties()
	                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Output", juce::AudioChannelSet::stereo(), true)
#if JucePlugin_IsSynth
	                   .withOutput("Out 2", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Out 3", juce::AudioChannelSet::stereo(), true)
#endif
		, legacyConfigOptions("DSP56300EmulatorGoldfinger"), pluginLib::initProcessorProperties(), mqLib::DeviceModel::Q)
	{
	}

	jucePluginEditorLib::PluginEditorState* GoldfingerProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<mqJucePlugin::Editor>(*this, g_includedSkins);
	}
}

TUS_PLUGIN_ENTRY(goldfingerJucePlugin::GoldfingerProcessor)
