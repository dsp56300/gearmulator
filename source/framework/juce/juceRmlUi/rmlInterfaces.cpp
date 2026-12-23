#include "rmlInterfaces.h"

#include <mutex>

#include "juceRmlComponent.h"

#include "rmlElemButton.h"
#include "rmlElemCanvas.h"
#include "rmlElemComboBox.h"
#include "rmlElemKnob.h"
#include "rmlElemList.h"
#include "rmlElemListEntry.h"
#include "rmlElemSplitter.h"
#include "rmlElemStrokes.h"
#include "rmlElemTree.h"
#include "rmlElemTreeNode.h"
#include "rmlInstancers.h"
#include "rmlLuaCanvas.h"
#include "rmlLuaStrokes.h"
#include "rmlSystemFonts.h"

#include "RmlUi/Core/Core.h"
#include "RmlUi/Core/Factory.h"
#include "RmlUi/Core/PropertyDefinition.h"
#include "RmlUi/Core/StyleSheetSpecification.h"
#include "RmlUi/Lua/Lua.h"

namespace juceRmlUi
{
	namespace
	{
		GenericInstancers<ElemButton, ElemCanvas, ElemComboBox, ElemKnob, ElemList, ElemListEntry, ElemSplitter, ElemStrokes, ElemTree, ElemTreeNode> g_instancers
		                 ("button",   "canvas",   "combo",      "knob",   "list",   "listentry",   "splitter"  , "strokes",   "tree",   "treenode"  );

		template<size_t... I>
		void registerOne(Rml::Factory& _factory, std::index_sequence<I...>)
		{
			using Tuple = decltype(g_instancers)::MyTypes;
			(_factory.RegisterElementInstancer(g_instancers.getName<I>(), &RmlInterfaces::getInstancer<std::tuple_element_t<I, Tuple>>()), ...);
		}

		void registerInstancers(Rml::Factory& _factory)
		{
			using T = decltype(g_instancers)::MyTypes;
			constexpr size_t numInstancers = std::tuple_size_v<T>;
			registerOne(_factory, std::make_index_sequence<numInstancers>{});
		}
	}

	RmlInterfaces::ScopedAccess::ScopedAccess(RmlComponent& _component): m_rmlInterfaces(_component.getInterfaces())
	{
		m_rmlInterfaces.attach(&_component);
	}

	RmlInterfaces::ScopedAccess::ScopedAccess(RmlInterfaces& _interfaces) : m_rmlInterfaces(_interfaces)
	{
		m_rmlInterfaces.attach(nullptr);
	}

	RmlInterfaces::RmlInterfaces(DataProvider& _dataProvider)
		: m_systemInterface(m_coreInstance)
		, m_fontEngineInterface(m_coreInstance)
		, m_fileInterface(m_coreInstance, _dataProvider)
	{
		ScopedAccess access(*this);

		Rml::Initialise(m_coreInstance);
		Rml::Lua::Initialise(m_coreInstance);
		registerCanvasLua(m_coreInstance.lua_state);
		registerStrokesLua(m_coreInstance.lua_state);

		Rml::SetSystemInterface(m_coreInstance, &m_systemInterface);
		Rml::SetFontEngineInterface(m_coreInstance, &m_fontEngineInterface);
		Rml::SetFileInterface(m_coreInstance, &m_fileInterface);

		auto& sss = *m_coreInstance.styleSheetSpecification;

		// button style elements
		sss.RegisterProperty("isToggle", "1", false).AddParser("number");
		sss.RegisterProperty("valueOn", "1", false).AddParser("number");
		sss.RegisterProperty("valueOff", "-1", false).AddParser("number");

		// knob style elements
		sss.RegisterProperty("frames", "128", false).AddParser("number");
		sss.RegisterProperty("speed", "0.01", false).AddParser("number");
		sss.RegisterProperty("spriteprefix", "frame", false).AddParser("string");
		sss.RegisterProperty("speedScaleShift", "0.1", false).AddParser("number");
		sss.RegisterProperty("speedScaleCtrl", "0.2", false).AddParser("number");
		sss.RegisterProperty("speedScaleAlt", "0.5", false).AddParser("number");

		// lcd style elements. Skins may still set these as attributes, an attribute wins over the
		// property. Declaring them as properties as well lets a color theme override them.
		sss.RegisterProperty("lcdBackgroundColor", "", false).AddParser("string");
		sss.RegisterProperty("lcdTextColor", "", false).AddParser("string");

		// menu style elements
		sss.RegisterProperty("items-per-column", "16", false).AddParser("number");
		sss.RegisterProperty("min-text-scale", "1", false).AddParser("number");

		// tree style elements
		sss.RegisterProperty("indent-margin-left", "0", false).AddParser("length");
		sss.RegisterProperty("indent-padding-left", "0", false).AddParser("length");

		// strokes
		sss.RegisterProperty("stroke-width", "2dp", false).AddParser("length");
		sss.RegisterProperty("stroke-outline-width", "0dp", false).AddParser("length");
		sss.RegisterProperty("stroke-outline-color", "#000000", false).AddParser("color");
		sss.RegisterProperty("stroke-image", "", false).AddParser("string");

		registerInstancers(*m_coreInstance.factory);
	}

	RmlInterfaces::~RmlInterfaces()
	{
		ScopedAccess access(*this);

		Rml::Shutdown(m_coreInstance);
	}

	void RmlInterfaces::attach(RmlComponent* _component)
	{
		m_accessMutex.lock();
	}

	void RmlInterfaces::detach()
	{
		m_accessMutex.unlock();
	}

	void RmlInterfaces::loadSystemFallbackFonts()
	{
		if (m_systemFallbackFontsLoaded)
			return;
		m_systemFallbackFontsLoaded = true;
		m_systemFallbackFonts = systemFonts::loadFallbackFaces(m_coreInstance);
	}

	template <typename T> Rml::ElementInstancerGeneric<T>& RmlInterfaces::getInstancer()
	{
		return g_instancers.getInstancer<T>();
	}
}
