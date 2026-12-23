#include "soniqVxBoard.h"

#include <algorithm>
#include <iterator>

namespace soniqVxLib
{
    SoniqVxBoard::SoniqVxBoard(VFXMcu& mcu)
        : m_mcu(mcu)
        , m_panelInput([this](const VFXPanelDevice::Key key, const bool pressed)
        {
            m_mcu.panel_handle_key(key, pressed);
        },
        [this](const int channel, const uint16_t value)
        {
            m_mcu.panel_set_analog_value(channel, value);
        })
        , m_midiInRateLimiter([this](const uint8_t byte)
        {
            m_mcu.inject_midi_byte(byte);
        })
        , m_midiOutParser(synthLib::MidiEventSource::Device)
        , m_panelMidiParser(synthLib::MidiEventSource::Editor)
    {
        m_mcu.set_audio_sample_callback([this](const int16_t left, const int16_t right)
        {
            m_generatedSamples.emplace_back(left, right);
        });
        m_mcu.set_duart_a_tx_callback([this](const uint8_t data)
        {
            m_midiOutParser.write(data);
            m_midiOutPending = true;
        });
        // The panel's note key plays through the MIDI input. Its bytes queue behind the rate limiter instead of
        // going to the DUART directly, where they could land in the middle of a SysEx on the wire.
        m_mcu.panel.set_midi_tx_byte_callback([this](const uint8_t data)
        {
            m_panelMidiParser.write(data);
        });

        m_sampleRate = m_mcu.otis.get_sample_rate();

        m_midiLimiterSampleRate = static_cast<float>(m_sampleRate.load());
        if (m_midiLimiterSampleRate <= 0.0f)
        {
            const auto& config = getModelConfig(m_mcu.model());
            m_midiLimiterSampleRate = static_cast<float>(config.cpuClockHz) / (16.0f * static_cast<float>(config.voices));
        }
        m_midiInRateLimiter.setSamplerate(m_midiLimiterSampleRate);
        m_midiInRateLimiter.setDefaultRateLimit();
        // The VFX and SD-1 ignore these universal tuning messages. A host's
        // 408-byte dump at playback start would block notes for about 130 ms.
        m_midiInRateLimiter.setSysexFilter([](const synthLib::SysexBuffer& sysex)
        {
            return !synthLib::isUniversalTuningSysex(sysex);
        });
        // Give the VFX firmware enough time to process large program dumps
        // before the next sysex frame arrives (prevents MIDI SYS-EX RECEIVE ERROR).
        m_midiInRateLimiter.setSysexPause(0.200f);
        // Only apply the pause after large sysex (program dumps); small commands stay fast.
        m_midiInRateLimiter.setSysexPauseLengthThreshold(100);
        // Hold all MIDI input for 1 second after construction, giving the
        // VFX firmware time to finish booting before it receives any sysex.
        m_midiInRateLimiter.setStartupDelay(1.0f);
        // Small gap between any two sysex messages, preventing the firmware from
        // being overwhelmed by rapid-fire small commands (e.g. parameter changes).
        m_midiInRateLimiter.setSysexMinimumGap(0.015f);
        // The pauses above are fixed guesses, this asks the firmware: after a program dump it stays busy for
        // longer than 200 ms, and while it answers a dump request it drops every SysEx it receives.
        m_midiInRateLimiter.setSysexReadyCallback([this]
        {
            return m_mcu.sysex_rx_ready();
        });
    }

    SoniqVxBoard::SampleFrame SoniqVxBoard::renderSample()
    {
        m_midiInRateLimiter.processSample();

        while (m_generatedSamples.empty())
            m_mcu.step();

        const auto frame = m_generatedSamples.front();
        m_generatedSamples.pop_front();

        if ((++m_samples % UpdateInterval) == 0)
            update();

        return frame;
    }

    void SoniqVxBoard::addMidiEvent(const synthLib::SMidiEvent& ev)
    {
        if (SysexRemoteControl::isPanelInput(ev.sysex))
        {
            m_panelInput.receive(ev.sysex);
            forwardPanelMidi();
            return;
        }

        synthLib::SMidiEvent e(ev);
        m_midiInRateLimiter.write(std::move(e));
    }

    void SoniqVxBoard::readMidiOut(std::vector<synthLib::SMidiEvent>& midiOut)
    {
        if (m_midiOutPending)
        {
            m_midiOutParser.getEvents(midiOut);
            m_midiOutPending = false;
        }

        if (!m_midiOut.empty())
        {
            midiOut.insert(midiOut.end(), std::make_move_iterator(m_midiOut.begin()), std::make_move_iterator(m_midiOut.end()));
            m_midiOut.clear();
        }
    }

    void SoniqVxBoard::update()
    {
        const auto rate = m_mcu.otis.get_sample_rate();
        m_sampleRate.store(rate, std::memory_order_relaxed);

        const auto sampleRate = static_cast<float>(rate);
        if (sampleRate > 0.0f && sampleRate != m_midiLimiterSampleRate)
        {
            m_midiLimiterSampleRate = sampleRate;
            m_midiInRateLimiter.setSamplerate(sampleRate);
        }

        const auto nowMs = rate > 0 ? static_cast<uint32_t>((m_samples * 1000ull) / rate) : 0u;

        VFXPanelDevice::Snapshot snapshot;
        m_mcu.panel_snapshot(nowMs, snapshot);

        const bool lcdChanged = !m_hasLastDisplay || !std::equal(snapshot.chars.begin(), snapshot.chars.end(), m_lastLcdChars.begin());
        const bool vfdChanged = !m_hasLastDisplay || !std::equal(snapshot.vfd_segments.begin(), snapshot.vfd_segments.end(), m_lastVfdSegments.begin());

        if (!lcdChanged && !vfdChanged)
            return;

        if (lcdChanged)
            SysexRemoteControl::sendSysexLcdDdRam(m_midiOut, snapshot);
        if (vfdChanged)
            SysexRemoteControl::sendSysexVfdState(m_midiOut, snapshot);

        m_lastLcdChars = snapshot.chars;
        m_lastVfdSegments = snapshot.vfd_segments;
        m_hasLastDisplay = true;
    }

    void SoniqVxBoard::forwardPanelMidi()
    {
        m_panelMidiParser.getEvents(m_panelMidiEvents);
        for (auto& ev : m_panelMidiEvents)
            m_midiInRateLimiter.write(std::move(ev));
        m_panelMidiEvents.clear();
    }
}
