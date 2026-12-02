#include "sxxLcd.h"

#include "sxxController.h"

#include "sxxLib/frontPanel.h"

#include <optional>
#include "sxxLcdSmall.h"
#include "sxxPluginProcessor.h"

#include "hardwareLib/lcdfonts.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlInplaceEditor.h"
#include "juceRmlUi/rmlInterfaces.h"

#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

#include <algorithm>

namespace sxxJucePlugin
{
	namespace
	{
		// The firmware's own PROGRAM digit font, the same table in the SRV-330, SDE-330 and SDX-330 ROMs
		constexpr uint8_t g_programDigits[10][8] =
		{
			{0x1f, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1f, 0x00},
			{0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00},
			{0x1f, 0x01, 0x01, 0x1f, 0x10, 0x10, 0x1f, 0x00},
			{0x1f, 0x01, 0x01, 0x1f, 0x01, 0x01, 0x1f, 0x00},
			{0x11, 0x11, 0x11, 0x1f, 0x01, 0x01, 0x01, 0x00},
			{0x1f, 0x10, 0x10, 0x1f, 0x01, 0x01, 0x1f, 0x00},
			{0x1f, 0x10, 0x10, 0x1f, 0x11, 0x11, 0x1f, 0x00},
			{0x1f, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00},
			{0x1f, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x1f, 0x00},
			{0x1f, 0x11, 0x11, 0x1f, 0x01, 0x01, 0x1f, 0x00},
		};

		bool isDigit(const std::array<uint8_t, 64>& _cgRam, const size_t _char, const uint8_t _digit)
		{
			return std::equal(std::begin(g_programDigits[_digit]), std::end(g_programDigits[_digit]), _cgRam.begin() + _char * 8);
		}

		void setDigit(std::array<uint8_t, 64>& _cgRam, const size_t _char, const uint8_t _digit)
		{
			std::copy(std::begin(g_programDigits[_digit]), std::end(g_programDigits[_digit]), _cgRam.begin() + _char * 8);
		}
	}

	SxxLcd::SxxLcd(Rml::Element* _parent, SxxLcdSmall* _lcdSmall, Processor& _processor)
		: Lcd(_parent, 17, 2), m_lcdSmall(_lcdSmall), m_rmlComponent(juceRmlUi::RmlComponent::fromElement(_parent))
		, m_processor(_processor)
	{
		if (auto* doc = getElement()->GetOwnerDocument())
		{
			auto area = doc->CreateElement("div");
			area->SetProperty(Rml::PropertyId::Position, Rml::Style::Position::Absolute);
			area->SetId("lcdPatchNameArea");
			area->SetClass("lcdPatchName", true);
			m_patchNameArea = getElement()->AppendChild(std::move(area));
		}

		juceRmlUi::EventListener::Add(getElement(), Rml::EventId::Dblclick, [this](const Rml::Event&)
		{
			renamePatch();
		});

		// The listeners redraw both displays, which the render thread reads: each takes the RmlUi access lock
		auto& transport = m_processor.getController().getFrontPanel();

		m_onLcdCgRam.set(transport.evLcdCgRam, [this](const std::array<uint8_t, synthLib::fp::g_cgRamSize>& _cgRam)
		{
			std::optional<juceRmlUi::RmlInterfaces::ScopedAccess> access;
			if (m_rmlComponent)
				access.emplace(*m_rmlComponent);
			setCgRam(_cgRam);
			m_firmwareCgRam = _cgRam;
			updateProgramDigits();
		});

		m_onProgramChanged.set(m_processor.evDisplayProgramChanged, [this]
		{
			if (!m_rmlComponent)
			{
				updateProgramDigits();
				return;
			}
			juceRmlUi::RmlInterfaces::ScopedAccess access(*m_rmlComponent);
			updateProgramDigits();
		});

		m_onLcdText.set(transport.evLcdText, [this](const uint32_t& _cols, const uint32_t& _rows, const std::vector<uint8_t>& _cells)
		{
			using namespace sxxLib::frontPanel;
			if (_cols != LcdCols || _rows != LcdRows)
				return;

			std::optional<juceRmlUi::RmlInterfaces::ScopedAccess> access;
			if (m_rmlComponent)
				access.emplace(*m_rmlComponent);

			m_lcdSmall->setText({0,1,2});

			// the first three columns are the PROGRAM digits of the small display
			std::vector<uint8_t> text;
			for (uint32_t row = 0; row < LcdRows; ++row)
				text.insert(text.end(), _cells.begin() + row * LcdCols + 3, _cells.begin() + (row + 1) * LcdCols);
			setText(text);
		});
	}

	void SxxLcd::updateProgramDigits()
	{
		auto cgRam = m_firmwareCgRam;

		const auto number = m_processor.getDisplayProgramNumber();

		if (number >= 0 && number < 1000 && isDigit(cgRam, 0, 1) && isDigit(cgRam, 1, 0) && isDigit(cgRam, 2, 0))
		{
			setDigit(cgRam, 0, static_cast<uint8_t>(number / 100));
			setDigit(cgRam, 1, static_cast<uint8_t>(number / 10 % 10));
			setDigit(cgRam, 2, static_cast<uint8_t>(number % 10));
		}

		m_lcdSmall->setCgRam(cgRam);
	}

	const uint8_t* SxxLcd::getCharacterData(uint8_t _character) const
	{
		return hwLib::getCharacterData(_character);
	}

	void SxxLcd::onClicked()
	{
		// a click does nothing, a double click renames the patch
	}

	void SxxLcd::renamePatch()
	{
		auto* controller = dynamic_cast<Controller*>(&m_processor.getController());
		if (!controller)
			return;

		// The editor is a child of the display, so its own clicks reach the display too. A second editor would take
		// the focus from the first one, which closes it
		Rml::ElementList inputs;
		getElement()->GetElementsByTagName(inputs, "input");
		if (!inputs.empty())
			return;

		auto* parent = m_patchNameArea ? m_patchNameArea : getElement();

		// Over the first line, character for character: as high as a character, the letters as far apart as the
		// display's columns. The HD44780 face is one character cell to the em, its letters advance 0.86 em
		if (m_patchNameArea)
		{
			const auto first = getCharArea(0, 0);
			const auto last = getCharArea(16, 0);
			const auto pitch = getCharArea(1, 0).getX() - first.getX();
			const auto size = getElement()->GetBox().GetSize(Rml::BoxArea::Content);

			const auto pct = [](const float _f) { return Rml::Property(_f * 100.0f, Rml::Unit::PERCENT); };
			m_patchNameArea->SetProperty(Rml::PropertyId::Left, pct(first.getX()));
			m_patchNameArea->SetProperty(Rml::PropertyId::Top, pct(first.getY()));
			m_patchNameArea->SetProperty(Rml::PropertyId::Width, pct(last.getRight() - first.getX()));
			m_patchNameArea->SetProperty(Rml::PropertyId::Height, pct(first.getHeight()));

			const auto fontSize = first.getHeight() * size.y;
			m_patchNameArea->SetProperty(Rml::PropertyId::FontSize, Rml::Property(fontSize, Rml::Unit::PX));
			m_patchNameArea->SetProperty(Rml::PropertyId::LineHeight, Rml::Property(fontSize, Rml::Unit::PX));
			m_patchNameArea->SetProperty(Rml::PropertyId::LetterSpacing, Rml::Property(pitch * size.x - 0.86f * fontSize, Rml::Unit::PX));
		}

		// the unit pads the name to 17 characters, selected they would light the whole line
		auto name = controller->getPatchName();
		while (!name.empty() && name.back() == ' ')
			name.pop_back();

		new juceRmlUi::InplaceEditor(parent, name, [controller](const std::string& _name)
		{
			controller->setPatchName(_name);
		});

		// the input's own line height would leave the letters off the row
		Rml::ElementList editors;
		parent->GetElementsByTagName(editors, "input");
		for (auto* input : editors)
			input->SetProperty(Rml::PropertyId::LineHeight, Rml::Property(1.0f, Rml::Unit::NUMBER));
	}
}
