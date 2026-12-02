#pragma once

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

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
	// Multi-tone editing for the tone tabs. Plain-click a tab = PRIMARY (the
	// active tone, full green); shift-click toggles a SECONDARY (dimmed green). While
	// secondaries are selected, editing the primary tone applies the SAME DELTA to each
	// secondary's matching parameter via the framework's parameter links (primary =
	// source; delta-only, clamped per target). Links are runtime-only and torn down on
	// every selection change and when this object dies, so nothing leaks into the state.
	class ToneMultiEdit
	{
	public:
		ToneMultiEdit(pluginLib::Controller& _controller, const std::array<Rml::Element*, 4>& _tabs);
		~ToneMultiEdit();

		ToneMultiEdit(const ToneMultiEdit&) = delete;
		ToneMultiEdit& operator=(const ToneMultiEdit&) = delete;

	private:
		// Capture-phase Click on the tab bar (the tabs' common ancestor, so StopPropagation
		// fires before the event reaches a tab and the TabGroup never switches):
		// shift toggles the clicked tab as a secondary and swallows the event; a plain
		// click sets the new primary and clears the secondaries (letting the switch).
		void onBarClick(Rml::Event& _event);

		void rebuildLinks();          // tear down, then link primary(source) -> each secondary(target)
		void clearLinks();            // remove every link we created
		void updateStyle() const;     // (dim-green) .toneSecondary class on the secondary tabs

		pluginLib::Controller& m_controller;
		std::array<Rml::Element*, 4> m_tabs;
		uint32_t m_primary = 0;                       // active tone (0..3)
		std::set<uint32_t> m_secondary;               // shift-selected followers
		std::vector<std::string> m_suffixes;          // param names minus the "ToneA" prefix
		std::vector<std::pair<pluginLib::Parameter*, pluginLib::Parameter*>> m_links;
	};
}
