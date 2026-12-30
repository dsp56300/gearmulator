#include "novaPluginProcessor.h"

#include <algorithm>

// ReSharper disable once CppUnusedIncludeDirective
#include "BinaryData.h"

#include "novaController.h"
#include "novaPatchManager.h"
#include "novaPluginEditorState.h"

#include "jucePluginEditorLib/pluginEntry.h"

#include "jucePluginLib/processorPropertiesInit.h"

#include "novaLib/novadevice.h"
#include "novaLib/novaromloader.h"

#include "baseLib/binarystream.h"
#include "baseLib/filesystem.h"

#include "synthLib/deviceException.h"

namespace novaJucePlugin
{
	class Controller;

	namespace
	{
		constexpr const char* g_configPauseIdleVoiceDsps = "pauseIdleVoiceDsps";

		// what the selector shows and the state saves
		std::string romName(const nova::Rom& _rom)
		{
			return baseLib::filesystem::getFilenameWithoutPath(_rom.filename());
		}
	}

	NovaAudioProcessor::NovaAudioProcessor() :
	    Processor(BusesProperties()
	                   .withInput("Input", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Master", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Aux 1", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Aux 2", juce::AudioChannelSet::stereo(), true)
	                   .withOutput("Aux 3", juce::AudioChannelSet::stereo(), true)
		, {}, pluginLib::initProcessorProperties())
	{
		// The ROM by its file name, in the chunk this processor wrote before the framework kept the selection. A ROM
		// that is not there keeps the one that runs
		setFirmwareImages(findNewFirmwareImages(), {"ROM ", 1,
			[this](baseLib::BinaryStream& _s, const uint32_t _index)
			{
				_s.write(romName(*getRom(_index)));
			},
			[this](baseLib::BinaryStream& _s, uint32_t) -> std::optional<uint32_t>
			{
				const auto name = _s.readString();
				const std::lock_guard lock(m_romsMutex);
				for(uint32_t i=0; i<static_cast<uint32_t>(m_roms.size()); ++i)
				{
					if(romName(*m_roms[i]) == name)
						return i;
				}
				return {};
			}});

		m_pauseIdleVoiceDsps = getConfig().getBoolValue(g_configPauseIdleVoiceDsps, true);

		setPatchManager(new PatchManager(*this));
	}

	jucePluginEditorLib::PluginEditorState* NovaAudioProcessor::createEditorState()
	{
		return new NovaEditorState(*this);
	}

	synthLib::Device* NovaAudioProcessor::newDevice(const synthLib::DeviceCreateParams& _params)
	{
		// A missing ROM already throws from the Hardware constructor, so an invalid device here did not finish booting.
		// Destroy it rather than hand it over: the plugin would keep calling its half-built audio pipeline.
		std::unique_ptr<nova::Device> d(new nova::Device(_params));
		if(!d->isValid())
			throw synthLib::DeviceException(synthLib::DeviceError::Unknown, "The firmware did not finish booting in time.\n\nThis can happen when the computer is very busy while the plugin starts, or when the ROM does not match the device. Reload the plugin to try again.");
		return d.release();
	}

	void NovaAudioProcessor::getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const
	{
		Processor::getRemoteDeviceParams(_params);

		if(const auto* rom = getSelectedRom())
		{
			_params.romData = rom->data();
			_params.romName = rom->filename();
		}

		if(!m_pauseIdleVoiceDsps)
			_params.customData |= nova::Device::CustomDataRunIdleVoiceDsps;
	}

	void NovaAudioProcessor::setPauseIdleVoiceDsps(const bool _enabled)
	{
		m_pauseIdleVoiceDsps = _enabled;

		getConfig().setValue(g_configPauseIdleVoiceDsps, _enabled);
		getConfig().saveIfNeeded();

		// takes effect at once, a device on a DSPBridge server gets it when it is created again
		if(auto* d = dynamic_cast<nova::Device*>(m_device.get()))
			d->setPauseIdleVoiceDsps(_enabled);
	}

	pluginLib::Controller* NovaAudioProcessor::createController()
	{
		return new novaJucePlugin::Controller(*this);
	}

	const nova::Rom* NovaAudioProcessor::getRom(const uint32_t _index) const
	{
		const std::lock_guard lock(m_romsMutex);
		return _index < m_roms.size() ? m_roms[_index].get() : nullptr;
	}

	std::vector<std::string> NovaAudioProcessor::findNewFirmwareImages()
	{
		std::vector<std::string> names;

		for(auto& rom : nova::RomLoader::findRoms())
		{
			const auto listed = std::any_of(m_roms.begin(), m_roms.end(), [&rom](const auto& _listed)
			{
				return _listed->filename() == rom.filename();
			});

			if(listed)
				continue;

			names.push_back(romName(rom));

			const std::lock_guard lock(m_romsMutex);
			m_roms.push_back(std::make_unique<const nova::Rom>(std::move(rom)));
		}
		return names;
	}
}

TUS_PLUGIN_ENTRY(novaJucePlugin::NovaAudioProcessor)
