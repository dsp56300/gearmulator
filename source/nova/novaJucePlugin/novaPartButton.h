#pragma once

#include "jucePluginEditorLib/partbutton.h"

namespace novaJucePlugin
{
	class Editor;
	class Parts;

	// A part button for Nova: the toggle that selects the active performance part, and (reused) the per-part
	// program-name field. Inherits the base PartButton drag/drop + clipboard copy/paste of patches between
	// parts and from the patch browser. Selection and drops are only meaningful in performance mode, see
	// Controller::isPartEnabled.
	class NovaPartButton : public jucePluginEditorLib::PartButton
	{
	public:
		NovaPartButton(Rml::Element* _button, Editor& _editor, Parts& _parts);

		void onClick(Rml::Event& _event) override;

	private:
		Parts& m_parts;
	};
}
