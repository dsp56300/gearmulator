#include "novaPartButton.h"

#include "novaEditor.h"
#include "novaParts.h"

namespace novaJucePlugin
{
	NovaPartButton::NovaPartButton(Rml::Element* _button, Editor& _editor, Parts& _parts)
		: jucePluginEditorLib::PartButton(_button, _editor)
		, m_parts(_parts)
	{
	}

	void NovaPartButton::onClick(Rml::Event&)
	{
		m_parts.selectPart(getPart());
	}
}
