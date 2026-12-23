#pragma once

#include <memory>

#include "state.h"
#include "synthLib/delayLine.h"
#include "synthLib/device.h"
#include "sysexRemoteControl.h"
#include "soniqVxBoard.h"

namespace soniqVxLib
{
    class Device : public synthLib::Device
    {
    public:
        explicit Device(const synthLib::DeviceCreateParams& params);
        ~Device() override;

        float getSamplerate() const override;
        bool isValid() const override;

        bool getState(std::vector<uint8_t>& state, synthLib::StateType type) override;
        bool setState(const std::vector<uint8_t>& state, synthLib::StateType type) override;
        bool getStateWithPendingMidi(std::vector<uint8_t>& state, synthLib::StateType type,
                                     const std::vector<synthLib::SMidiEvent>& pendingMidi) override;

        uint32_t getChannelCountIn() override;
        uint32_t getChannelCountOut() override;

        bool setDspClockPercent(uint32_t percent) override;
        uint32_t getDspClockPercent() const override;
        uint64_t getDspClockHz() const override;

    protected:
        void readMidiOut(std::vector<synthLib::SMidiEvent>& midiOut) override;
        void processAudio(const synthLib::TAudioInputs& inputs, const synthLib::TAudioOutputs& outputs, size_t samples) override;
        bool sendMidi(const synthLib::SMidiEvent& ev, std::vector<synthLib::SMidiEvent>& response) override;

    private:
        void onParamChanged(uint8_t page, uint8_t index, int32_t value);
        void createMasterVolumeMessage(std::vector<synthLib::SMidiEvent>& _messages) const;
        void sendState();
        void absorb(const synthLib::SMidiEvent& ev);

        std::unique_ptr<VFXMcu> m_mcu;
        std::unique_ptr<SoniqVxBoard> m_board;
        synthLib::DelayLine<2> m_outputDelay;
        SysexRemoteControl m_sysexRemote;

        std::vector<synthLib::SMidiEvent> m_midiIn;
        std::vector<synthLib::SMidiEvent> m_midiOut;

        // decoded programs: the one the firmware was sent with the edits since, and factory program 1, which a new
        // instance and a state without a program start on
        std::vector<uint8_t> m_program;
        std::vector<uint8_t> m_factoryProgram;
        int16_t m_masterTune{};
        int16_t m_bendRange{};
        float m_masterVolume = 1.0f;
        // the patch select keys the firmware was last sent, patchSelectKeys(). It boots with none, a program dump keeps them
        uint8_t m_patchSelect = 0;
        baseLib::EventListener<uint8_t, uint8_t, int32_t> m_paramChangedListener;
    };
}
