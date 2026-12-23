#include "rmlLuaControls.h"

#include "rmlPluginContext.h"
#include "juceRmlUi/juceRmlComponent.h"
#include "juceRmlUi/rmlElemComboBox.h"

#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Lua/IncludeLua.h"
#include "RmlUi/Lua/Interpreter.h"

namespace rmlPlugin
{
	LuaControls::LuaControls(lua_State* _lua, RmlPluginContext& _context) : m_lua(_lua), m_context(_context)
	{
		static const luaL_Reg api[] = {{"bind", bind}, {"options", options}, {"selectTab", selectTab},
			{"requestFrame",
				[](lua_State* _state)
				{
					auto& controls = self(_state);
					const auto delay = luaL_optinteger(_state, 1, 0);
					luaL_argcheck(_state, delay >= 0 && delay <= INT_MAX, 1, "invalid delay");
					if (!delay)
						controls.requestFrame();
					else
					{
						const auto due = juce::Time::getMillisecondCounterHiRes() + delay;
						if (!controls.isTimerRunning() || due < controls.m_wakeup)
						{
							controls.m_wakeup = due;
							controls.startTimer(int(delay));
						}
					}
					return 0;
				}},
			{nullptr, nullptr}};
		lua_newtable(m_lua);
		lua_pushlightuserdata(m_lua, this);
		luaL_setfuncs(m_lua, api, 1);
		lua_setglobal(m_lua, "controls");
	}

	LuaControls& LuaControls::self(lua_State* _lua)
	{
		return *static_cast<LuaControls*>(lua_touserdata(_lua, lua_upvalueindex(1)));
	}

	Rml::Element* LuaControls::element() const
	{
		const auto* id = luaL_checkstring(m_lua, 1);
		auto* doc = m_context.getParameterBinding().getRmlComponent().getDocument();
		auto* result = doc ? doc->GetElementById(id) : nullptr;
		if (!result)
			luaL_error(m_lua, "Unknown control: %s", id);
		return result;
	}

	int LuaControls::bind(lua_State* _lua)
	{
		auto& binding = self(_lua).m_context.getParameterBinding();
		auto& controller = binding.getController();
		auto* element = self(_lua).element();
		const auto* name = luaL_checkstring(_lua, 2);
		const auto part = luaL_optinteger(_lua, 3, RmlParameterBinding::CurrentPart);
		const auto actual = part == RmlParameterBinding::CurrentPart ? controller.getCurrentPart() : part;
		luaL_argcheck(_lua, actual >= 0 && actual < controller.getPartCount(), 3, "invalid part");
		if (!controller.getParameter(name, uint8_t(actual)))
			return luaL_error(_lua, "Unknown parameter: %s", name);
		binding.bind(*element, name, uint8_t(part));
		return 0;
	}

	int LuaControls::options(lua_State* _lua)
	{
		auto* combo = dynamic_cast<juceRmlUi::ElemComboBox*>(self(_lua).element());
		luaL_argcheck(_lua, combo, 1, "expected a combo");
		luaL_checktype(_lua, 2, LUA_TTABLE);
		const auto count = lua_rawlen(_lua, 2);
		// Validate before allocating. A Lua argument error leaves the C++ stack via longjmp.
		for (size_t i = 0; i < count; ++i)
		{
			lua_rawgeti(_lua, 2, i + 1);
			if (lua_istable(_lua, -1))
			{
				lua_rawgeti(_lua, -1, 1);
				lua_rawgeti(_lua, -2, 2);
				luaL_checkstring(_lua, -2);
				luaL_checkinteger(_lua, -1);
				lua_pop(_lua, 2);
			}
			else
				luaL_checkstring(_lua, -1);
			lua_pop(_lua, 1);
		}
		std::vector<juceRmlUi::ElemComboBox::Entry> entries;
		entries.reserve(count);
		for (size_t i = 0; i < count; ++i)
		{
			lua_rawgeti(_lua, 2, i + 1);
			if (lua_istable(_lua, -1))
			{
				lua_rawgeti(_lua, -1, 1);
				lua_rawgeti(_lua, -2, 2);
				entries.push_back({lua_tostring(_lua, -2), int(lua_tointeger(_lua, -1))});
				lua_pop(_lua, 2);
			}
			else
				entries.push_back({lua_tostring(_lua, -1), int(i)});
			lua_pop(_lua, 1);
		}
		// Updating choices must never clamp a live parameter and write back to the synth.
		auto& binding = self(_lua).m_context.getParameterBinding();
		combo->setEntries(entries, binding.getParameterForElement(combo) == nullptr);
		return 0;
	}

	int LuaControls::selectTab(lua_State* _lua)
	{
		lua_pushboolean(_lua, self(_lua).m_context.selectTabWithElement(self(_lua).element()));
		return 1;
	}

	void LuaControls::requestFrame()
	{
		if (m_dirty)
			return;
		m_dirty = true;
		m_context.getParameterBinding().getRmlComponent().enqueueUpdate(0);
	}

	void LuaControls::timerCallback()
	{
		stopTimer();
		requestFrame();
	}

	void LuaControls::invoke(const char* _callback)
	{
		lua_getglobal(m_lua, "controls");
		if (lua_istable(m_lua, -1))
		{
			lua_getfield(m_lua, -1, _callback);
			if (lua_isfunction(m_lua, -1))
			{
				lua_pushnumber(m_lua, juce::Time::getMillisecondCounterHiRes());
				Rml::Lua::Interpreter::ExecuteCall(m_lua, 1, 0);
			}
			else
				lua_pop(m_lua, 1);
		}
		lua_pop(m_lua, 1);
	}

	void LuaControls::update()
	{
		if (!m_ready && m_context.getParameterBinding().getRmlComponent().getDocument())
		{
			m_ready = true;
			invoke("onReady");
		}
		if (m_ready && m_dirty)
		{
			m_dirty = false;
			invoke("onFrame");
		}
	}
} // namespace rmlPlugin
