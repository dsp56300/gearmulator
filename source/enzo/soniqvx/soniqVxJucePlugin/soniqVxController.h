#pragma once

#include <mutex>
#include "juce_events/juce_events.h"
#include "soniqVxLib/programTables.h"

#include "jucePluginLib/controller.h"
#include "jucePluginLib/patchdb/db.h"
#include "soniqVxLib/sysexRemoteControl.h"
#include "soniqVxLib/soniqVxMidiTypes.h"
#include "baseLib/event.h"

#include <optional>
#include <string>
#include <atomic>
#include <utility>
#include <vector>

namespace soniqVxJucePlugin
{
    namespace tables = soniqVxLib::tables;
    class AudioPluginAudioProcessor;

    class Controller : public pluginLib::Controller, private juce::AsyncUpdater
    {
    public:
        baseLib::Event<std::string> evPatchNameChanged;
        // the patch select keys changed, a patchSelectKeys() state
        baseLib::Event<uint8_t> evPatchSelectChanged;

        explicit Controller(AudioPluginAudioProcessor& processor);
        ~Controller() override;

        uint8_t getPartCount() const override { return 6; }

        tables::Mode programMode() const { return m_mode.load(); }
        uint8_t voiceCount() const { return programMode() == tables::Mode::Off ? 6 : 4; }
        bool setCurrentPart(uint8_t part) override;
        bool switchProgramMode(tables::Mode next, bool confirmed);
        tables::PitchTable pitchTable() const;
        tables::DrumMap drumMap() const;
        bool setPitchTable(const tables::PitchTable& table);
        bool setDrumMap(const tables::DrumMap& map);
        std::array<int, 4> drumMasks() const;
        std::string drumName(int sound) const;
        void auditionKey(int key, bool pressed);
        int lastKey() const { return m_lastKey; }
        baseLib::Event<> evProgramLoaded;
        baseLib::Event<int> evKeyPlayed;

        void onStateLoaded() override;
        void sendParameterChange(const pluginLib::Parameter& parameter, pluginLib::ParamValue value, pluginLib::Parameter::Origin origin) override;
        bool parseSysexMessage(const pluginLib::SysEx& sysex, synthLib::MidiEventSource source) override;
        bool parseControllerMessage(const synthLib::SMidiEvent& _e) override;
        std::vector<uint8_t> getPartsForMidiChannel(uint8_t _channel) override;

        bool requestPatchForPart(pluginLib::patchDB::Data& data, uint32_t part, uint64_t userData) const;
        bool sendSingle(const pluginLib::SysEx& sysex, uint32_t part);
        // Send the panel's kPatchSelect* value to the synth and the host as CC 70.
        void sendPatchSelect(uint8_t value);
        // the patch select keys that are held, a patchSelectKeys() state. The voice status shows and edits their voices
        uint8_t getPatchSelect() const { return m_patchSelect; }
        const std::string& getPatchName() const { return m_patchName; }
        bool changePatchName(const std::string& newName);
        void beginUiInitialization();
        void endUiInitialization();

        // Apply a set of (parameter name -> value) to one voice in a single
        // program dump send, instead of one firmware ParameterChange per param.
        // Sending ~100 individual changes floods the firmware (MIDI SYS-EX
        // RECEIVE ERROR) and only some land. Used by voice Paste.
        void applyVoiceParameters(uint8_t part, const std::vector<std::pair<std::string, int>>& values);

        // Reset one voice, or the whole program, to the parameter description defaults, sent as one program dump
        void initVoice(uint8_t part);
        void initPatch();
        soniqVxLib::SysexRemoteControl& getSysexRemote() { return m_sysexRemote; }
        std::string getLastDumpErrorText() const;

    private:
        std::atomic<tables::Mode> m_mode{tables::Mode::Off};
        int m_lastKey = -1;
        void handleAsyncUpdate() override;
        template<typename Table> bool updateTable(const Table& table);
        bool canEdit(const pluginLib::Description& desc, uint8_t part, int value) const;
        void applyProgramDumpToParameters(const pluginLib::SysEx& sysex, pluginLib::Parameter::Origin origin);
        void updateDecodedProgram(const pluginLib::SysEx& sysex);
        void initializeVoiceStatus();
        void setPatchSelect(uint8_t keys);
        void resendVoiceStatus() const;
        void writeVoiceDefaults(std::vector<uint8_t>& program, uint8_t part) const;

        // Host automation and MIDI learn write it from the audio and MIDI threads, program dumps replace it on the
        // message thread
        mutable std::recursive_mutex m_programMutex;
        bool m_refreshEffects = false;
        uint8_t m_refreshWaves = 0;
        uint8_t m_refreshPitch = 0;
        std::vector<uint8_t> m_decodedProgram;
        mutable std::optional<soniqVxLib::ErrorCode> m_lastDumpErrorCode;
        soniqVxLib::SysexRemoteControl m_sysexRemote;
        baseLib::EventListener<uint8_t, uint8_t, int32_t> m_onParamChanged;
        std::string m_patchName = "SoniqVX";
        uint8_t m_patchSelect = 0;
        std::atomic<uint32_t> m_uiInitDepth{0};
        std::atomic<uint64_t> m_uiIgnoreUntilMs{0};
    };
}
