#include "novaLcd.h"

#include "novaController.h"

#include "jucePluginLib/pluginVersion.h"

#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlInplaceEditor.h"

#include "RmlUi/Core/Element.h"

#include <cstdio>
#include <cstring>

namespace
{
	// Convert the compiler build date (__DATE__ form "Mmm DD YYYY", e.g. "Jun 19 2026" or "Jun  9 2026")
	// to "YYYY.MM.DD".
	std::string buildDateYmd()
	{
		const auto d = pluginLib::Version::getVersionDate();
		if(d.size() < 11)
			return d;
		static constexpr char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
		int m = 1;
		for(int i=0; i<12; ++i)
		{
			if(d.compare(0, 3, months + i * 3, 3) == 0)
			{
				m = i + 1;
				break;
			}
		}
		auto day = d.substr(4, 2);
		if(day[0] == ' ')
			day[0] = '0';
		char mm[3];
		(void)snprintf(mm, sizeof(mm), "%02d", m);
		return d.substr(7, 4) + '.' + mm + '.' + day;
	}
}

namespace novaJucePlugin
{
	NovaLcd::NovaLcd(Controller& _controller, Rml::Element* _parent)
		: jucePluginEditorLib::Lcd(_parent, 22, 2)
		, m_controller(_controller)
	{
		m_currentText.resize(44, ' ');

		m_onLcdChanged.set(_controller.evLcdChanged, [this](const std::array<char, 44>& _data)
		{
			m_currentText.assign(_data.begin(), _data.end());
			updateText();
		});

		// Double-click the LCD to rename the current performance / program.
		juceRmlUi::EventListener::Add(getElement(), Rml::EventId::Dblclick, [this](Rml::Event& _event)
		{
			_event.StopPropagation();
			renameCurrent();
		});
	}

	bool NovaLcd::getOverrideText(std::vector<std::string>& _lines)
	{
		// Splash shown on an LCD click (22x2): a wink, then the build version + date.
		_lines.emplace_back("To infinity & beyond!");
		_lines.emplace_back("v" + pluginLib::Version::getVersionString() + " - " + buildDateYmd());
		return true;
	}

	void NovaLcd::renameCurrent()
	{
		if(m_controller.isPerformanceMode())
		{
			new juceRmlUi::InplaceEditor(getElement(), m_controller.getPerformanceName(),
				[this](const std::string& _newName)
				{
					m_controller.setPerformanceName(_newName);
				});
		}
		else
		{
			const auto part = m_controller.getCurrentPart();
			new juceRmlUi::InplaceEditor(getElement(), m_controller.getProgramName(part),
				[this, part](const std::string& _newName)
				{
					m_controller.setProgramName(part, _newName);
				});
		}
	}

	NovaLcd::~NovaLcd() = default;

	void NovaLcd::setCurrentParameter(const std::string& _name, const std::string& _value)
	{
		m_paramName = _name;
		m_paramValue = _value;
		updateText();
	}

	void NovaLcd::updateText()
	{
		std::vector<uint8_t> text(m_currentText);

		if(!m_paramName.empty() && !m_paramValue.empty())
		{
			const auto overlay = " [" + m_paramName + " " + m_paramValue + "]";

			// right-align against the right edge of the second line; if the overlay is too
			// long, keep the value (right side) visible and truncate the name on the left
			const auto len = std::min(overlay.size(), static_cast<size_t>(22));
			memcpy(text.data() + text.size() - len, overlay.c_str() + overlay.size() - len, len);
		}

		setText(text);
	}
}
