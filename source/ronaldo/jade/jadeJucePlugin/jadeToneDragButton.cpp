#include "jadeToneDragButton.h"

#include "JadeEditor.h"
#include "juce_events/juce_events.h"
#include "juceRmlUi/rmlEventListener.h"
#include "juceRmlUi/rmlHelper.h"
#include "RmlUi/Core/Element.h"
#include "RmlUi/Core/ElementDocument.h"

namespace jadeJucePlugin
{
	ToneDragButton::ToneDragButton(Rml::Element* _button, Editor& _editor, const uint32_t _tone)
		: m_button(_button), m_editor(_editor), m_tone(_tone)
	{
		DragSource::init(_button);
		DragTarget::init(_button);
		setAllowLocations(false, false);
		_button->SetProperty(Rml::PropertyId::Drag, Rml::Style::Drag::Clone);

		// while a tone is over this one, a tip above it says what a drop does
		juceRmlUi::EventListener::Add(_button, Rml::EventId::Dragover, [this](const Rml::Event& _event)
		{
			if (_event.GetTargetElement() != _event.GetCurrentElement())
				return;
			const auto* source = juceRmlUi::helper::getDragSource(_event);
			const auto* dd = source && !source->isCancelled() ? dynamic_cast<const ToneDragData*>(source->getDragData()) : nullptr;
			if (dd && dd->tone != m_tone)
				showTip(dd->tone);
		});
		juceRmlUi::EventListener::Add(_button, Rml::EventId::Dragout, [this](const Rml::Event& _event)
		{
			if (_event.GetTargetElement() == _event.GetCurrentElement())
				hideTip();
		});
		juceRmlUi::EventListener::Add(_button, Rml::EventId::Dragdrop, [this](const Rml::Event&) { hideTip(); });
		juceRmlUi::EventListener::Add(_button, Rml::EventId::Dragend, [this](const Rml::Event&) { hideTip(); });
	}

	// One tip per document, made on first use; the skin styles #toneDragTip.
	Rml::Element* ToneDragButton::tipElement() const
	{
		auto* doc = m_button->GetOwnerDocument();
		if (!doc)
			return nullptr;
		if (auto* tip = doc->GetElementById("toneDragTip"))
			return tip;
		auto tip = doc->CreateElement("div");
		tip->SetId("toneDragTip");
		tip->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
		return doc->AppendChild(std::move(tip));
	}

	void ToneDragButton::showTip(const uint32_t _sourceTone)
	{
		auto* tip = tipElement();
		if (!tip)
			return;
		constexpr const char* letters = "ABCD";
		tip->SetInnerRML(std::string("Copy Tone ") + letters[_sourceTone & 3] + " into Tone " + letters[m_tone & 3]);

		// centred above this tone, the skin's transform moves it up by its own height
		const auto pos = m_button->GetAbsoluteOffset(Rml::BoxArea::Border);
		const auto size = m_button->GetBox().GetSize(Rml::BoxArea::Border);
		tip->SetProperty(Rml::PropertyId::Left, Rml::Property(pos.x + size.x * 0.5f, Rml::Unit::PX));
		tip->SetProperty(Rml::PropertyId::Top, Rml::Property(pos.y, Rml::Unit::PX));
		tip->RemoveProperty(Rml::PropertyId::Display);
	}

	void ToneDragButton::hideTip() const
	{
		if (auto* tip = m_button->GetOwnerDocument() ? m_button->GetOwnerDocument()->GetElementById("toneDragTip") : nullptr)
			tip->SetProperty(Rml::PropertyId::Display, Rml::Style::Display::None);
	}

	bool ToneDragButton::canDrop(const Rml::Event&, const DragSource* _source)
	{
		const auto* dd = _source ? dynamic_cast<const ToneDragData*>(_source->getDragData()) : nullptr;
		return dd != nullptr && dd->tone != m_tone;
	}

	void ToneDragButton::drop(const Rml::Event& _event, const DragSource*, const juceRmlUi::DragData* _data)
	{
		const auto* dd = dynamic_cast<const ToneDragData*>(_data);
		if (!dd || dd->tone == m_tone)
			return;

		// What to copy is chosen from a menu at the drop point, once the drop
		// has finished
		const Rml::Vector2f pos(_event.GetParameter("mouse_x", 0.0f), _event.GetParameter("mouse_y", 0.0f));
		juce::MessageManager::callAsync([editor = &m_editor, alive = m_editor.aliveFlag(), source = dd->tone, target = m_tone, button = m_button, pos]
		{
			if (*alive)
				editor->openToneCopyMenu(source, target, button, pos);
		});
	}

	std::unique_ptr<juceRmlUi::DragData> ToneDragButton::createDragData()
	{
		return std::make_unique<ToneDragData>(m_tone);
	}
}
