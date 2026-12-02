#include "Sdx330Processor.h"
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
		opts.applicationName = "DSP56300Emulator_Sdx330";
		opts.filenameSuffix = ".settings";
		opts.folderName = "DSP56300Emulator_Sdx330";
		opts.osxLibrarySubFolder = "Application Support/DSP56300Emulator_Sdx330";
		return opts;
	}
}

Sdx330Processor::Sdx330Processor() :
	Processor(BusesProperties()
	          .withOutput("Out AB", juce::AudioChannelSet::stereo(), true)
	          .withInput("Input", juce::AudioChannelSet::stereo(), true)
		, ::getConfigOptions()
		, pluginLib::initProcessorProperties()
		, sxxLib::DeviceType::Sdx)
{
}

Sdx330Processor::~Sdx330Processor() = default;

jucePluginEditorLib::PluginEditorState* Sdx330Processor::createEditorState()
{
	return new sxxJucePlugin::PluginEditorState(*this, g_includedSkins);
}

TUS_PLUGIN_ENTRY(Sdx330Processor)
