#pragma once

#include <atomic>

#include "jucePluginLib/controller.h"

namespace digiSpaceLib
{
	class Patch;
}

namespace digiSpaceJucePlugin
{
	class DigiSpaceProcessor;

	// Every host parameter is one entry of the virtual patch (digiSpaceLib/patch.h, same index). Edits go to
	// the device as emulator-only SysEx. The knobs are the truth for saving, and a loaded state is read from the
	// device directly: the device only works while the host processes audio.
	class DigiSpaceController final : public pluginLib::Controller
	{
	public:
		explicit DigiSpaceController(DigiSpaceProcessor& _processor);
		uint8_t getPartCount() const override { return 1; }
		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value,
			pluginLib::Parameter::Origin _origin) override;
		bool parseSysexMessage(const pluginLib::SysEx& _sysex, synthLib::MidiEventSource _source) override;
		void onStateLoaded() override;
		std::vector<uint8_t> getPartsForMidiChannel(uint8_t) override { return {0}; }

		// Lit input LEDs, 0..6 from -6 up to +12, as the device last reported.
		uint8_t getInputMeterLeds() const { return m_inputMeterLeds; }

		// The knobs, edits not yet at the device included: what the plugin saves.
		digiSpaceLib::Patch snapshot() const;
		void recallMemory(const digiSpaceLib::Patch& _patch);

	private:
		void applyPatch(const digiSpaceLib::Patch& _patch) const;
		void setFromDevice(uint8_t _index, int _value) const;

		std::atomic<uint8_t> m_inputMeterLeds{0};
	};
}
