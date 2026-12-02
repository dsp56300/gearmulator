#include "Ol3sLcd.h"

#include "Ol3sController.h"

#include "ol3sLib/frontPanel.h"

#include "hardwareLib/lcdfonts.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Element.h"

namespace ol3sJucePlugin
{
	Ol3sLcd::Ol3sLcd(Ol3sController& _controller, juceRmlUi::RmlComponent& _rmlComponent, Rml::Element* _parent)
		: Lcd(_parent, boss::frontPanel::LcdCols, boss::frontPanel::LcdRows)
		, m_controller(_controller)
		, m_rmlComponent(_rmlComponent)
	{
		// The listeners redraw the display, which the render thread reads: each takes the RmlUi access lock
		auto& transport = m_controller.getFrontPanel();

		m_onLcdText.set(transport.evLcdText, [this](const uint32_t& _cols, const uint32_t& _rows, const std::vector<uint8_t>& _cells)
		{
			if (_cols != boss::frontPanel::LcdCols || _rows != boss::frontPanel::LcdRows)
				return;
			juceRmlUi::RmlInterfaces::ScopedAccess access(m_rmlComponent);
			setText(_cells);
		});

		m_onLcdCgRam.set(transport.evLcdCgRam, [this](const std::array<uint8_t, synthLib::fp::g_cgRamSize>& _cgRam)
		{
			juceRmlUi::RmlInterfaces::ScopedAccess access(m_rmlComponent);
			setCgRam(_cgRam);
		});

		m_onLcdCursor.set(transport.evLcdCursor, [this](const int32_t& _column, const int32_t& _row, const uint8_t& _flags)
		{
			juceRmlUi::RmlInterfaces::ScopedAccess access(m_rmlComponent);
			setCursor((_flags & synthLib::fp::LcdCursorDisplayOn) != 0, (_flags & synthLib::fp::LcdCursorOn) != 0,
				(_flags & synthLib::fp::LcdCursorBlinking) != 0, _column, _row);
		});

		m_onProduct.set(transport.evProduct, [this](const uint8_t& _type, const synthLib::SysexBuffer& _frame)
		{
			uint8_t mode;
			if (_type == static_cast<uint8_t>(boss::frontPanel::TypePanelMode) && boss::frontPanel::readPanelMode(mode, _frame))
				m_playScreen = (mode & boss::frontPanel::PanelModePlayScreen) != 0;
		});
	}

	const uint8_t* Ol3sLcd::getCharacterData(uint8_t _character) const
	{
		return hwLib::getCharacterData(_character);
	}

	void Ol3sLcd::onClicked()
	{
		// The framework's default — flash getOverrideText() over the display for
		// a few seconds — is not wanted here; the click renames the patch
		// instead. Only on the play screen though: that is the one screen whose
		// name the LCD is showing, and the only state in which the firmware
		// accepts a name write without the panel being forced back there first.
		if (!m_playScreen)
			return;

		// The editor is a child of this canvas, so a click inside it bubbles back
		// up here. Without this guard that spawns a second editor, whose Focus()
		// blurs and destroys the first one before RmlUi gets to run the click's
		// default action - the caret placement is lost and the new editor comes up
		// with the whole name selected, on every single click. Bail out while one
		// is open and the click stays with the input, where it belongs.
		Rml::ElementList inputs;
		getElement()->GetElementsByTagName(inputs, "input");
		if (!inputs.empty())
			return;

		new juceRmlUi::InplaceEditor(getElement(), m_controller.getPatchName(),
			[this](const std::string& _newName)
			{
				m_controller.setPatchName(_newName);
			});
	}
}
