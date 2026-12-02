#pragma once

#include <array>
#include <memory>
#include "jucePluginEditorLib/tempoSyncUi.h"

#include "jucePluginEditorLib/led.h"
#include "jucePluginEditorLib/pluginEditor.h"

namespace candyVerbJucePlugin
{
	// Knobs and combos bind to the parameters, and the sections that depend on the algorithm switch with
	// data-if on Algorithm_value in the skin. The editor only drives the input meter LEDs.
	class CandyVerbEditor final : public jucePluginEditorLib::Editor
	{
	public:
		CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~CandyVerbEditor() override;
		void create() override;
		bool supportsParameterTooltips() const override { return false; }
		bool useCompactSettings() const override { return true; }

	private:
		std::unique_ptr<jucePluginEditorLib::TempoSyncUi> m_tempoUi;
		std::array<std::unique_ptr<jucePluginEditorLib::Led>, 6> m_meterLeds;
	};
}
