#pragma once

#include <juce_events/juce_events.h>

struct lua_State;

namespace Rml
{
	class Element;
}

namespace rmlPlugin
{
	class RmlPluginContext;

	class LuaControls final : private juce::Timer
	{
	public:
		LuaControls(lua_State* _lua, RmlPluginContext& _context);
		~LuaControls() override { stopTimer(); }

		void update();
		void requestFrame();

	private:
		static LuaControls& self(lua_State* _lua);
		static int bind(lua_State* _lua);
		static int options(lua_State* _lua);
		static int selectTab(lua_State* _lua);
		Rml::Element* element() const;
		void invoke(const char* _callback);
		void timerCallback() override;

		lua_State* const m_lua;
		RmlPluginContext& m_context;
		bool m_ready = false;
		bool m_dirty = false;
		double m_wakeup = 0;
	};
} // namespace rmlPlugin
