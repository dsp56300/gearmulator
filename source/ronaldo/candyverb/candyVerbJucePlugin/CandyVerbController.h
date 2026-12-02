#pragma once

#include <atomic>

#include "jucePluginLib/controller.h"

namespace candyVerbLib
{
	class Patch;
	namespace sysex
	{
		struct Parameters;
	}
}

namespace candyVerbJucePlugin
{
	class CandyVerbProcessor;

	// Every host parameter is one function of the virtual patch (candyVerbLib/patch.h, same index). Edits go to
	// the device as emulator-only SysEx and the device reports the values the firmware clamped. The knobs are the
	// truth for saving, and a loaded state is read from the device directly: the device only works while the host
	// processes audio.
	class CandyVerbController final : public pluginLib::Controller
	{
	public:
		explicit CandyVerbController(CandyVerbProcessor& _processor);
		uint8_t getPartCount() const override { return 1; }
		void sendParameterChange(const pluginLib::Parameter& _parameter, pluginLib::ParamValue _value,
			pluginLib::Parameter::Origin _origin) override;
		bool parseSysexMessage(const pluginLib::SysEx& _sysex, synthLib::MidiEventSource _source) override;
		void onStateLoaded() override;
		std::vector<uint8_t> getPartsForMidiChannel(uint8_t) override { return {0}; }

		// Lit input LEDs, 0..6 from -20 up to +6, as the device last reported.
		uint8_t getInputMeterLeds() const { return m_inputMeterLeds; }

		// A memory of the unit into the knobs and the device (Patch::recall).
		void recallMemory(const candyVerbLib::sysex::Parameters& _memory);
		// The knobs, edits not yet at the device included: what the plugin saves.
		candyVerbLib::Patch snapshot() const;

	private:
		void applyPatch(const candyVerbLib::Patch& _patch) const;
		void setFromDevice(uint8_t _index, int _value) const;

		std::atomic<uint8_t> m_inputMeterLeds{0};
	};
}
