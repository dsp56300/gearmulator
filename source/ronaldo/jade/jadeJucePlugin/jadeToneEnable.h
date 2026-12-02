#pragma once

#include <array>
#include <cstdint>

#include "baseLib/event.h"

namespace Rml
{
	class Element;
	class Event;
}

namespace pluginLib
{
	class Controller;
	class Parameter;
}

namespace jadeJucePlugin
{
	// Jade keeps the four tone enables in ONE parameter, PatchLayerTone, as a
	// 4-bit mask (bit 0 = tone A), so a per-tone toggle is a read-modify-write
	// of that mask. JadeEdit exposes
	// them as dots inside its tabs; the hardware skins expose four separate ON
	// controls. Double-clicking the adjacent wide tone row solos/restores it, and
	// so does double-clicking a tone card of jadeBeely's editor (solo cards).
	// Mirror buttons are further ON buttons for the same bits elsewhere in the
	// skin (jadeBeely's QUICK TONE EDIT): they toggle and light like the tab dots
	// but do not dim a parent.
	class ToneEnable
	{
	public:
		ToneEnable(pluginLib::Controller& _controller, const std::array<Rml::Element*, 4>& _buttons,
			const std::array<Rml::Element*, 4>& _rowSwitches, const std::array<Rml::Element*, 4>& _soloRows,
			const std::array<Rml::Element*, 4>& _mirrorButtons, const std::array<Rml::Element*, 4>& _soloCards = {});

		ToneEnable(const ToneEnable&) = delete;
		ToneEnable& operator=(const ToneEnable&) = delete;

	private:
		void toggle(uint32_t _tone, Rml::Event& _event);
		void toggleSolo(uint32_t _tone, Rml::Event& _event);
		void updateStyle() const;

		pluginLib::Controller& m_controller;
		std::array<Rml::Element*, 4> m_buttons;
		std::array<Rml::Element*, 4> m_mirrorButtons;
		pluginLib::Parameter* m_layerTone = nullptr;
		baseLib::EventListener<pluginLib::Parameter*> m_layerToneListener;
		int m_soloTone = -1;
		uint32_t m_preSoloMask = 0;
		// juce::Value dispatches its listener asynchronously, so a scoped flag
		// around setUnnormalizedValueNotifyingHost() would be gone before the
		// callback arrives. Keep the expected mask until that callback consumes it.
		int m_pendingOwnMask = -1;
	};
}
