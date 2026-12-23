#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <vector>

#include "synthLib/midiBufferParser.h"
#include "synthLib/midiRateLimiter.h"
#include "synthLib/midiTypes.h"

#include "sysexRemoteControl.h"
#include "soniqVxCore.hpp"

namespace soniqVxLib
{
    // The SD-1/VFX, all of it runs on the thread that renders it: MIDI reaches the firmware through a rate limiter
    // that paces it like the wire, panel input from the editor arrives as remote control SysEx within the MIDI and is
    // applied here, the display goes out as remote control SysEx
    class SoniqVxBoard
    {
    public:
        using SampleFrame = std::pair<int32_t, int32_t>;

        explicit SoniqVxBoard(VFXMcu& mcu);

        SampleFrame renderSample();
        void addMidiEvent(const synthLib::SMidiEvent& ev);
        void readMidiOut(std::vector<synthLib::SMidiEvent>& midiOut);

        // any thread. The OTIS rate follows the voice count the firmware programs
        uint32_t getSampleRate() const { return m_sampleRate.load(std::memory_order_relaxed); }

    private:
        static constexpr uint32_t UpdateInterval = 256;    // samples between display and samplerate checks

        void update();
        void forwardPanelMidi();

        VFXMcu& m_mcu;
        SysexRemoteControl m_panelInput;
        synthLib::MidiRateLimiter m_midiInRateLimiter;
        synthLib::MidiBufferParser m_midiOutParser;
        synthLib::MidiBufferParser m_panelMidiParser;
        std::vector<synthLib::SMidiEvent> m_panelMidiEvents;
        std::vector<synthLib::SMidiEvent> m_midiOut;
        bool m_midiOutPending = false;

        std::deque<SampleFrame> m_generatedSamples;
        uint64_t m_samples = 0;
        float m_midiLimiterSampleRate = 0.0f;
        std::atomic<uint32_t> m_sampleRate{0};

        std::array<uint8_t, VFXPanelDevice::kRows * VFXPanelDevice::kCols> m_lastLcdChars{};
        std::array<uint16_t, VFXPanelDevice::kRows * VFXPanelDevice::kCols> m_lastVfdSegments{};
        bool m_hasLastDisplay = false;
    };
}
