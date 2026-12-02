#include "Ol3sProcessor.h"

#include "Ol3sController.h"
#include "Ol3sEditor.h"
#include "Ol3sPatchManager.h"

#include "jucePluginEditorLib/pluginEditorState.h"
#include "jucePluginEditorLib/pluginEntry.h"

#include "skins.h"

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"

#include "ol3sLib/romloader.h"
#include "ol3sLib/ol3sDevice.h"

#include "jucePluginLib/processorPropertiesInit.h"

#include "synthLib/deviceException.h"

namespace ol3sJucePlugin
{
	namespace
	{
		juce::PropertiesFile::Options getConfigOptions()
		{
			juce::PropertiesFile::Options opts;
			opts.applicationName     = "DSP56300Emulator_OL3S";
			opts.filenameSuffix      = ".settings";
			opts.folderName          = "DSP56300Emulator_OL3S";
			opts.osxLibrarySubFolder = "Application Support/DSP56300Emulator_OL3S";
			return opts;
		}

		constexpr const char* g_firmwareMissingMsg =
			"A SE-70 firmware ROM (.bin or .ic29, 512 KiB) is required, but was not found.";
	}

	Ol3sProcessor::Ol3sProcessor()
		: jucePluginEditorLib::Processor(
			BusesProperties()
				.withOutput("Out", juce::AudioChannelSet::stereo(), true)
				.withInput ("In",  juce::AudioChannelSet::stereo(), true),
			::ol3sJucePlugin::getConfigOptions(),
			pluginLib::initProcessorProperties())
	{
		m_roms = boss::Ol3sRomLoader::findROMs();

		setResamplerMode(synthLib::Resampler::Mode::MameHq);

		// reads the factory presets from the controller
		setPatchManager(new Ol3sPatchManager(*this));
	}

	uint32_t Ol3sProcessor::getDefaultLatencyBlocks()
	{
		// No extra block by default: the device runs on the audio thread, so there is no DSP
		// thread for a block of latency to buffer - it would only delay the output.
		return 0;
	}

	jucePluginEditorLib::PluginEditorState* Ol3sProcessor::createEditorState()
	{
		return new jucePluginEditorLib::PluginEditorStateT<Ol3sEditor>(*this, g_includedSkins);
	}

	synthLib::Device* Ol3sProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		auto* d = new boss::Ol3sDevice(_params);
		if (!d->isValid())
		{
			delete d;
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_firmwareMissingMsg);
		}

		return d;
	}

	void Ol3sProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		pluginLib::Processor::getRemoteDeviceParams(_params);

		const auto& rom = getSelectedRom();
		if (!rom.isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, g_firmwareMissingMsg);

		_params.romData = rom.getData();
		_params.romName = rom.getName();
	}

	pluginLib::Controller* Ol3sProcessor::createController()
	{
		// SE-70 firmware drives its own MIDI clock & front-panel state from incoming
		// data; we don't want JUCE injecting host-clock messages into the SCI2 RX.
		getPlugin().setMidiClockEnabled(false);

		return new Ol3sController(*this);
	}

	double Ol3sProcessor::getTailLengthSeconds() const
	{
		return INFINITY;
	}

	std::vector<std::string> Ol3sProcessor::findNewFirmwareImages()
	{
		if (!m_roms.empty())
			return {};

		m_roms = boss::Ol3sRomLoader::findROMs();

		if (m_roms.empty())
			return {};

		// the factory presets and assign targets of the controller. The patch manager and the editor follow
		// evFirmwareChanged, which the reboot after this invokes
		static_cast<Ol3sController&>(getController()).readRom(getSelectedRom());
		return {};
	}

	const boss::Rom& Ol3sProcessor::getSelectedRom() const
	{
		static const boss::Rom empty;
		if (m_roms.empty())
			return empty;
		return m_roms.front();
	}
}

TUS_PLUGIN_ENTRY(ol3sJucePlugin::Ol3sProcessor)
