#include "mqXphormMap.h"

#include <algorithm>
#include <cmath>

#include "mqController.h"
#include "mqEditor.h"
#include "mqXphorm.h"

#include "jucePluginLib/parameter.h"

#include "juceRmlPlugin/rmlParameterBinding.h"

#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemButton.h"
#include "juceRmlUi/rmlElemValue.h"
#include "juceRmlUi/rmlEventListener.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/ElementUtilities.h"

namespace mqJucePlugin
{
	XphormMap::XphormMap(Editor& _editor, Xphorm& _xphorm)
		: m_controller(_editor.getMqController())
		, m_xphorm(_xphorm)
	{
		const auto* binding = _editor.getRmlParameterBinding();
		const auto part = m_controller.getCurrentPart();

		for (const auto& desc : m_controller.getParameterDescriptions().getDescriptions())
		{
			const auto* param = m_controller.getParameter(desc.name, part);

			if (!param || !Xphorm::isBlended(*param))
				continue;

			std::vector<Rml::Element*> elems;
			binding->getElementsForParameter(elems, param, false);

			for (auto* elem : elems)
			{
				if (elem->GetTagName() == "knob")
					m_pointers.push_back({elem, nullptr, desc.name});
			}
		}

		_editor.findChildren(m_mapButtons, "btXphormMap");

		for (auto* bt : m_mapButtons)
			juceRmlUi::EventListener::AddClick(bt, [this] { setEnabled(!m_enabled); });

		if (auto* btInit = _editor.findChild("btXphormInit", false))
			juceRmlUi::EventListener::AddClick(btInit, [this] { m_xphorm.initTarget(m_controller.getCurrentPart()); });

		m_targetName = _editor.findChild("xphormTargetName", false);

		// after every update, by then a knob that the parameters hide or show has been laid out anew
		m_onPostUpdate.set(_editor.getRmlComponent()->evPostUpdate, [this](juceRmlUi::RmlComponent*)
		{
			update();
		});

		setEnabled(false);
	}

	XphormMap::~XphormMap() = default;

	void XphormMap::setEnabled(const bool _enabled)
	{
		m_enabled = _enabled;
		m_initTriedPart = -1;

		// the buttons toggle themselves when clicked, show the state instead
		for (auto* bt : m_mapButtons)
			juceRmlUi::ElemButton::setChecked(bt, _enabled);
	}

	void XphormMap::update()
	{
		const auto part = m_controller.getCurrentPart();
		const auto* mode = m_controller.getParameter("XphormMode", part);
		const bool blending = mode && mode->getUnnormalizedValue() != 0;

		if (m_targetName)
		{
			if (const auto name = m_xphorm.getTargetName(part); name != m_targetNameShown)
			{
				m_targetNameShown = name;
				m_targetName->SetInnerRML(Rml::StringUtilities::EncodeRml(name));
			}
		}

		if (!m_enabled && !blending)
		{
			if (!m_anyShown)
				return;

			for (auto& p : m_pointers)
			{
				if (p.shown)
					p.pointer->SetClass("on", false);
				p.shown = false;
			}
			m_anyShown = false;
			return;
		}

		// a sound that does not blend starts with a copy of itself, with every pointer on its knob
		if (m_xphorm.hasOwnTarget(part))
		{
			m_initTriedPart = -1;
		}
		else if (m_enabled && !blending && m_initTriedPart != part)
		{
			m_initTriedPart = part;
			m_xphorm.initTarget(part);
		}

		m_anyShown = false;

		for (size_t i = 0; i < m_pointers.size(); ++i)
		{
			auto& p = m_pointers[i];

			const auto* param = m_controller.getParameter(p.param, part);
			const auto target = param && p.knob->IsVisible(true) ? m_xphorm.getValue(part, *param) : -1;
			const auto value = param ? param->getUnnormalizedValue() : 0;
			const auto show = target >= 0 && (m_enabled || target != value);

			if (show && !p.pointer)
				createPointer(i);

			if (!p.pointer)
				continue;

			if (show != p.shown)
			{
				p.pointer->SetClass("on", show);
				p.shown = show;
			}

			if (!show)
				continue;

			m_anyShown = true;

			if (p.editable != m_enabled)
			{
				p.pointer->SetClass("edit", m_enabled);
				p.editable = m_enabled;
			}

			// on the knob, which may move when the parameters show or hide other controls
			const auto dpRatio = Rml::ElementUtilities::GetDensityIndependentPixelRatio(p.knob);

			auto place = [&](float& _last, const float _value, const Rml::PropertyId _id)
			{
				if (std::abs(_last - _value) < 0.01f)
					return;
				_last = _value;
				p.pointer->SetProperty(_id, Rml::Property(_value, Rml::Unit::DP));
			};

			place(p.left, p.knob->GetOffsetLeft() / dpRatio, Rml::PropertyId::Left);
			place(p.top, p.knob->GetOffsetTop() / dpRatio, Rml::PropertyId::Top);
			place(p.width, p.knob->GetOffsetWidth() / dpRatio, Rml::PropertyId::Width);
			place(p.height, p.knob->GetOffsetHeight() / dpRatio, Rml::PropertyId::Height);

			// a double click takes the pointer onto the knob, the parameter does not change then
			auto* pointer = dynamic_cast<juceRmlUi::ElemValue*>(p.pointer);
			const auto& range = param->getDescription().range;

			m_updating = true;
			pointer->setMinValue(static_cast<float>(range.getStart()));
			pointer->setMaxValue(static_cast<float>(range.getEnd()));
			pointer->setStepSize(static_cast<float>(param->getDescription().step));	// octaves move in steps of 12
			pointer->setDefaultValue(static_cast<float>(value));
			pointer->setValue(static_cast<float>(target), false);
			m_updating = false;
		}
	}

	void XphormMap::createPointer(const size_t _index)
	{
		auto& p = m_pointers[_index];

		// placed relative to what the knob is placed relative to
		auto* parent = p.knob->GetOffsetParent();

		if (!parent)
			return;

		auto elem = p.knob->GetOwnerDocument()->CreateElement("knob");

		if (!dynamic_cast<juceRmlUi::ElemValue*>(elem.get()))
			return;

		elem->SetClass("xphormPointer", true);

		p.pointer = parent->AppendChild(std::move(elem));

		juceRmlUi::EventListener::Add(p.pointer, Rml::EventId::Change, [this, _index](Rml::Event&)
		{
			onPointerChanged(m_pointers[_index]);
		});
	}

	void XphormMap::onPointerChanged(const Pointer& _pointer) const
	{
		if (!m_enabled || m_updating)
			return;

		const auto part = m_controller.getCurrentPart();
		const auto* param = m_controller.getParameter(_pointer.param, part);

		if (!param)
			return;

		const auto value = static_cast<int>(std::lround(juceRmlUi::ElemValue::getValue(_pointer.pointer)));

		m_xphorm.setValue(part, *param, static_cast<uint8_t>(std::clamp(value, 0, 127)));
	}
}
