#pragma once

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

#include "baseLib/event.h"

#include "parameterOverlay.h"

namespace Rml
{
	class Element;
}

namespace rmlPlugin
{
	class RmlParameterBinding;
}

namespace juceRmlUi
{
	class RmlComponent;
}

namespace jucePluginEditorLib
{
	class Editor;

	class ParameterOverlays
	{
	public:
		explicit ParameterOverlays(Editor& _editor, rmlPlugin::RmlParameterBinding& _binding, juceRmlUi::RmlComponent& _component);
		~ParameterOverlays();

		bool registerComponent(Rml::Element* _component);

		Editor& getEditor() const { return m_editor; }

		void refreshAll() const;
		void setMidiLearnMode(bool _active);

		ParameterOverlay* findOverlayForParameter(const pluginLib::Parameter* _param);
		void forEachOverlayForParameter(const pluginLib::Parameter* _param, const std::function<void(ParameterOverlay&)>& _func);
		void updateMidiLearnOverlays() const;
		void refreshMidiLearnOverlays() const;

		// The lock/link/midi learn icons are created by a ParameterOverlay but live in the RmlUi
		// tree, where they can be destroyed behind its back - SetInnerRML on their parent does it.
		// Registering them here finds the owner when RmlUi reports that.
		void registerOverlayElement(const Rml::Element* _element, ParameterOverlay* _owner);
		void unregisterOverlayElement(const Rml::Element* _element);

		// A component that was shown has no layout yet to place its icons from. They are added at the end of
		// the frame, from the layout the frame computed, all of them at once: placing each one right away needs
		// a layout update first, and every icon added dirties the layout again, so a page with many icons made
		// that many full layouts of the document.
		void refreshAfterLayout(const Rml::Element* _component);

	private:
		void onBind(pluginLib::Parameter* _param, Rml::Element* _elem);
		void onUnbind(pluginLib::Parameter* _param, Rml::Element* _elem);
		void onElementDestroyed(Rml::Element* _elem);
		void onPostUpdate();

		ParameterOverlay* getOverlay(const Rml::Element* _comp);

		Editor& m_editor;
		rmlPlugin::RmlParameterBinding& m_binding;

		std::map<const Rml::Element*, std::unique_ptr<ParameterOverlay>> m_overlays;
		std::unordered_map<const Rml::Element*, ParameterOverlay*> m_overlayElementOwners;
		std::set<const Rml::Element*> m_pendingRefresh;

		juceRmlUi::RmlComponent& m_component;
		baseLib::EventListener<juceRmlUi::RmlComponent*> m_onPostUpdate;

		size_t m_onBindListenerId;
		size_t m_onUnbindListenerId;
		size_t m_onElementDestroyedListenerId;
	};
}
