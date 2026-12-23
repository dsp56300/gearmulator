#include "device.h"

#include <algorithm>

#include "firmware.h"
#include "rom.h"
#include "soniqVxParams.h"
#include "synthLib/deviceException.h"
#include "soniqVxSysex.h"

namespace soniqVxLib
{
    namespace
    {
        constexpr uint8_t g_messageTypeCommand = sysex::kMessageTypeCommand;
        constexpr uint8_t g_messageTypeBulkOneProgram = sysex::kMessageTypeBulkOneProgram;

        constexpr uint8_t g_commandParameterChange = sysex::kCommandParameterChange;

        constexpr int16_t g_defaultMasterTune = 0;
        constexpr int16_t g_defaultBendRange = 2;

        constexpr uint8_t g_paramPageCustom = 39;
        constexpr uint8_t g_paramIndexMasterVolume = 0;
        constexpr int32_t g_defaultMasterVolume = 100;
    }

    Device::Device(const synthLib::DeviceCreateParams& params)
        : synthLib::Device(params)
    {
        VFXMcu::RomSet romSet;
        if (!Rom::createRomSet(romSet, params.romData))
            throw synthLib::DeviceException(synthLib::DeviceError::FirmwareMissing, "Invalid VFX ROM data");

        m_mcu.reset(new VFXMcu(romSet));

        std::fill(m_mcu->seqram.begin(), m_mcu->seqram.end(), 0);
        m_mcu->run_factory_reset_offline();

        m_board.reset(new SoniqVxBoard(*m_mcu));

        // every new instance starts on the first factory program, not on whatever the firmware holds after its reset
        std::string error;
        if (const auto* fw = firmware::identifyPacked(params.romData, error))
        {
            const auto programs = Rom(params.romData, *fw).getFactoryPrograms();
            if (!programs.empty())
                sysex::decodeNibbledPayload(programs.front(), m_factoryProgram);
        }
        m_program = m_factoryProgram;
        m_masterTune = g_defaultMasterTune;
        m_bendRange = g_defaultBendRange;

        m_paramChangedListener.set(m_sysexRemote.evParamChanged, [this](const uint8_t& _page, const uint8_t& _index, const int32_t& _value)
        {
            onParamChanged(_page, _index, _value);
        });

        // Master tune and bend range are the only system parameters that are saved and restored, the firmware keeps
        // its own power-on values for the others. g_defaultMasterTune and g_defaultBendRange are those power-on values
        sendState();
        createMasterVolumeMessage(m_midiOut);
    }

    Device::~Device()
    {
        m_board.reset();
        m_mcu.reset();
    }

    float Device::getSamplerate() const
    {
        const auto rate = m_board ? m_board->getSampleRate() : 0;
        if (rate > 0)
            return static_cast<float>(rate);

        // before the firmware programmed the OTIS: the rate of the model's full voice count
        const auto& config = getModelConfig(m_mcu ? m_mcu->model() : Model::Sd132);
        return static_cast<float>(config.cpuClockHz) / (16.0f * static_cast<float>(config.voices));
    }

    bool Device::isValid() const
    {
        return m_mcu && m_board;
    }

    bool Device::getState(std::vector<uint8_t>& state, synthLib::StateType)
    {
        if (!isValid())
            return false;

        State::PersistedData data;
        if (m_program.size() == kProgramRawBytes)
        {
            const auto dump = sysex::encodeProgramDump(m_program);
            data.currentProgramDump.assign(dump.begin(), dump.end());
        }
        data.masterTune = m_masterTune;
        data.bendRange = m_bendRange;
        data.masterVolume = static_cast<int16_t>(m_masterVolume * 100.0f);

        auto serialized = State::serialize(data);
        state.insert(state.end(), serialized.begin(), serialized.end());
        return true;
    }

    bool Device::setState(const std::vector<uint8_t>& state, synthLib::StateType)
    {
        if (!isValid() || state.empty())
            return false;

        State::PersistedData data;
        if (!State::deserialize(data, state))
            return false;

        // a state without a program starts on the first factory program, one without the system parameters on their
        // defaults, so that a restore always sets all of them
        const synthLib::SysexBuffer dump(data.currentProgramDump.begin(), data.currentProgramDump.end());
        std::vector<uint8_t> program;
        if (!sysex::isSingleProgramDump(dump) || !sysex::decodeNibbledPayload(dump, program) || program.size() != kProgramRawBytes)
            program = m_factoryProgram;
        m_program = std::move(program);
        m_masterTune = data.masterTune.value_or(g_defaultMasterTune);
        m_bendRange = data.bendRange.value_or(g_defaultBendRange);

        if (data.masterVolume.has_value())
            m_masterVolume = static_cast<float>(*data.masterVolume) * 0.01f;

        sendState();
        createMasterVolumeMessage(m_midiOut);

        return true;
    }

    bool Device::getStateWithPendingMidi(std::vector<uint8_t>& state, const synthLib::StateType type,
                                         const std::vector<synthLib::SMidiEvent>& pendingMidi)
    {
        // the edits that wait for the next process() call belong to the saved state, the copy keeps them out of the
        // one sendMidi() takes them into later
        const auto program = m_program;
        const auto masterTune = m_masterTune;
        const auto bendRange = m_bendRange;

        for (const auto& ev : pendingMidi)
            absorb(ev);

        const auto result = getState(state, type);

        m_program = program;
        m_masterTune = masterTune;
        m_bendRange = bendRange;
        return result;
    }

    uint32_t Device::getChannelCountIn()
    {
        return 2;
    }

    uint32_t Device::getChannelCountOut()
    {
        return 2;
    }

    bool Device::setDspClockPercent(uint32_t)
    {
        return false;
    }

    uint32_t Device::getDspClockPercent() const
    {
        return 100;
    }

    uint64_t Device::getDspClockHz() const
    {
        return m_mcu ? m_mcu->cpu_clock_hz() : getModelConfig(Model::Sd132).cpuClockHz;
    }

    void Device::readMidiOut(std::vector<synthLib::SMidiEvent>& midiOut)
    {
        if (midiOut.empty())
        {
            std::swap(midiOut, m_midiOut);
        }
        else
        {
            midiOut.insert(midiOut.end(), m_midiOut.begin(), m_midiOut.end());
            m_midiOut.clear();
        }
    }

    void Device::processAudio(const synthLib::TAudioInputs&, const synthLib::TAudioOutputs& outputs, const size_t samples)
    {
        // The board runs on the audio thread, so nothing else delays the output by the latency the plugin reports to
        // the host
        m_outputDelay.setLength(getExtraLatencySamples());

        const auto earlier = [](const auto& a, const auto& b) { return a.offset < b.offset; };
        if (!std::is_sorted(m_midiIn.begin(), m_midiIn.end(), earlier))
            std::stable_sort(m_midiIn.begin(), m_midiIn.end(), earlier);

        const auto vol = m_masterVolume;
        auto event = m_midiIn.begin();

        for (size_t i = 0; i < samples; ++i)
        {
            while (event != m_midiIn.end() && event->offset <= i)
                m_board->addMidiEvent(*event++);

            const auto sample = m_board->renderSample();
            m_board->readMidiOut(m_midiOut);

            decltype(m_outputDelay)::Frame frame{static_cast<float>(sample.first) / 32768.0f, static_cast<float>(sample.second) / 32768.0f};
            m_outputDelay.process(frame);
            outputs[0][i] = frame[0] * vol;
            outputs[1][i] = frame[1] * vol;
        }

        m_midiIn.erase(m_midiIn.begin(), event);
        for (auto& pending : m_midiIn)
            pending.offset -= static_cast<uint32_t>(samples);
    }

    void Device::onParamChanged(const uint8_t _page, const uint8_t _index, const int32_t _value)
    {
        if (_page == g_paramPageCustom && _index == g_paramIndexMasterVolume)
            m_masterVolume = static_cast<float>(_value) * 0.01f;
    }

    void Device::sendState()
    {
        // The firmware gets the program and the system parameters, the editor is told them: it never asks the
        // firmware, the device is its source
        if (m_program.size() == kProgramRawBytes)
        {
            const auto dump = sysex::encodeProgramDump(m_program);
            m_midiIn.emplace_back(synthLib::MidiEventSource::Host).sysex = dump;
            m_midiOut.emplace_back(synthLib::MidiEventSource::Device).sysex = dump;
        }

        m_midiIn.emplace_back(synthLib::MidiEventSource::Host).sysex =
            sysex::createParameterChangeRequest(0, 0, 0, m_masterTune, true, sysex::kDefaultModelId);
        m_midiIn.emplace_back(synthLib::MidiEventSource::Host).sysex =
            sysex::createParameterChangeRequest(0, 0, 2, m_bendRange, true, sysex::kDefaultModelId);

        SysexRemoteControl::sendSysexParameter(m_midiOut, 0, 0, m_masterTune);
        SysexRemoteControl::sendSysexParameter(m_midiOut, 0, 2, m_bendRange);
    }

    void Device::createMasterVolumeMessage(std::vector<synthLib::SMidiEvent>& _messages) const
    {
        SysexRemoteControl::sendSysexParameter(_messages, g_paramPageCustom, g_paramIndexMasterVolume,
            static_cast<int32_t>(m_masterVolume * 100.0f));
    }

    bool Device::sendMidi(const synthLib::SMidiEvent& ev, std::vector<synthLib::SMidiEvent>&)
    {
        if (!ev.sysex.empty())
        {
            // panel input changes emulator state, it travels with the MIDI to the board thread
            if (SysexRemoteControl::isPanelInput(ev.sysex))
            {
                m_midiIn.emplace_back(ev);
                return true;
            }

            std::vector<synthLib::SMidiEvent> ignored;
            if (m_sysexRemote.receive(ignored, ev.sysex))
                return true;
        }

        // The patch select keys: the editor sends them to the firmware and to the host. A host that records them
        // with monitoring through the plugin sends them back right away, which changes nothing then
        if (ev.a == synthLib::M_CONTROLCHANGE && ev.b == kCcPatchSelect)
        {
            const auto keys = patchSelectKeys(ev.c);
            if (keys == m_patchSelect)
                return true;
            m_patchSelect = keys;
        }

        absorb(ev);
        m_midiIn.emplace_back(ev);
        return true;
    }

    void Device::absorb(const synthLib::SMidiEvent& ev)
    {
        // The program and system parameters the firmware is sent, kept as the state to save. The firmware is never
        // read back: the editor exposes no panel key, so nothing changes them behind the plugin's back

        if (ev.sysex.empty())
        {
            // the firmware takes CC 91 and 93 as the FX1 and FX2 mix of the program
            if ((ev.a & 0xf0) == synthLib::M_CONTROLCHANGE && (ev.b == 91 || ev.b == 93) && m_program.size() == kProgramRawBytes)
                params::writeToProgram(m_program.data(), 29, ev.b == 91 ? 4 : 5, ev.c);
            return;
        }

        const auto& s = ev.sysex;
        if (!sysex::isFrame(s))
            return;

        if (s[5] == g_messageTypeBulkOneProgram)
        {
            std::vector<uint8_t> program;
            if (sysex::decodeNibbledPayload(s, program) && program.size() == kProgramRawBytes)
                m_program = std::move(program);
            return;
        }

        if (s[5] != g_messageTypeCommand || s.size() <= sysex::kMinFrameSize)
            return;

        std::vector<uint8_t> payload;
        if (!sysex::decodeNibbledPayload(s, payload) || payload.size() < 6 || payload[0] != g_commandParameterChange)
            return;

        const auto voice = static_cast<uint8_t>(payload[1] & 0x07);
        const auto page = payload[2];
        const auto slot = static_cast<uint8_t>(payload[3] & 0x07);
        const auto value = static_cast<int16_t>((static_cast<uint16_t>(payload[4]) << 8) | payload[5]);

        if (page == 0)
        {
            if (slot == 0)
                m_masterTune = value;
            else if (slot == 2)
                m_bendRange = value;
            return;
        }

        if (m_program.size() != kProgramRawBytes)
            return;

        // page 38 (voice status) carries the voice in the voice field. It edits the voices of the patch select keys
        // that are held
        if (page == static_cast<uint8_t>(ParamPage::SelectVoice))
        {
            if (voice < kVoiceCount)
            {
                auto& voices = m_program[patchSelectVoicesOffset(m_patchSelect)];
                const auto bit = static_cast<uint8_t>(1 << voice);
                voices = static_cast<uint8_t>(value > 0 ? voices | bit : voices & ~bit);
            }
        }
        else
            params::writeToProgram(m_program.data(), page, slot, value, voice);
    }
}
