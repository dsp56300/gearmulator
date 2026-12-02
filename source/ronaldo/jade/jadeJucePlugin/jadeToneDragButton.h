#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "juceRmlUi/rmlDragData.h"
#include "juceRmlUi/rmlDragSource.h"
#include "juceRmlUi/rmlDragTarget.h"

namespace Rml
{
	class Element;
	class Event;
}

namespace jadeJucePlugin
{
	class Editor;

	// Drag payload: the source tone index (0..3).
	struct ToneDragData : juceRmlUi::DragData
	{
		explicit ToneDragData(const uint32_t _tone) : tone(_tone) {}
		uint32_t tone;
	};

	// Dropping a tone tab on another opens the tone-copy menu.
	class ToneDragButton : juceRmlUi::DragSource, juceRmlUi::DragTarget
	{
	public:
		ToneDragButton(Rml::Element* _button, Editor& _editor, uint32_t _tone);

		bool canDrop(const Rml::Event& _event, const DragSource* _source) override;
		void drop(const Rml::Event& _event, const DragSource* _source, const juceRmlUi::DragData* _data) override;
		std::unique_ptr<juceRmlUi::DragData> createDragData() override;

	private:
		Rml::Element* tipElement() const;
		void showTip(uint32_t _sourceTone);
		void hideTip() const;

		Rml::Element* m_button;
		Editor& m_editor;
		uint32_t m_tone;
	};
}
