#pragma once

#include "ol3sLib/rom.h"

#include "jucePluginEditorLib/pluginProcessor.h"

namespace ol3sJucePlugin
{
	class Ol3sProcessor : public jucePluginEditorLib::Processor
	{
	public:
		Ol3sProcessor();

		jucePluginEditorLib::PluginEditorState* createEditorState() override;
		synthLib::Device*                       newDevice(const synthLib::DeviceCreateParams& _params) override;
		void                                    getRemoteDeviceParams(synthLib::DeviceCreateParams& _params) const override;
		pluginLib::Controller*                  createController() override;

		double getTailLengthSeconds() const override;

		const boss::Rom& getSelectedRom() const;
		const auto&      getRoms() const { return m_roms; }

	protected:
		uint32_t getDefaultLatencyBlocks() override;

	private:
		std::vector<std::string> findNewFirmwareImages() override;

		// Found again by a reboot while there is none. Read on the message thread: by the reboot that creates the
		// device, and by the controller and the editor, which take what they need from it
		std::vector<boss::Rom> m_roms;

		JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Ol3sProcessor)
	};
}
