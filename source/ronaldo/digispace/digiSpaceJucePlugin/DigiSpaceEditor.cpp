#include "DigiSpaceEditor.h"

#include "DigiSpaceController.h"
#include "DigiSpaceProcessor.h"

#include "jucePluginEditorLib/pluginProcessor.h"

namespace digiSpaceJucePlugin
{
	DigiSpaceEditor::DigiSpaceEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: Editor(_processor, _skin)
	{
	}

	DigiSpaceEditor::~DigiSpaceEditor() = default;

	void DigiSpaceEditor::create()
	{
		Editor::create();
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this,
			static_cast<DigiSpaceProcessor&>(getProcessor()).tempoSync());

		// meterLed0 is -6, meterLed5 is +12; each is the lit overlay of its LED.
		auto& controller = static_cast<DigiSpaceController&>(getProcessor().getController());
		for (size_t i = 0; i < m_meterLeds.size(); ++i)
		{
			auto* lit = findChild("meterLed" + std::to_string(i), false);
			if (!lit)
				continue;
			m_meterLeds[i] = std::make_unique<jucePluginEditorLib::Led>(*this, lit);
			m_meterLeds[i]->setSourceCallback([&controller, i]
			{
				return controller.getInputMeterLeds() > i ? 1.0f : 0.0f;
			});
		}
	}
}
