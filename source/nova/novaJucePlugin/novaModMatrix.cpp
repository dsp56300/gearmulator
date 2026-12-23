#include "novaModMatrix.h"

#include "novaController.h"

#include "juceRmlPlugin/rmlParameterBinding.h"
#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlEventListener.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

#include <cstdio>

namespace novaJucePlugin
{
	static constexpr const char* g_oscIds[] = {"modOsc1", "modOsc2", "modOsc3", "modNoise", "modRing1", "modRing2"};
	static constexpr const char* g_srcIds[] = {"modSrcEnv2", "modSrcEnv3", "modSrcLFO1", "modSrcLFO2", "modSrcWh"};
	static constexpr const char* g_dstIds[] = {"modDestMix", "modDestPitch", "modDestWidth", "modDestSync", "modDestHard"};

	// Parameter name lookup table: [osc][source][dest] -> param name suffix after osc prefix
	// Some use "ModKnob" prefix (NRPN), others are direct CCs with [Dest][Source] naming.
	// Osc 0-2 = Osc1-3, entries are: [src=Env2/Env3/LFO1/LFO2/Wh][dst=Mix/Pitch/Width/Sync/Hard]
	static constexpr const char* g_oscModNames[5][5] =
	{
		// Env2:  direct CCs for all destinations
		{"MixEnv2",              "PitchEnv2",              "WidthEnv2",              "SyncEnv2",              "SoftenEnv2"},
		// Env3:  ModKnob for Mix/Width/Sync/Hard, direct CC for Pitch
		{"ModKnobEnv3Mix",       "PitchEnv3",              "ModKnobEnv3Width",       "ModKnobEnv3Sync",       "ModKnobEnv3Hardness"},
		// LFO1:  ModKnob for Mix/Hard, direct CC for Pitch/Width/Sync
		{"ModKnobLFO1Mix",       "PitchLFO1",              "WidthLFO1",              "SyncLFO1",              "ModKnobLFO1Hardness"},
		// LFO2:  ModKnob for Mix/Pitch/Sync/Hard, direct CC for Width
		{"ModKnobLFO2Mix",       "ModKnobLFO2Pitch",       "WidthLFO2",              "ModKnobLFO2Sync",       "ModKnobLFO2Hardness"},
		// Wh:    ModKnob for all destinations
		{"ModKnobWhMix",         "ModKnobWhPitch",         "ModKnobWhWidth",         "ModKnobWhSync",         "ModKnobWhHardness"},
	};

	// Noise mod names: [src][dst] — only Mix and Hardness exist
	static constexpr const char* g_noiseModNames[5][5] =
	{
		{"NoiseMixEnv2",               nullptr,  nullptr,  nullptr,  "NoiseModKnobEnv2Hardness"},
		{"NoiseModKnobEnv3Mix",        nullptr,  nullptr,  nullptr,  "NoiseModKnobEnv3Hardness"},
		{"NoiseModKnobLFO1Mix",        nullptr,  nullptr,  nullptr,  "NoiseModKnobLFO1Hardness"},
		{"NoiseModKnobLFO2Mix",        nullptr,  nullptr,  nullptr,  "NoiseModKnobLFO2Hardness"},
		{"NoiseModKnobWhMix",          nullptr,  nullptr,  nullptr,  "NoiseModKnobWhHardness"},
	};

	// Ring mod names: [src] — only Mix destination, full param name (no osc prefix)
	static constexpr const char* g_ringModNames[2][5] =
	{
		// Ring 1x3
		{"ModKnobEnv2Mix1x3", "ModKnobEnv3Mix1x3", "ModKnobLFO1Mix1x3", "ModKnobLFO2Mix1x3", "ModKnobWhMix1x3"},
		// Ring 2x3
		{"ModKnobEnv2Mix2x3", "ModKnobEnv3Mix2x3", "ModKnobLFO1Mix2x3", "ModKnobLFO2Mix2x3", "ModKnobWhMix2x3"},
	};

	NovaModMatrix::NovaModMatrix(Controller& _controller, rmlPlugin::RmlParameterBinding& _binding, Rml::Element& _root)
		: m_controller(_controller)
		, m_binding(_binding)
		, m_root(_root)
	{
		m_knobLevel = _root.GetElementById("modLevel");
		m_knobDepth = _root.GetElementById("modDepth");

		// Wire osc select radio buttons
		for(uint8_t i = 0; i < std::size(g_oscIds); ++i)
		{
			if(auto* el = _root.GetElementById(g_oscIds[i]))
			{
				juceRmlUi::EventListener::AddClick(el, [this, i]
				{
					m_selectedOsc = i;
					onSelectionChanged();
				});
			}
		}

		// Wire source select radio buttons
		for(uint8_t i = 0; i < std::size(g_srcIds); ++i)
		{
			if(auto* el = _root.GetElementById(g_srcIds[i]))
			{
				juceRmlUi::EventListener::AddClick(el, [this, i]
				{
					m_selectedSource = i;
					onSelectionChanged();
				});
			}
		}

		// Wire destination select radio buttons
		for(uint8_t i = 0; i < std::size(g_dstIds); ++i)
		{
			if(auto* el = _root.GetElementById(g_dstIds[i]))
			{
				juceRmlUi::EventListener::AddClick(el, [this, i]
				{
					m_selectedDest = i;
					onSelectionChanged();
				});
			}
		}

		// Listen for part changes to rebind
		m_onPartChanged.set(_controller.onCurrentPartChanged, [this](const uint8_t&)
		{
			updateKnobBindings();
		});

		// Set initial selection
		onSelectionChanged();
	}

	NovaModMatrix::~NovaModMatrix() = default;

	std::string NovaModMatrix::buildParamName() const
	{
		const auto src = m_selectedSource;
		const auto dst = m_selectedDest;

		if(m_selectedOsc <= 2)
		{
			// Osc1-3: prefix + lookup
			const auto* suffix = g_oscModNames[src][dst];
			if(!suffix)
				return {};
			char buf[128];
			snprintf(buf, sizeof(buf), "Osc%d%s", m_selectedOsc + 1, suffix);
			return buf;
		}

		if(m_selectedOsc == 3)
		{
			// Noise: full name in table
			const auto* name = g_noiseModNames[src][dst];
			return name ? name : std::string{};
		}

		// Ring 1x3 / 2x3: only Mix destination, full name in table
		const auto* name = g_ringModNames[m_selectedOsc - 4][src];
		return name ? name : std::string{};
	}

	std::string NovaModMatrix::buildBaseParamName() const
	{
		const auto dst = m_selectedDest;	// 0-4: Mix, Pitch, Width, Sync, Hard

		if(m_selectedOsc <= 2)
		{
			// Osc1-3: each destination has a base value. Pitch has no static base param, so it uses the
			// manual-knob pitch offset (the always-present "Man" knob) as its base.
			static constexpr const char* suffix[5] = {"MixLevel", "ManKnobPitch", "PulseWidth", "Sync", "Soften"};
			char buf[64];
			snprintf(buf, sizeof(buf), "Osc%d%s", m_selectedOsc + 1, suffix[dst]);
			return buf;
		}

		if(m_selectedOsc == 3)
		{
			// Noise has only Mix and Hardness destinations.
			if(dst == 0)	return "NoiseMixLevel";
			if(dst == 4)	return "NoiseSoften";
			return {};
		}

		// Ring 1x3 / 2x3: only the Mix destination has a base level.
		if(dst == 0)
			return m_selectedOsc == 4 ? "RingMod1x3MixLevel" : "RingMod2x3MixLevel";
		return {};
	}

	void NovaModMatrix::onSelectionChanged()
	{
		// Update radio button states
		for(uint8_t i = 0; i < std::size(g_oscIds); ++i)
			setRadioState(g_oscIds[i], i == m_selectedOsc);
		for(uint8_t i = 0; i < std::size(g_srcIds); ++i)
			setRadioState(g_srcIds[i], i == m_selectedSource);
		for(uint8_t i = 0; i < std::size(g_dstIds); ++i)
			setRadioState(g_dstIds[i], i == m_selectedDest);

		updateKnobBindings();
	}

	void NovaModMatrix::updateKnobBindings()
	{
		const auto part = m_controller.getCurrentPart();

		// Level knob: the selected destination's base value (depends on Osc + Dest only).
		if(m_knobLevel)
		{
			m_binding.unbind(*m_knobLevel);
			const auto baseName = buildBaseParamName();
			if(!baseName.empty())
				m_binding.bind(*m_knobLevel, baseName, part);
		}

		// Depth knob: how much the selected Source modulates that destination (Osc + Source + Dest).
		if(m_knobDepth)
		{
			m_binding.unbind(*m_knobDepth);
			const auto modName = buildParamName();
			if(!modName.empty())
				m_binding.bind(*m_knobDepth, modName, part);
		}
	}

	void NovaModMatrix::setRadioState(const std::string& _id, const bool _checked)
	{
		if(auto* el = m_root.GetElementById(_id))
			juceRmlUi::ElemButton::setChecked(el, _checked);
	}
}
