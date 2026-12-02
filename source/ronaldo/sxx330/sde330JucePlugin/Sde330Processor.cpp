#include "Sde330Processor.h"
#include "sxxJucePlugin/sxxPluginEditorState.h"
#include "skins.h"

#include "jucePluginEditorLib/pluginEntry.h"

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"
#include "jucePluginLib/processorPropertiesInit.h"

namespace
{
	juce::PropertiesFile::Options getConfigOptions()
	{
		juce::PropertiesFile::Options opts;
		opts.applicationName = "DSP56300Emulator_Sde330";
		opts.filenameSuffix = ".settings";
		opts.folderName = "DSP56300Emulator_Sde330";
		opts.osxLibrarySubFolder = "Application Support/DSP56300Emulator_Sde330";
		return opts;
	}
}

Sde330Processor::Sde330Processor() :
	Processor(BusesProperties()
	          .withOutput("Out AB", juce::AudioChannelSet::stereo(), true)
	          .withInput("Input", juce::AudioChannelSet::stereo(), true)
		, ::getConfigOptions()
		, pluginLib::initProcessorProperties()
		, sxxLib::DeviceType::Sde)
{
}

Sde330Processor::~Sde330Processor() = default;

jucePluginEditorLib::PluginEditorState* Sde330Processor::createEditorState()
{
	return new sxxJucePlugin::PluginEditorState(*this, g_includedSkins);
}

TUS_PLUGIN_ENTRY(Sde330Processor)
