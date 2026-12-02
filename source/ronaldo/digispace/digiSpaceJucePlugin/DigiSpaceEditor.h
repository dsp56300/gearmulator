#pragma once

#include <array>
#include <memory>
#include "jucePluginEditorLib/tempoSyncUi.h"

#include "jucePluginEditorLib/led.h"
#include "jucePluginEditorLib/pluginEditor.h"

namespace digiSpaceJucePlugin
{
	// Knobs and the mode buttons bind to the parameters, and the knobs a mode fixes dim with data-class on
	// Mode_value in the skin. The editor only drives the input meter LEDs.
	class DigiSpaceEditor final : public jucePluginEditorLib::Editor
	{
	public:
		DigiSpaceEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin);
		~DigiSpaceEditor() override;
		void create() override;
		bool supportsParameterTooltips() const override { return false; }
		bool useCompactSettings() const override { return true; }

	private:
		std::unique_ptr<jucePluginEditorLib::TempoSyncUi> m_tempoUi;
		std::array<std::unique_ptr<jucePluginEditorLib::Led>, 6> m_meterLeds;
	};
}
