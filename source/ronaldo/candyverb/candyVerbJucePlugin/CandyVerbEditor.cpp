#include "CandyVerbEditor.h"

#include "CandyVerbController.h"
#include "CandyVerbProcessor.h"

#include "jucePluginEditorLib/pluginProcessor.h"

namespace candyVerbJucePlugin
{
	CandyVerbEditor::CandyVerbEditor(jucePluginEditorLib::Processor& _processor, const jucePluginEditorLib::Skin& _skin)
		: Editor(_processor, _skin)
	{
	}

	CandyVerbEditor::~CandyVerbEditor() = default;

	void CandyVerbEditor::create()
	{
		Editor::create();
		m_tempoUi = std::make_unique<jucePluginEditorLib::TempoSyncUi>(*this,
			static_cast<CandyVerbProcessor&>(getProcessor()).tempoSync());

		// meterLed0 is -20, meterLed5 is +6; each is the lit overlay of its LED.
		auto& controller = static_cast<CandyVerbController&>(getProcessor().getController());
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
