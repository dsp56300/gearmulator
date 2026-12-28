#pragma once

#include <string>
#include <vector>

#include "baseLib/event.h"

namespace juceRmlUi
{
	class RmlComponent;
}

namespace Rml
{
	class Element;
}

namespace mqJucePlugin
{
	class Controller;
	class Editor;
	class Xphorm;

	/*	The Xphorm map: the knob of every parameter that the Q blends gets a second pointer at the value that the sound
		blends toward. While the map is on, the pointers are dragged to edit that sound and the knobs are out of reach.
		With the map off, a pointer shows where its knob goes while Xphorm is on, wherever that is not the knob itself.

		The pointers are laid over the knobs at run time, a skin only styles them (class xphormPointer). The map is
		switched with any element with the id btXphormMap, btXphormInit makes the target a copy of the sound.
		An element with the id xphormTargetName shows the name of the sound that the current part blends toward.
	*/
	class XphormMap
	{
	public:
		XphormMap(Editor& _editor, Xphorm& _xphorm);
		~XphormMap();

		XphormMap(const XphormMap&) = delete;
		XphormMap(XphormMap&&) = delete;
		XphormMap& operator=(const XphormMap&) = delete;
		XphormMap& operator=(XphormMap&&) = delete;

	private:
		struct Pointer
		{
			Rml::Element* knob = nullptr;
			Rml::Element* pointer = nullptr;	// created once the knob has been laid out
			std::string param;

			// what was written last, nothing is written while it stays the same
			bool shown = false;
			bool editable = false;
			float left = -1.0f;
			float top = -1.0f;
			float width = -1.0f;
			float height = -1.0f;
		};

		void setEnabled(bool _enabled);
		void update();
		void createPointer(size_t _index);
		void onPointerChanged(const Pointer& _pointer) const;

		Controller& m_controller;
		Xphorm& m_xphorm;

		std::vector<Pointer> m_pointers;
		std::vector<Rml::Element*> m_mapButtons;
		Rml::Element* m_targetName = nullptr;
		std::string m_targetNameShown;
		bool m_enabled = false;
		bool m_anyShown = false;
		bool m_updating = false;	// a range change re-sets a pointer's value with a change event, which is not an edit
		int m_initTriedPart = -1;	// a failed initialization is not repeated on every update

		baseLib::EventListener<juceRmlUi::RmlComponent*> m_onPostUpdate;
	};
}
