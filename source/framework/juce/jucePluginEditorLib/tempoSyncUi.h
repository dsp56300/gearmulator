#pragma once
#include <memory>
#include "baseLib/event.h"
#include "juceRmlUi/rmlEventListener.h"

namespace pluginLib { class TempoSync; }
namespace juceRmlUi { class RmlComponent; }
namespace jucePluginEditorLib
{
	class Editor;
	class TempoSyncUi
	{
	public:
		TempoSyncUi(Editor& _editor, pluginLib::TempoSync& _sync);
		~TempoSyncUi();
	private:
		void event(Rml::Event& _event);
		void refresh();
		Editor& m_editor;
		pluginLib::TempoSync& m_sync;
		juceRmlUi::ScopedListener m_mouseDown, m_drag, m_wheel, m_doubleClick;
		baseLib::EventListener<juceRmlUi::RmlComponent*> m_update;
		std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
	};
}
