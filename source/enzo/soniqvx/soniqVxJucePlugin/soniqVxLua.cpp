#include "soniqVxEditor.h"
#include "soniqVxController.h"
#include "soniqVxPluginProcessor.h"
#include "soniqVxLib/firmware.h"
#include "soniqVxLib/soniqVxParams.h"

#include "juceRmlPlugin/rmlParameterBinding.h"
#include "juceRmlUi/rmlElemComboBox.h"
#include "juceRmlUi/rmlMenu.h"
#include "RmlUi/Core/Context.h"
#include "RmlUi/Core/CoreInstance.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/Elements/ElementFormControlInput.h"
#include "RmlUi/Lua/IncludeLua.h"

namespace soniqVxJucePlugin
{
    namespace
    {
        Editor& editor(lua_State* l)
        {
            return *static_cast<Editor*>(lua_touserdata(l, lua_upvalueindex(1)));
        }

        int integer(lua_State* l, int index, int maximum, int minimum = 0)
        {
            const auto v = luaL_checkinteger(l, index);
            luaL_argcheck(l, v >= minimum && v <= maximum, index, "out of range");
            return static_cast<int>(v);
        }

        int voice(lua_State* l, int index)
        {
            return integer(l, index, soniqVxLib::kVoiceCount - 1);
        }

        template<typename Range>
        void pushArray(lua_State* l, const Range& data)
        {
            lua_createtable(l, static_cast<int>(data.size()), 0);
            int i = 0;
            for (const auto value : data)
            {
                lua_pushinteger(l, value);
                lua_rawseti(l, -2, ++i);
            }
        }

        void field(lua_State* l, const char* name, int value)
        {
            lua_pushinteger(l, value);
            lua_setfield(l, -2, name);
        }

        int drumField(lua_State* l, const char* name, int maximum, int minimum = 0)
        {
            lua_getfield(l, -1, name);
            const auto result = integer(l, -1, maximum, minimum);
            lua_pop(l, 1);
            return result;
        }
    }

    void Editor::onRmlContextCreated(juceRmlUi::RmlComponent& component, Rml::Context& context)
    {
        jucePluginEditorLib::Editor::onRmlContextCreated(component, context);
        auto* state = context.GetCoreInstance().lua_state;
        if (!state)
            return;

        static const luaL_Reg api[] = {
            {"state", [](lua_State* l)
            {
                const auto& e = editor(l);
                lua_pushinteger(l, e.m_programRevision);
                lua_pushinteger(l, static_cast<int>(e.m_controller.programMode()));
                lua_pushinteger(l, e.m_controller.voiceCount());
                lua_pushinteger(l, e.m_keyRevision);
                lua_pushinteger(l, e.m_controller.lastKey());
                lua_pushinteger(l, e.m_controller.getPatchSelect());
                return 6;
            }},
            {"capabilities", [](lua_State* l)
            {
                const auto* fw = static_cast<const AudioPluginAudioProcessor&>(editor(l).getProcessor()).getSelectedRom().getFirmware();
                lua_newtable(l);
                lua_pushstring(l, fw ? soniqVxLib::getModelName(fw->traits.model) : "");
                lua_setfield(l, -2, "model");
                field(l, "waveCount", fw ? fw->waveCount : soniqVxLib::params::waveClassStart.back());
                field(l, "effectCount", fw ? fw->effectCount : static_cast<int>(soniqVxLib::EffectType::Count));
                field(l, "drumClass", tables::drumClass);
                field(l, "drumWave", tables::drumWave);
                pushArray(l, soniqVxLib::params::waveClassStart);
                lua_setfield(l, -2, "waveStarts");
                return 1;
            }},
            {"switchMode", [](lua_State* l)
            {
                auto& e = editor(l);
                const auto mode = static_cast<tables::Mode>(integer(l, 2, 2));
                luaL_checktype(l, 3, LUA_TBOOLEAN);
                lua_pushboolean(l, luaL_checkinteger(l, 1) == e.m_programRevision &&
                    e.m_controller.switchProgramMode(mode, lua_toboolean(l, 3)));
                return 1;
            }},
            {"pitches", [](lua_State* l)
            {
                if (lua_isnoneornil(l, 1))
                    pushArray(l, editor(l).m_controller.pitchTable());
                else
                    pushArray(l, tables::preset(static_cast<tables::Tuning>(integer(l, 1, static_cast<int>(tables::Tuning::AllC4))), integer(l, 2, 11)));
                return 1;
            }},
            {"drums", [](lua_State* l)
            {
                const auto& c = editor(l).m_controller;
                const auto map = lua_toboolean(l, 1) ? tables::factoryMap() : c.drumMap();
                lua_createtable(l, static_cast<int>(map.size()), 0);
                int i = 0;
                for (const auto& d : map)
                {
                    lua_createtable(l, 0, 5);
                    field(l, "sound", d.sound);
                    field(l, "route", d.route);
                    field(l, "volume", d.volume);
                    field(l, "pitch", d.pitch);
                    field(l, "pan", d.pan);
                    lua_rawseti(l, -2, ++i);
                }
                pushArray(l, c.drumMasks());
                return 2;
            }},
            {"drumSounds", [](lua_State* l)
            {
                lua_newtable(l);
                for (int i = 0; i < static_cast<int>(tables::drumWaves.size()); ++i)
                {
                    lua_pushstring(l, editor(l).m_controller.drumName(i).c_str());
                    lua_rawseti(l, -2, i + 1);
                }
                return 1;
            }},
            // A delayed gesture or Cancel must never overwrite a newly loaded program.
            {"writeTable", [](lua_State* l)
            {
                auto& e = editor(l);
                luaL_checktype(l, 2, LUA_TTABLE);
                bool ok = false;
                if (luaL_checkinteger(l, 1) == e.m_programRevision)
                {
                    if (e.m_controller.programMode() == tables::Mode::Pitch)
                    {
                        tables::PitchTable values{};
                        luaL_argcheck(l, lua_rawlen(l, 2) == values.size(), 2, "expected 88 pitches");
                        int i = 0;
                        for (auto& v : values)
                        {
                            lua_rawgeti(l, 2, ++i);
                            v = integer(l, -1, tables::maxPitch);
                            lua_pop(l, 1);
                        }
                        ok = e.m_controller.setPitchTable(values);
                    }
                    else if (e.m_controller.programMode() == tables::Mode::Drums)
                    {
                        tables::DrumMap map{};
                        luaL_argcheck(l, lua_rawlen(l, 2) == map.size(), 2, "expected 63 drums");
                        int i = 0;
                        for (auto& d : map)
                        {
                            lua_rawgeti(l, 2, ++i);
                            luaL_checktype(l, -1, LUA_TTABLE);
                            d = {drumField(l, "sound", 63), drumField(l, "route", 7), drumField(l, "volume", 15),
                                 drumField(l, "pitch", 15, -16), drumField(l, "pan", 7)};
                            lua_pop(l, 1);
                        }
                        ok = e.m_controller.setDrumMap(map);
                    }
                }
                lua_pushboolean(l, ok);
                return 1;
            }},
            {"followKeys", [](lua_State* l)
            {
                editor(l).m_followKeys = lua_toboolean(l, 1);
                return 0;
            }},
            {"audition", [](lua_State* l)
            {
                auto& e = editor(l);
                e.stopAudition();
                if (!lua_isnoneornil(l, 1))
                {
                    e.m_playing = integer(l, 1, 127);
                    e.m_controller.auditionKey(e.m_playing, true);
                    e.startTimer(360);
                }
                return 0;
            }},
            {"patchSelect", [](lua_State* l)
            {
                auto& e = editor(l);
                constexpr uint8_t values[] = {soniqVxLib::kPatchSelectNone, soniqVxLib::kPatchSelectRight,
                                              soniqVxLib::kPatchSelectLeft, soniqVxLib::kPatchSelectBoth};
                const auto value = values[integer(l, 1, 3)];
                e.m_controller.sendPatchSelect(value);
                e.m_patchHeld = value != soniqVxLib::kPatchSelectNone;
                return 0;
            }},
            {"selectVoice", [](lua_State* l)
            {
                lua_pushboolean(l, editor(l).m_controller.setCurrentPart(voice(l, 1)));
                return 1;
            }},
            {"linkVoices", [](lua_State* l) { editor(l).linkVoices(integer(l, 1, 63)); return 0; }},
            {"initVoice", [](lua_State* l) { editor(l).m_controller.initVoice(voice(l, 1)); return 0; }},
            {"hasClipboard", [](lua_State* l) { lua_pushboolean(l, !editor(l).m_clipboard.empty()); return 1; }},
            {"copyVoice", [](lua_State* l)
            {
                auto& e = editor(l);
                const int source = voice(l, 1);
                if (source >= e.m_controller.voiceCount())
                    return 0;
                if (lua_isnoneornil(l, 2))
                    e.m_clipboard = e.readVoice(source, 6, 28);
                else
                {
                    const int target = voice(l, 2);
                    const int first = lua_isnoneornil(l, 3) ? 6 : integer(l, 3, 28, 6);
                    const int last = lua_isnoneornil(l, 4) ? 28 : integer(l, 4, 28, first);
                    if (target != source && target < e.m_controller.voiceCount())
                        e.m_controller.applyVoiceParameters(target, e.readVoice(source, first, last));
                }
                return 0;
            }},
            {"pasteVoice", [](lua_State* l)
            {
                auto& e = editor(l);
                if (!e.m_clipboard.empty())
                    e.m_controller.applyVoiceParameters(voice(l, 1), e.m_clipboard);
                return 0;
            }},
            // These operations have no equivalent in the RmlUi Lua bindings.
            {"selectText", [](lua_State* l)
            {
                if (auto* input = editor(l).findChild<Rml::ElementFormControlInput>(luaL_checkstring(l, 1), false))
                {
                    input->Focus(true);
                    input->SetSelectionRange(0, static_cast<int>(input->GetValue().size()));
                }
                return 0;
            }},
            {"limitOptions", [](lua_State* l)
            {
                auto& e = editor(l);
                auto* combo = e.findChild<juceRmlUi::ElemComboBox>(luaL_checkstring(l, 1), false);
                auto* binding = e.getRmlParameterBinding();
                const auto* param = combo && binding ? binding->getParameterForElement(combo) : nullptr;
                if (!param)
                    return 0;
                const auto first = luaL_checkinteger(l, 2);
                const auto last = luaL_checkinteger(l, 3);
                const auto& list = param->getDescription().valueList;
                std::vector<juceRmlUi::ElemComboBox::Entry> entries;
                // Hide unavailable IDs without clamping the host value or reordering the menu.
                if (last >= first)
                    for (int id : list.order)
                        entries.push_back({list.valueToText(id), id, id < first || id > last});
                combo->setFallbackText([](int) { return "--"; });
                combo->setEntries(entries, false);
                combo->setValue(static_cast<float>(param->getUnnormalizedValue()), false);
                return 0;
            }},
            {"menu", [](lua_State* l)
            {
                auto& e = editor(l);
                const auto x = static_cast<float>(luaL_checknumber(l, 1));
                const auto y = static_cast<float>(luaL_checknumber(l, 2));
                luaL_checktype(l, 3, LUA_TTABLE);
                const int disabled = static_cast<int>(luaL_optinteger(l, 4, 0));
                juceRmlUi::Menu menu;
                for (int i = 1; i <= static_cast<int>(lua_rawlen(l, 3)); ++i)
                {
                    lua_rawgeti(l, 3, i);
                    const auto* text = lua_tostring(l, -1);
                    if (!text || !*text)
                        menu.addSeparator();
                    else
                        menu.addEntry(text, i != disabled, false, [&e, i] { e.m_menuChoice = i; e.requestFrame(); });
                    lua_pop(l, 1);
                }
                if (!menu.empty() && e.getDocument())
                    menu.runModal(e.getDocument(), {x, y});
                return 0;
            }},
            {"menuChoice", [](lua_State* l)
            {
                lua_pushinteger(l, std::exchange(editor(l).m_menuChoice, 0));
                return 1;
            }},
            {"vfd", [](lua_State* l)
            {
                auto& e = editor(l);
                e.m_watchDisplay = true;
                lua_pushinteger(l, e.m_displayRevision);
                if (luaL_optinteger(l, 1, -1) == e.m_displayRevision)
                    return 1;
                pushArray(l, e.m_display.chars);
                pushArray(l, e.m_display.attrs);
                lua_pushboolean(l, e.m_display.blinkOn);
                return 4;
            }},
            {nullptr, nullptr}
        };
        lua_newtable(state);
        lua_pushlightuserdata(state, this);
        luaL_setfuncs(state, api, 1);
        field(state, "pitchUnits", tables::units);
        field(state, "maxPitch", tables::maxPitch);
        field(state, "firstPitch", tables::firstPitch);
        field(state, "firstDrum", tables::firstDrum);
#if JUCE_MAC
        lua_pushboolean(state, true);
#else
        lua_pushboolean(state, false);
#endif
        lua_setfield(state, -2, "ctrlClickMenu");
        lua_setglobal(state, "soniq");
    }
}
