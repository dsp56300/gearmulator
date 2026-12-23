#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <unordered_map>

class VFXPanelDevice
{
public:
    static constexpr uint8_t AT_NORMAL = 0x00;
    static constexpr uint8_t AT_UNDERLINE = 0x01;
    static constexpr uint8_t AT_BLINK = 0x02;

    static constexpr int kRows = 2;
    static constexpr int kCols = 40;

    // Analog channel indices (selected by DUART output port bits 0-2, read by OTIS ADC)
    // All values are 10-bit (0-1023)
    static constexpr int kAnalogChannels   = 8;
    static constexpr int kAnalogPitchBend  = 0;  // center = 511
    static constexpr int kAnalogPatchSelect = 1; // 0 = none, 250 per step
    static constexpr int kAnalogModWheel   = 2;  // 1023 = bottom/off
    static constexpr int kAnalogDataEntry  = 3;  // slider
    static constexpr int kAnalogPedal      = 4;  // CV pedal input
    static constexpr int kAnalogVolume     = 5;  // 1023 = full
    static constexpr int kAnalogBattery    = 6;  // internal monitoring
    static constexpr int kAnalogReference  = 7;  // internal reference

    static constexpr int kNumLights = 16;

    enum class Key
    {
        // Voice edit
        ProgramControl,
        Write,
        Wave,
        SelectVoice,
        ModMixer,
        EditEffects,
        Compare,
        Copy,
        Lfo,
        Pitch,
        Env1,
        PitchMod,
        Env2,
        Filters,
        Env3,
        Output,
        // Sequencer
        SeqControl,
        Rec,
        StopCont,
        Play,
        Click,
        Locate,
        // System
        Master,
        Storage,
        MidiControl,
        PatchSelect,
        Midi,
        SystemEffects,
        ReplaceProgram,
        // Bank select
        Bank1_6,
        Bank7_12,
        // Performance
        Volume,
        Pan,
        Timbre,
        KeyZone,
        Transpose,
        Release,
        // Display soft buttons
        DisplayAboveLeft,
        DisplayAboveCenter,
        DisplayAboveRight,
        DisplayBelowLeft,
        DisplayBelowMiddle,
        DisplayBelowRight,
        // Storage select
        StorageSeq,
        CartBankSet,
        Sounds,
        Presets,
        // Sequencer mode
        SequencerSeq,
        Song,
        Track,
        // Numeric
        Num0,
        Num1,
        Num2,
        Num3,
        Num4,
        Num5,
        Num6,
        Num7,
        Num8,
        Num9,
        // Increment/Decrement
        ValueUp,
        ValueDown,
        // Special
        MidiNote,
        _Count,
    };

    struct ButtonMapping
    {
        std::array<int, static_cast<size_t>(Key::_Count)> codes;  // -1 = unmapped
        const char* name;
    };

    static const ButtonMapping& vfx_button_mapping();

    explicit VFXPanelDevice(const ButtonMapping* mapping = nullptr);

    struct Snapshot
    {
        // LCD debug view (character indices + attributes)
        std::array<uint8_t, kRows * kCols> chars{};
        std::array<uint8_t, kRows * kCols> attrs{};
        // VFD segment view (16-bit per cell: bits 0-13 = segments, 14 = dot, 15 = underline)
        std::array<uint16_t, kRows * kCols> vfd_segments{};
        std::array<uint8_t, kNumLights> lights{};
        bool blink_on = false;
        bool floppy_active = false;
    };

    // --- Incoming data from motherboard (DUART port B TX -> panel RX) ---
    void rx_byte(uint8_t data);

    // --- Callbacks ---
    void set_tx_byte_callback(std::function<void(uint8_t)> cb);       // panel serial -> DUART port B RX
    void set_midi_tx_byte_callback(std::function<void(uint8_t)> cb);  // MIDI bytes -> DUART port A RX
    void set_analog_callback(std::function<void(int, uint16_t)> cb);  // analog channel + 10-bit value

    // --- Button input ---
    void set_input_enabled(bool enabled);
    void handle_key(Key key, bool pressed);

    // --- Native keyboard protocol (sent via panel serial, same as buttons) ---
    // key = 0-60 (C2-C7 on 61-key keyboard), velocity/pressure = 0-127
    void key_down(uint8_t key, uint8_t velocity);
    void key_up(uint8_t key);
    void key_pressure(uint8_t key, uint8_t pressure);

    // --- Analog input (10-bit, 0-1023) ---
    void set_analog_value(int channel, uint16_t value);

    // --- Floppy activity indicator (directly controlled, not via serial protocol) ---
    void set_floppy_active(bool active);

    // --- State readout ---
    void snapshot(uint32_t now_ms, Snapshot& out);

private:
    void clear();
    void cursor_left();
    void cursor_right();
    void write_char(uint8_t data);
    int key_to_button_code(Key key) const;
    void emit_button_event(int button, bool pressed);
    void emit_midi_note_event(bool key_down);

    // Display state
    int m_cursx = 0;
    int m_cursy = 0;
    int m_savedx = 0;
    int m_savedy = 0;
    uint8_t m_curattr = AT_NORMAL;
    uint8_t m_lastchar = 0;
    uint8_t m_chars[kRows][kCols]{};
    uint8_t m_attrs[kRows][kCols]{};

    // Protocol state
    bool m_expect_calibration_second_byte = false;
    bool m_expect_light_second_byte = false;

    // LED state
    std::array<uint8_t, kNumLights> m_light_states{};
    uint8_t m_blink_phase = 0;
    uint32_t m_last_blink_ms = 0;

    // Floppy
    bool m_floppy_active = false;

    // Callbacks
    std::function<void(uint8_t)> m_tx_byte_cb;
    std::function<void(uint8_t)> m_midi_tx_byte_cb;
    std::function<void(int, uint16_t)> m_analog_cb;

    // Button mapping
    const ButtonMapping* m_mapping = nullptr;

    // Input state
    std::unordered_map<int, bool> m_button_down;
    bool m_midi_note_on = false;
    bool m_input_enabled = true;
};
