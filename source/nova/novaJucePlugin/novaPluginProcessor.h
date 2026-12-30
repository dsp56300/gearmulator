#pragma once

#include <memory>
#include <mutex>

#include "jucePluginEditorLib/pluginProcessor.h"

#include "novaLib/novarom.h"

namespace novaJucePlugin
{
	class NovaAudioProcessor : public jucePluginEditorLib::Processor
	{
	public:
	    NovaAudioProcessor();

	    jucePluginEditorLib::PluginEditorState* createEditorState() override;
	    synthLib::Device* newDevice(const synthLib::DeviceCreateParams& _params) override;
		void getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;

	    pluginLib::Controller* createController() override;

		// The ROM the device runs, of the firmware images of the processor, see getFirmwareIndex()
		const nova::Rom* getSelectedRom() const
		{
			return getRom(getFirmwareIndex());
		}

		// Voice DSPs without a voice to play stand still. A setting of the computer (config), not of the project
		bool isPauseIdleVoiceDspsEnabled() const { return m_pauseIdleVoiceDsps; }
		void setPauseIdleVoiceDsps(bool _enabled);

	private:
		const nova::Rom* getRom(uint32_t _index) const;
		std::vector<std::string> findNewFirmwareImages() override;

		// Append only, each ROM in an allocation of its own: the loader thread of the patch manager uses the selected
		// one while a reboot appends the ROMs it found
		std::vector<std::unique_ptr<const nova::Rom>> m_roms;
		mutable std::mutex m_romsMutex;

		bool m_pauseIdleVoiceDsps = true;

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(NovaAudioProcessor)
	};
}
