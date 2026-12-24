#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "baseLib/event.h"

namespace Rml { class Element; }

namespace rmlPlugin { class RmlParameterBinding; }

namespace pluginLib { class Controller; }

namespace novaJucePlugin
{
	class Controller;

	class NovaModMatrix
	{
	public:
		NovaModMatrix(Controller& _controller, rmlPlugin::RmlParameterBinding& _binding, Rml::Element& _root);
		~NovaModMatrix();

		NovaModMatrix(NovaModMatrix&&) = delete;
		NovaModMatrix(const NovaModMatrix&) = delete;
		NovaModMatrix& operator=(NovaModMatrix&&) = delete;
		NovaModMatrix& operator=(const NovaModMatrix&) = delete;

	private:
		void onSelectionChanged();
		void updateKnobBindings();
		void setRadioState(const std::string& _id, bool _checked);

		std::string buildParamName() const;      // per-source modulation amount (Osc+Source+Dest) -> Depth knob
		std::string buildBaseParamName() const;  // destination base value (Osc+Dest) -> Level knob

		Controller& m_controller;
		rmlPlugin::RmlParameterBinding& m_binding;
		Rml::Element& m_root;

		// Current selection indices
		uint8_t m_selectedOsc = 0;		// 0-5: Osc1-3, Ring1x3, Ring2x3, Noise
		uint8_t m_selectedSource = 0;	// 0-4: Env2, Env3, LFO1, LFO2, Wheel
		uint8_t m_selectedDest = 0;		// 0-4: Mix, Pitch, Width, Sync, Hard

		Rml::Element* m_knobLevel = nullptr;
		Rml::Element* m_knobDepth = nullptr;

		baseLib::EventListener<uint8_t> m_onPartChanged;
	};
}
