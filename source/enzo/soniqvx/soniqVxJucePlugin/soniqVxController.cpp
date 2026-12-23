#include "soniqVxController.h"

#include "soniqVxPluginProcessor.h"
#include "soniqVxProgramDumpMapper.h"
#include "soniqVxLib/sysexRemoteControl.h"
#include "soniqVxLib/soniqVxSysex.h"
#include "soniqVxLib/soniqVxParams.h"
#include "soniqVxLib/firmware.h"

#include "juce_events/juce_events.h"
#include "RmlUi/Core/StringUtilities.h"

#include <array>
#include <chrono>
#include <utility>
#include <string>
#include <algorithm>
#include <cstdint>

namespace
{
    uint64_t nowMs()
    {
        const auto t = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
        return static_cast<uint64_t>(t.count());
    }

    constexpr uint8_t g_paramPageCustom = 39;

    constexpr char g_initProgramName[] = "INIT";

    // Init program bytes no parameter description covers: the pressure mode in the top bits of byte 509 (the most
    // common factory value), program bytes 517-518 (zero in every factory program) and the effect block 519-529:
    // LARGE.HALL.REVRB with the decay, damping, pre-delay and early reflections of factory TOP-BRASS at a quarter
    // mix on both FX buses
    constexpr uint8_t g_initPressureBits = 0x40;
    constexpr std::array<uint8_t, 13> g_initProgramTail = {0, 0, 60, 35, 75, 35, 0, 0, 0, 0, 32, 32, 0};

    // The VFD uses a non-linear rounding table for 7-bit levels. Keep raw
    // values in the host, graphs, and SysEx. Only the readout changes scale.
    class PanelFormatter final : public pluginLib::ValueFormatter
    {
    public:
        enum class Scale { Level, Keyboard, Pan };
        PanelFormatter(Scale scale, int minimum) : m_scale(scale), m_minimum(minimum) {}

        std::string toText(int value) const override
        {
            if (m_scale == Scale::Keyboard && value == -128)
                return "ZON";
            const int shown = display(value);
            return (shown > 0 && (m_minimum < 0 || m_scale == Scale::Pan) ? "+" : "") + std::to_string(shown);
        }

        int toValue(const std::string& text) const override
        {
            if (m_scale == Scale::Keyboard && juce::String(text).equalsIgnoreCase("ZON"))
                return -128;
            const int shown = juce::String(text).getIntValue();
            if (m_scale == Scale::Pan)
                return 64 + juce::roundToInt(std::clamp(shown, -50, 50) * (shown < 0 ? 64.0 : 63.0) / 50.0);

            const int target = std::clamp(shown, m_minimum < 0 ? -99 : 0, 99);
            const auto first = std::lower_bound(levels.begin(), levels.end(), std::abs(target));
            const auto raw = static_cast<int>(first - levels.begin());
            return target < 0 ? -raw : raw;
        }

    private:
        int display(int value) const
        {
            if (m_scale == Scale::Pan)
                return juce::roundToInt((value - 64) * 50.0 / (value < 64 ? 64.0 : 63.0));
            const int level = levels[std::min(std::abs(value), 127)];
            return value < 0 ? -level : level;
        }

        static constexpr std::array<int, 128> levels = {
            0, 1, 1, 2, 3, 4, 4, 5, 6, 7, 8, 8, 9, 10, 11, 12,
            12, 13, 14, 15, 15, 16, 17, 18, 19, 19, 20, 21, 22, 22, 23, 24,
            25, 26, 26, 27, 28, 29, 29, 30, 31, 32, 33, 33, 34, 35, 36, 36,
            37, 38, 39, 40, 40, 41, 42, 43, 44, 44, 45, 46, 47, 47, 48, 49,
            50, 51, 51, 52, 53, 54, 54, 55, 56, 57, 58, 58, 59, 60, 61, 62,
            62, 63, 64, 65, 65, 66, 67, 68, 69, 69, 70, 71, 72, 72, 73, 74,
            75, 76, 76, 77, 78, 79, 79, 80, 81, 82, 83, 83, 84, 85, 86, 86,
            87, 88, 89, 90, 90, 91, 92, 93, 94, 94, 95, 96, 97, 97, 98, 99
        };
        Scale m_scale;
        int m_minimum;
    };

    std::shared_ptr<const pluginLib::ValueFormatter> makeFormatter(const juce::var& spec, int minimum, int)
    {
        const auto name = spec["formatter"].toString();
        using Scale = PanelFormatter::Scale;
        if (name == "level") return std::make_shared<PanelFormatter>(Scale::Level, minimum);
        if (name == "keyboardScale") return std::make_shared<PanelFormatter>(Scale::Keyboard, minimum);
        if (name == "pan") return std::make_shared<PanelFormatter>(Scale::Pan, minimum);
        return {};
    }

    std::string dumpErrorCodeToText(const soniqVxLib::ErrorCode code)
    {
        switch (code)
        {
        case soniqVxLib::ErrorCode::NAK:                    return "NAK";
        case soniqVxLib::ErrorCode::InvalidParameterNumber: return "Invalid parameter number";
        case soniqVxLib::ErrorCode::InvalidParameterValue:  return "Invalid parameter value";
        case soniqVxLib::ErrorCode::InvalidButtonNumber:    return "Invalid button number";
        case soniqVxLib::ErrorCode::ACK:                    return "ACK";
        default: return "Unknown error " + std::to_string(static_cast<int>(code));
        }
    }

}

namespace soniqVxJucePlugin
{
    Controller::Controller(AudioPluginAudioProcessor& processor)
        : pluginLib::Controller(processor, "parameterDescriptions_soniqvx.json", makeFormatter)
    {
        registerParams(processor, [](const uint8_t part, const bool isNonPartSensitive)
        {
            if (isNonPartSensitive)
                return juce::String();
            return juce::String("Voice ") + juce::String(part + 1);
        });

        auto& params = getExposedParameters();
        for (const auto& it : params)
        {
            for (auto* p : it.second)
            {
                const auto& desc = p->getDescription();
                // Send selectors before edits to controls that depend on them.
                if ((desc.page == 29 && desc.index == 1) || (desc.page == 7 && desc.index <= 1))
                    continue;
                p->setRateLimitMilliseconds(1000 / 25);
            }
        }

        m_onParamChanged.set(m_sysexRemote.evParamChanged, [this](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
        {
            for (auto* param : findSynthParam(0, _page, _index))
                param->setUnnormalizedValueNotifyingHost(_value, pluginLib::Parameter::Origin::PresetChange);
        });
    }

    Controller::~Controller() = default;

    void Controller::onStateLoaded()
    {
        // Nothing to ask: the device reports the program, master tune and bend range whenever it is created or a
        // state is restored, the firmware is never read back
    }

    bool Controller::setCurrentPart(const uint8_t part)
    {
        return part < voiceCount() && pluginLib::Controller::setCurrentPart(part);
    }

    bool Controller::switchProgramMode(const tables::Mode next, const bool confirmed)
    {
        tables::Program program;
        {
            std::lock_guard lock(m_programMutex);
            program = m_decodedProgram;
        }
        if (!tables::switchMode(program, next, confirmed))
            return false;
        if (next == tables::Mode::Off)
        {
            writeVoiceDefaults(program, 4);
            writeVoiceDefaults(program, 5);
        }
        return sendSingle(soniqVxLib::sysex::encodeProgramDump(program), 0);
    }

    tables::PitchTable Controller::pitchTable() const
    {
        std::lock_guard lock(m_programMutex);
        return tables::pitches(m_decodedProgram);
    }

    tables::DrumMap Controller::drumMap() const
    {
        std::lock_guard lock(m_programMutex);
        return tables::drums(m_decodedProgram);
    }

    bool Controller::setPitchTable(const tables::PitchTable& table)
    {
        return updateTable(table);
    }

    bool Controller::setDrumMap(const tables::DrumMap& map)
    {
        return updateTable(map);
    }

    template<typename Table>
    bool Controller::updateTable(const Table& table)
    {
        // Only the packed table changes. Keep the active editor, part and selection
        // intact and merge the edit into the latest program, including automation.
        synthLib::SysexBuffer dump;
        {
            std::lock_guard lock(m_programMutex);
            auto program = m_decodedProgram;
            if (!tables::write(program, table))
                return false;
            if (program == m_decodedProgram)
                return true;
            dump = soniqVxLib::sysex::encodeProgramDump(program);
            m_decodedProgram = std::move(program);
        }
        sendSysEx(dump);
        resendVoiceStatus();
        getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
        return true;
    }

    std::array<int, 4> Controller::drumMasks() const
    {
        // The SD-1 resolves the first four indices through patch-select masks.
        // For routes 4..7 it changes the program pointer to the ROM kit (C0C6D4).
        std::array<int, 4> routes{1,2,4,8};
        std::lock_guard lock(m_programMutex);
        if (tables::mode(m_decodedProgram) == tables::Mode::Drums)
            for (size_t i = 0; i < 4; ++i)
                routes[i] = m_decodedProgram[soniqVxLib::kPatchSelectVoicesOffset + i] & 15;
        return routes;
    }

    std::string Controller::drumName(const int sound) const
    {
        const auto* wave = getParameter("WaveName", 0);
        if (!wave || sound <= 0 || sound >= static_cast<int>(tables::drumWaves.size()))
            return "MUTED";
        return wave->getDescription().valueList.valueToText(tables::drumWaves[sound]);
    }

    void Controller::auditionKey(const int key, const bool pressed)
    {
        if (key >= 0 && key < 128)
            sendMidiEvent(pressed ? synthLib::M_NOTEON : synthLib::M_NOTEOFF, static_cast<uint8_t>(key), pressed ? 100 : 0);
    }

    bool Controller::canEdit(const pluginLib::Description& desc, const uint8_t part, const int value) const
    {
        // Program mode can only change through the confirmed, whole-program operation.
        if (desc.page == 5 && desc.index <= 1)
            return false;
        if (desc.page == 38)
            return desc.index < voiceCount();
        if (desc.page < 6 || desc.page > 28)
            return true;
        if (part >= voiceCount())
            return false;
        if (desc.page == 11 && (desc.index == 3 || desc.index == 4) && value == 2)
            return programMode() == tables::Mode::Pitch;
        if (desc.page >= 7 && desc.page <= 10 && desc.index != 2)
        {
            if (programMode() == tables::Mode::Drums)
                return false;
            if ((desc.index == 0 && value == tables::drumWave) || (desc.index == 1 && value == tables::drumClass))
                return false;
        }
        return true;
    }

    void Controller::handleAsyncUpdate()
    {
        // Selector changes also affect other parameters. Refresh those from the
        // latest program on the message thread, without echoing them to the synth.
        tables::Program program;
        bool effects;
        uint8_t waves, pitch;
        {
            std::lock_guard lock(m_programMutex);
            program = m_decodedProgram;
            effects = std::exchange(m_refreshEffects, false);
            waves = std::exchange(m_refreshWaves, 0);
            pitch = std::exchange(m_refreshPitch, 0);
        }
        for (const auto& entry : getExposedParameters())
        {
            for (auto* param : entry.second)
            {
                const auto& desc = param->getDescription();
                const auto part = param->getPart();
                const bool refresh = (effects && desc.page >= 29 && desc.page <= 31)
                    || ((waves & (1u << part)) && desc.page >= 7 && desc.page <= 10 && desc.index != 2)
                    || ((pitch & (1u << part)) && desc.page == 11 && desc.index <= 1);
                if (!refresh && canEdit(desc, part, param->getUnnormalizedValue()))
                    continue;
                // Never read a packed table as a voice.
                int value = param->getDefault();
                if (desc.page == 38)
                    value = 0;
                else if (part < voiceCount())
                    tryExtractParamValueFromProgramDump(program, desc, part, value);
                if (value != param->getUnnormalizedValue())
                    param->setValueFromSynth(value, pluginLib::Parameter::Origin::PresetChange);
            }
        }
    }

    void Controller::initializeVoiceStatus()
    {
        // the voices of the patch select keys that are held, bits 0-5
        uint8_t voices;
        {
            std::lock_guard lock(m_programMutex);
            const auto offset = soniqVxLib::patchSelectVoicesOffset(m_patchSelect);
            if (m_decodedProgram.size() <= offset)
                return;
            voices = m_decodedProgram[offset];
        }

        constexpr uint8_t selectVoicePage = static_cast<uint8_t>(soniqVxLib::ParamPage::SelectVoice);

        for (uint8_t v = 0; v < getPartCount(); ++v)
        {
            const uint8_t enabled = v < voiceCount() ? (voices >> v) & 1 : 0;

            for (auto* param : findSynthParam(0, selectVoicePage, v))
            {
                if (param)
                    param->setValueFromSynth(enabled, pluginLib::Parameter::Origin::PresetChange);
            }
        }
    }

    void Controller::sendParameterChange(const pluginLib::Parameter& parameter, const pluginLib::ParamValue value, const pluginLib::Parameter::Origin origin)
    {
        // When a program dump is applied to parameters (via applyProgramDumpToParameters),
        // each parameter fires sendParameterChange with Origin::PresetChange. The firmware
        // already has these values (either it just sent the dump, or we just sent it a dump
        // via sendSingle), so echoing individual parameter changes back is redundant and can
        // flood the firmware with sysex, triggering MIDI SYS-EX RECEIVE ERROR.
        if (origin == pluginLib::Parameter::Origin::PresetChange)
            return;

        if (origin == pluginLib::Parameter::Origin::Ui)
        {
            // UI construction can trigger transient parameter writes while controls/bindings settle.
            // Suppress those writes so opening the editor does not spam the synth with SysEx.
            if (m_uiInitDepth.load(std::memory_order_relaxed) > 0)
                return;
            // Keep a short grace window after init end to catch late async binding updates.
            if (nowMs() < m_uiIgnoreUntilMs.load(std::memory_order_relaxed))
                return;
        }

        const auto& desc = parameter.getDescription();

        if (!canEdit(desc, parameter.getPart(), value))
        {
            // Automation has already set the JUCE value. Restore it after this
            // callback returns, without sending the rejected edit to the device.
            triggerAsyncUpdate();
            return;
        }

        // Custom page: routed via SysexRemoteControl, not firmware parameter change
        if (desc.page == g_paramPageCustom)
        {
            std::vector<synthLib::SMidiEvent> events;
            soniqVxLib::SysexRemoteControl::sendSysexParameter(events, desc.page, desc.index, value);
            sendSysEx(events.front().sysex);
            return;
        }

        bool resetFx2Mix = false;
        if (desc.page >= 29 && desc.page <= 31)
        {
            // A rate-limited edit may still be queued when a program or effect
            // changes. The same address can now mean something different.
            if (parameter.getUnnormalizedValue() != value)
                return;
            const auto* fw = static_cast<AudioPluginAudioProcessor&>(getProcessor()).getSelectedRom().getFirmware();
            std::lock_guard lock(m_programMutex);
            const auto offset = static_cast<size_t>(soniqVxLib::ProgramGlobalParam::EffectSelect);
            if (m_decodedProgram.size() <= offset)
                return;
            const auto type = m_decodedProgram[offset];
            const bool select = desc.page == 29 && desc.index == 1;
            if ((fw && (select ? value : type) >= static_cast<int>(fw->effectCount))
                || !soniqVxLib::params::writeToProgram(m_decodedProgram.data(), desc.page, desc.index, value, 0))
            {
                m_refreshEffects = true;
                triggerAsyncUpdate();
                return;
            }
            resetFx2Mix = soniqVxLib::params::selectsSplitFx2(type, desc.page, desc.index, value);
            if (resetFx2Mix)
                soniqVxLib::params::writeToProgram(m_decodedProgram.data(), 29, 5, soniqVxLib::params::kSplitFx2Mix);
            if (select || resetFx2Mix)
            {
                m_refreshEffects = true;
                triggerAsyncUpdate();
            }
        }

        const bool isPerVoicePage = desc.page >= 6 && desc.page <= 28;
        const bool isSelectVoice = desc.page == static_cast<uint8_t>(soniqVxLib::ParamPage::SelectVoice);

        // Page 38 (SelectVoice): firmware expects the voice number in the voice
        // field and slot=4.  Our parameters encode the voice as the index.
        const uint8_t voice = isPerVoicePage ? static_cast<uint8_t>(parameter.getPart() % getPartCount())
                            : isSelectVoice  ? desc.index
                            : 0;
        const uint8_t slot = isSelectVoice ? 4 : desc.index;

        if (soniqVxLib::params::isLoadOnly(desc.page, desc.index, value))
        {
            synthLib::SysexBuffer dump;
            {
                std::lock_guard lock(m_programMutex);
                if (m_decodedProgram.empty())
                    return;
                if (!writeParamValueToProgramDump(m_decodedProgram, desc, voice, value))
                    return;
                if (desc.page == 11 && desc.index == 0)
                {
                    m_refreshPitch |= 1u << voice;
                    triggerAsyncUpdate();
                }
                dump = soniqVxLib::sysex::encodeProgramDump(m_decodedProgram);
            }
            if (!dump.empty())
                sendSysEx(dump);
            return;
        }

        sendSysEx(soniqVxLib::sysex::createParameterChangeRequest(
            voice,
            desc.page,
            slot,
            static_cast<int16_t>(value),
            true,
            soniqVxLib::sysex::kDefaultModelId));

        if (resetFx2Mix)
            sendSysEx(soniqVxLib::sysex::createParameterChangeRequest(0, 29, 5, soniqVxLib::params::kSplitFx2Mix, true));
        if (desc.page >= 29 && desc.page <= 31)
            return;

        // Update local state cache so requestPatchForPart always reflects
        // the latest parameter values without a firmware round-trip.
        std::lock_guard lock(m_programMutex);
        if (m_decodedProgram.empty())
            return;

        // the firmware edits the voices of the patch select keys that are held
        if (isSelectVoice)
        {
            const auto offset = soniqVxLib::patchSelectVoicesOffset(m_patchSelect);
            if (m_decodedProgram.size() <= offset || voice >= soniqVxLib::kVoiceCount)
                return;
            auto& voices = m_decodedProgram[offset];
            const auto bit = static_cast<uint8_t>(1 << voice);
            voices = static_cast<uint8_t>(value > 0 ? voices | bit : voices & ~bit);
            return;
        }

        soniqVxLib::params::writeToProgram(m_decodedProgram.data(), desc.page, desc.index, value, voice);
        if (desc.page == 7 && desc.index <= 1)
        {
            m_refreshWaves |= 1u << voice;
            triggerAsyncUpdate();
        }
        if (desc.page == 11 && desc.index <= 1)
        {
            m_refreshPitch |= 1u << voice;
            triggerAsyncUpdate();
        }
    }

    std::vector<uint8_t> Controller::getPartsForMidiChannel(uint8_t)
    {
        return {0};
    }

    bool Controller::parseControllerMessage(const synthLib::SMidiEvent& _e)
    {
        if ((_e.a & 0xf0) == synthLib::M_NOTEON && _e.c && _e.source != synthLib::MidiEventSource::Device
            && _e.source != synthLib::MidiEventSource::Editor)
        {
            m_lastKey = _e.b;
            evKeyPlayed(m_lastKey);
        }
        // the patch select keys from the host. The firmware sends back each one it receives, late: the keys the
        // editor sent are known already, and the host's too
        if (_e.a == synthLib::M_CONTROLCHANGE && _e.b == soniqVxLib::kCcPatchSelect)
        {
            if (_e.source != synthLib::MidiEventSource::Device)
                setPatchSelect(soniqVxLib::patchSelectKeys(_e.c));
            return true;
        }

        if (!pluginLib::Controller::parseControllerMessage(_e))
            return false;

        // Update local program dump cache for any mapped CC parameters.
        const auto& cm = getParameterDescriptions().getControllerMap();
        const auto paramIndices = cm.getParameters(_e);

        std::lock_guard lock(m_programMutex);
        if (!m_decodedProgram.empty())
        {
            for (const auto paramIndex : paramIndices)
            {
                const auto* param = getParameter(paramIndex, 0);
                if (param && canEdit(param->getDescription(), 0, _e.c))
                    writeParamValueToProgramDump(m_decodedProgram, param->getDescription(), 0, _e.c);
            }
        }

        return true;
    }

    bool Controller::parseSysexMessage(const pluginLib::SysEx& sysex, synthLib::MidiEventSource)
    {
        if (m_sysexRemote.receive(sysex))
            return true;

        if (!soniqVxLib::sysex::isFrame(sysex))
            return false;

        const auto messageType = static_cast<soniqVxLib::MessageType>(sysex[5]);

        if (messageType == soniqVxLib::MessageType::OneProgram)
        {
            std::string newPatchName;

            updateDecodedProgram(sysex);

            m_lastDumpErrorCode.reset();
            newPatchName = soniqVxLib::sysex::extractProgramName(sysex);
            if (!newPatchName.empty())
                m_patchName = newPatchName;

            applyProgramDumpToParameters(sysex, pluginLib::Parameter::Origin::PresetChange);

            // the voice status follows the on/off bits of the program
            initializeVoiceStatus();
            evProgramLoaded();

            if (!newPatchName.empty())
            {
                evPatchNameChanged(newPatchName);
                getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
            }
            return true;
        }

        if (messageType == soniqVxLib::MessageType::Error)
        {
            if (sysex.size() > 6)
            {
                const auto code = static_cast<soniqVxLib::ErrorCode>(sysex[6]);
                m_lastDumpErrorCode = code;
            }
            return true;
        }

        return false;
    }

    bool Controller::requestPatchForPart(pluginLib::patchDB::Data& data, uint32_t part, uint64_t) const
    {
        if (part >= getPartCount())
            return false;

        std::lock_guard lock(m_programMutex);
        if (m_decodedProgram.empty())
            return false;

        data = soniqVxLib::sysex::encodeProgramDump(m_decodedProgram);
        return !data.empty();
    }

    std::string Controller::getLastDumpErrorText() const
    {
        if (!m_lastDumpErrorCode.has_value())
            return {};
        return dumpErrorCodeToText(*m_lastDumpErrorCode);
    }

    bool Controller::sendSingle(const pluginLib::SysEx& sysex, uint32_t part)
    {
        if (part >= getPartCount())
            return false;
        if (sysex.size() < 2 || sysex.front() != synthLib::M_STARTOFSYSEX || sysex.back() != synthLib::M_ENDOFSYSEX)
            return false;

        sendSysEx(sysex);

        if (soniqVxLib::sysex::isSingleProgramDump(sysex))
        {
            updateDecodedProgram(sysex);
            applyProgramDumpToParameters(sysex, pluginLib::Parameter::Origin::PresetChange);
            initializeVoiceStatus();
            evProgramLoaded();

            std::string newPatchName;
            m_lastDumpErrorCode.reset();
            newPatchName = soniqVxLib::sysex::extractProgramName(sysex);
            if (!newPatchName.empty())
                m_patchName = newPatchName;

            if (!newPatchName.empty())
            {
                evPatchNameChanged(newPatchName);
                getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
            }
        }

        return true;
    }

    void Controller::sendPatchSelect(const uint8_t value)
    {
        // MIDI only, not the panel's analog input as well: the firmware would apply the keys twice, and send its own
        // CC 70 for the panel change. A host that sends it back plays it again, the device drops a repeat
        const synthLib::SMidiEvent ev(synthLib::MidiEventSource::Editor, synthLib::M_CONTROLCHANGE, soniqVxLib::kCcPatchSelect, value);
        sendMidiEvent(ev);
        getProcessor().sendMidiToHost(ev);
        setPatchSelect(soniqVxLib::patchSelectKeys(value));
    }

    void Controller::setPatchSelect(const uint8_t keys)
    {
        if (keys == m_patchSelect)
            return;
        m_patchSelect = keys;
        initializeVoiceStatus();
        evPatchSelectChanged(keys);
    }

    void Controller::applyProgramDumpToParameters(const pluginLib::SysEx& sysex, const pluginLib::Parameter::Origin origin)
    {
        if (!soniqVxLib::sysex::isSingleProgramDump(sysex))
            return;

        std::vector<uint8_t> decoded;
        if (!soniqVxLib::sysex::decodeNibbledPayload(sysex, decoded))
            return;

        for (const auto& it : getExposedParameters())
        {
            for (auto* param : it.second)
            {
                if (!param)
                    continue;

                if (!param->getDescription().isNonPartSensitive() && param->getPart() >= voiceCount())
                    continue;
                int value = 0;
                if (!tryExtractParamValueFromProgramDump(decoded, param->getDescription(), param->getPart(), value))
                    continue;

                param->setValueFromSynth(value, origin);
            }
        }

        getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
    }

    void Controller::updateDecodedProgram(const pluginLib::SysEx& sysex)
    {
        std::vector<uint8_t> decoded;
        if (!soniqVxLib::sysex::decodeNibbledPayload(sysex, decoded))
            return;
        if (decoded.size() != soniqVxLib::kProgramRawBytes)
            return;

        {
            std::lock_guard lock(m_programMutex);
            m_mode = tables::mode(decoded);
            m_decodedProgram = std::move(decoded);
        }
        if (getCurrentPart() >= voiceCount())
            setCurrentPart(0);
    }

    bool Controller::changePatchName(const std::string& newName)
    {
        const auto sanitized = soniqVxLib::sysex::sanitizeProgramName(newName);
        if (sanitized.empty())
            return false;

        synthLib::SysexBuffer dump;
        {
            std::lock_guard lock(m_programMutex);
            if (m_decodedProgram.size() < (soniqVxLib::kProgramNameOffset + soniqVxLib::kProgramNameSize))
                return false;

            for (size_t i = 0; i < soniqVxLib::kProgramNameSize; ++i)
            {
                const char c = (i < sanitized.size()) ? sanitized[i] : ' ';
                m_decodedProgram[soniqVxLib::kProgramNameOffset + i] = static_cast<uint8_t>(c);
            }

            dump = soniqVxLib::sysex::encodeProgramDump(m_decodedProgram);
        }

        m_patchName = sanitized;

        if (dump.empty())
            return false;

        sendSysEx(dump);
        resendVoiceStatus();
        evPatchNameChanged(sanitized);
        getProcessor().updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));
        return true;
    }

    void Controller::resendVoiceStatus() const
    {
        // The dump only stores on/off bits. If any voice is in solo mode
        // (value 2), we must re-send individual parameter changes so the
        // firmware applies the solo state that the dump cannot represent.
        constexpr uint8_t selectVoicePage = static_cast<uint8_t>(soniqVxLib::ParamPage::SelectVoice);

        bool hasSolo = false;

        for (uint8_t v = 0; v < voiceCount() && !hasSolo; ++v)
        {
            for (const auto* param : findSynthParam(0, selectVoicePage, v))
            {
                if (param && param->getUnnormalizedValue() == 2)
                {
	                sendSysEx(soniqVxLib::sysex::createParameterChangeRequest(
	                    v, selectVoicePage, 4,
	                    static_cast<int16_t>(param->getUnnormalizedValue()),
	                    true, soniqVxLib::sysex::kDefaultModelId));
                    break;
                }
            }
        }
    }

    void Controller::beginUiInitialization()
    {
        (void)m_uiInitDepth.fetch_add(1, std::memory_order_relaxed);
        // This timestamp is refreshed on each begin() and used as an anti-burst tail window.
        m_uiIgnoreUntilMs.store(nowMs() + 250, std::memory_order_relaxed);
    }

    void Controller::endUiInitialization()
    {
        auto depth = m_uiInitDepth.load(std::memory_order_relaxed);
        while (depth > 0)
        {
            if (m_uiInitDepth.compare_exchange_weak(depth, depth - 1, std::memory_order_relaxed))
                return;
        }
    }

    void Controller::applyVoiceParameters(const uint8_t part, const std::vector<std::pair<std::string, int>>& values)
    {
        {
            std::lock_guard lock(m_programMutex);
            if (m_decodedProgram.empty())
                return;
        }

        if (part >= voiceCount())
            return;
        const uint8_t voice = part;

        // Update the parameter objects (so the editor reflects the change) and the
        // cached program dump, WITHOUT emitting a firmware ParameterChange per value.
        // Origin::PresetChange makes sendParameterChange a no-op for these writes.
        std::vector<std::pair<const pluginLib::Parameter*, int>> applied;
        for (const auto& [name, value] : values)
        {
            auto* p = getParameter(name, part);
            if (!p || p->getDescription().isNonPartSensitive() || !canEdit(p->getDescription(), part, value))
                continue;
            p->setValueFromSynth(value, pluginLib::Parameter::Origin::PresetChange);
            applied.emplace_back(p, value);
        }

        // Push the whole edited program to the firmware in a single dump.
        synthLib::SysexBuffer dump;
        {
            std::lock_guard lock(m_programMutex);
            for (const auto& [p, value] : applied)
                writeParamValueToProgramDump(m_decodedProgram, p->getDescription(), voice, value);
            dump = soniqVxLib::sysex::encodeProgramDump(m_decodedProgram);
        }
        if (!dump.empty())
            sendSysEx(dump);
    }

    void Controller::writeVoiceDefaults(std::vector<uint8_t>& program, const uint8_t part) const
    {
        // start from zero so that no bit of the previous sound survives where a parameter covers only part of a byte
        std::fill_n(program.begin() + part * soniqVxLib::kVoiceSize, soniqVxLib::kVoiceSize, 0);

        for (const auto& desc : getParameterDescriptions().getDescriptions())
        {
            // pages 8-10 are the transwave, waveform and multi-wave views of the wave bytes that page 7 sets for the
            // default sampled wave class, their defaults would overwrite it
            if (desc.page < 6 || desc.page > 28 || (desc.page >= 8 && desc.page <= 10))
                continue;
            writeParamValueToProgramDump(program, desc, part, desc.defaultValue);
        }
    }

    void Controller::initVoice(const uint8_t part)
    {
        std::vector<uint8_t> program;
        {
            std::lock_guard lock(m_programMutex);
            program = m_decodedProgram;
        }
        if (program.size() < soniqVxLib::kProgramRawBytes)
            return;

        if (part >= voiceCount())
            return;
        writeVoiceDefaults(program, part);
        if (tables::mode(program) == tables::Mode::Drums)
        {
            writeParamValueToProgramDump(program, getParameter("WaveName", part)->getDescription(), part, tables::drumWave);
            writeParamValueToProgramDump(program, getParameter("WaveClass", part)->getDescription(), part, tables::drumClass);
        }
        sendSingle(soniqVxLib::sysex::encodeProgramDump(program), 0);
    }

    void Controller::initPatch()
    {
        std::vector<uint8_t> program(soniqVxLib::kProgramRawBytes, 0);

        for (uint8_t part = 0; part < getPartCount(); ++part)
            writeVoiceDefaults(program, part);

        // program control (page 5) and voice status (page 38, the patch select "--" voices in byte 509)
        for (const auto& desc : getParameterDescriptions().getDescriptions())
        {
            if (desc.page == static_cast<uint8_t>(soniqVxLib::ParamPage::ProgramControl) ||
                desc.page == static_cast<uint8_t>(soniqVxLib::ParamPage::SelectVoice))
            {
                writeParamValueToProgramDump(program, desc, 0, desc.defaultValue);
            }
        }

        // the other three patch select states play the same voices
        constexpr auto patch1 = static_cast<size_t>(soniqVxLib::ProgramGlobalParam::PressureAndPatch1);
        const uint8_t voices = program[patch1] & 0x3f;
        for (auto i = static_cast<size_t>(soniqVxLib::ProgramGlobalParam::PatchSelect2); i <= static_cast<size_t>(soniqVxLib::ProgramGlobalParam::PatchSelect4); ++i)
            program[i] = voices;
        program[patch1] |= g_initPressureBits;

        std::copy(g_initProgramTail.begin(), g_initProgramTail.end(),
            program.begin() + static_cast<ptrdiff_t>(soniqVxLib::ProgramGlobalParam::PerformanceTimbre));

        const std::string name = g_initProgramName;
        for (size_t i = 0; i < soniqVxLib::kProgramNameSize; ++i)
            program[soniqVxLib::kProgramNameOffset + i] = static_cast<uint8_t>(i < name.size() ? name[i] : ' ');

        sendSingle(soniqVxLib::sysex::encodeProgramDump(program), 0);
    }

}
