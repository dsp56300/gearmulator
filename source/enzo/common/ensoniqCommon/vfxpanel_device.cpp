#include "vfxpanel_device.hpp"
#include "vfd_font.h"

#include <algorithm>
#include <cstring>

// ---- Static button mapping tables ----

static const VFXPanelDevice::ButtonMapping kVfxButtonMapping = {
    {
        // Voice edit
        0x82,  // ProgramControl
        0x83,  // Write
        0x84,  // Wave
        0x85,  // SelectVoice
        0x86,  // ModMixer
        0x87,  // EditEffects
        0x88,  // Compare
        0x89,  // Copy
        0x8A,  // Lfo
        0x8B,  // Pitch
        0x8C,  // Env1
        0x8D,  // PitchMod
        0x8E,  // Env2
        0x8F,  // Filters
        0x90,  // Env3
        0x91,  // Output
        // Sequencer
        0x92,  // SeqControl
        0x93,  // Rec
        0x96,  // StopCont
        0x97,  // Play
        0xA0,  // Click
        0xA1,  // Locate
        // System
        0x94,  // Master
        0x95,  // Storage
        0x98,  // MidiControl
        0x9A,  // PatchSelect
        0x9B,  // Midi
        0x9C,  // SystemEffects
        0x9D,  // ReplaceProgram
        // Bank select
        0x9E,  // Bank1_6
        0x9F,  // Bank7_12
        // Performance
        0xA4,  // Volume
        0xA5,  // Pan
        0xA6,  // Timbre
        0xA7,  // KeyZone
        0xA8,  // Transpose
        0xA9,  // Release
        // Display soft buttons
        0xBA,  // DisplayAboveLeft
        0xAA,  // DisplayAboveCenter
        0xAB,  // DisplayAboveRight
        0xB2,  // DisplayBelowLeft
        0xAC,  // DisplayBelowMiddle
        0xAD,  // DisplayBelowRight
        // Storage select
        0xB3,  // StorageSeq
        0xB4,  // CartBankSet
        0xB5,  // Sounds
        0xB6,  // Presets
        // Sequencer mode
        0xBB,  // SequencerSeq
        0xBC,  // Song
        0xBD,  // Track
        // Numeric
        0xB7,  // Num0
        0xB8,  // Num1
        0xB9,  // Num2
        0xAE,  // Num3
        0xAF,  // Num4
        0xB0,  // Num5
        0xB1,  // Num6
        0xA3,  // Num7
        0xA2,  // Num8
        0x99,  // Num9
        // Increment/Decrement
        0xBE,  // ValueUp
        0xBF,  // ValueDown
        // Special
        -1,    // MidiNote
    },
    "VFX"
};

const VFXPanelDevice::ButtonMapping& VFXPanelDevice::vfx_button_mapping()
{
    return kVfxButtonMapping;
}

VFXPanelDevice::VFXPanelDevice(const ButtonMapping* mapping)
    : m_mapping(mapping ? mapping : &kVfxButtonMapping)
{
}

void VFXPanelDevice::clear()
{
    m_cursx = 0;
    m_cursy = 0;
    m_savedx = 0;
    m_savedy = 0;
    m_curattr = AT_NORMAL;
    m_lastchar = 0;
    std::memset(m_chars, 0, sizeof(m_chars));
    std::memset(m_attrs, 0, sizeof(m_attrs));
}

void VFXPanelDevice::cursor_left()
{
    --m_cursx;
    if (m_cursx < 0)
    {
        m_cursx += kCols;
        --m_cursy;
        if (m_cursy < 0)
            m_cursy += kRows;
    }
}

void VFXPanelDevice::cursor_right()
{
    ++m_cursx;
    if (m_cursx >= kCols)
    {
        m_cursx -= kCols;
        ++m_cursy;
        if (m_cursy >= kRows)
            m_cursy -= kRows;
    }
}

void VFXPanelDevice::write_char(const uint8_t data)
{
    if (m_lastchar == 0xfa)
    {
        for (int row = 0; row < kRows; ++row)
        {
            for (int col = 0; col < kCols; ++col)
            {
                if (m_cursy == row && col >= m_cursx && col < (m_cursx + data))
                    m_attrs[row][col] |= AT_UNDERLINE;
                else
                    m_attrs[row][col] &= ~AT_UNDERLINE;
            }
        }

        m_lastchar = 0;
        return;
    }
    if (m_lastchar == 0xff)
    {
        m_lastchar = 0;
        return;
    }

    m_lastchar = data;

    if (data >= 0x80 && data < 0xd0)
    {
        m_cursy = ((data & 0x7f) >= 40) ? 1 : 0;
        m_cursx = (data & 0x7f) % 40;
        return;
    }

    if (data >= 0xd0)
    {
        switch (data)
        {
        case 0xd0: m_curattr |= AT_BLINK; break;
        case 0xd1: m_curattr = 0; break;
        case 0xd2: m_curattr |= AT_BLINK | AT_UNDERLINE; break;
        case 0xd3: m_curattr |= AT_UNDERLINE; break;
        case 0xd4: cursor_right(); break;
        case 0xd5: cursor_left(); break;
        case 0xd6: clear(); break;
        case 0xe8: m_curattr = 0; break;
        case 0xf5: m_savedx = m_cursx; m_savedy = m_cursy; break;
        case 0xf6: m_cursx = m_savedx; m_cursy = m_savedy; m_curattr = m_attrs[m_cursy][m_cursx]; break;
        case 0xfd: clear(); break;
        case 0xff: break;
        default: break;
        }
        return;
    }

    if (data >= 0x20 && data <= 0x5f)
    {
        m_chars[m_cursy][m_cursx] = static_cast<uint8_t>(data - ' ');
        m_attrs[m_cursy][m_cursx] = m_curattr;
        cursor_right();
    }
}

void VFXPanelDevice::rx_byte(const uint8_t data)
{
    write_char(data);

    if (m_expect_calibration_second_byte)
    {
        if (data == 0xfd && m_tx_byte_cb)
            m_tx_byte_cb(0xff);
        m_expect_calibration_second_byte = false;
    }
    else if (m_expect_light_second_byte)
    {
        const int light_number = data & 0x3f;
        if (light_number >= 0 && light_number < static_cast<int>(m_light_states.size()))
            m_light_states[light_number] = (data & 0xc0) >> 6;
        m_expect_light_second_byte = false;
    }
    else if (data == 0xfb)
    {
        m_expect_calibration_second_byte = true;
    }
    else if (data == 0xff)
    {
        m_expect_light_second_byte = true;
    }
}

// ---- Callbacks ----

void VFXPanelDevice::set_tx_byte_callback(std::function<void(uint8_t)> cb)
{
    m_tx_byte_cb = std::move(cb);
}

void VFXPanelDevice::set_midi_tx_byte_callback(std::function<void(uint8_t)> cb)
{
    m_midi_tx_byte_cb = std::move(cb);
}

void VFXPanelDevice::set_analog_callback(std::function<void(int, uint16_t)> cb)
{
    m_analog_cb = std::move(cb);
}

// ---- Input enable ----

void VFXPanelDevice::set_input_enabled(const bool enabled)
{
    m_input_enabled = enabled;
    if (!m_input_enabled)
    {
        m_button_down.clear();
        m_midi_note_on = false;
    }
}

// ---- Button mapping ----

int VFXPanelDevice::key_to_button_code(const Key key) const
{
    const auto idx = static_cast<size_t>(key);
    if (idx >= static_cast<size_t>(Key::_Count))
        return -1;
    return m_mapping->codes[idx];
}

// ---- Button event protocol ----
// Sends two bytes via panel serial: button code (bit 7 = pressed), then 0x00

void VFXPanelDevice::emit_button_event(const int button, const bool pressed)
{
    if (button < 0 || button > 0xff)
        return;
    if (!m_tx_byte_cb)
        return;

    const auto it = m_button_down.find(button);
    const bool already = (it != m_button_down.end()) ? it->second : false;
    if (already == pressed)
        return;

    m_button_down[button] = pressed;
    const uint8_t first = pressed ? static_cast<uint8_t>(button) : static_cast<uint8_t>(button & 0x7f);
    m_tx_byte_cb(first);
    m_tx_byte_cb(0x00);
}

// ---- MIDI note (standard MIDI via DUART port A) ----

void VFXPanelDevice::emit_midi_note_event(const bool key_down)
{
    if (!m_midi_tx_byte_cb)
        return;

    if (key_down)
    {
        if (m_midi_note_on)
            return;
        m_midi_note_on = true;
        m_midi_tx_byte_cb(0x90);
        m_midi_tx_byte_cb(72-(12*0));
        m_midi_tx_byte_cb(127);
    }
    else
    {
        if (!m_midi_note_on)
            return;
        m_midi_note_on = false;
        m_midi_tx_byte_cb(0x80);
        m_midi_tx_byte_cb(72-(12*0));
        m_midi_tx_byte_cb(0);
    }
}

void VFXPanelDevice::handle_key(const Key key, const bool pressed)
{
    if (!m_input_enabled)
        return;

    if (key == Key::MidiNote)
        emit_midi_note_event(pressed);
    else
        emit_button_event(key_to_button_code(key), pressed);
}

// ---- Native keyboard protocol (panel serial, same bus as buttons) ----
// The firmware distinguishes keys from buttons by the second byte:
//   buttons always send 0x00, keys send velocity/0x40/pressure.

void VFXPanelDevice::key_down(const uint8_t key, const uint8_t velocity)
{
    if (!m_tx_byte_cb)
        return;
    const uint8_t vel = std::clamp<uint8_t>(velocity, 1, 127);
    m_tx_byte_cb(0x80 | (key & 0x3f));
    m_tx_byte_cb(vel);
}

void VFXPanelDevice::key_up(const uint8_t key)
{
    if (!m_tx_byte_cb)
        return;
    m_tx_byte_cb(key & 0x3f);
    m_tx_byte_cb(0x40);
}

void VFXPanelDevice::key_pressure(const uint8_t key, const uint8_t pressure)
{
    if (!m_tx_byte_cb)
        return;
    const uint8_t p = std::min<uint8_t>(pressure, 127);
    m_tx_byte_cb(0x40 | (key & 0x3f));
    m_tx_byte_cb(p);
}

// ---- Analog ----

void VFXPanelDevice::set_analog_value(const int channel, const uint16_t value)
{
    if (channel < 0 || channel >= kAnalogChannels)
        return;
    if (m_analog_cb)
        m_analog_cb(channel, value & 0x03ff);
}

// ---- Floppy ----

void VFXPanelDevice::set_floppy_active(const bool active)
{
    m_floppy_active = active;
}

// ---- Snapshot ----

void VFXPanelDevice::snapshot(const uint32_t now_ms, Snapshot& out)
{
    if (now_ms - m_last_blink_ms >= 250)
    {
        m_last_blink_ms = now_ms;
        m_blink_phase = (m_blink_phase + 1) & 3;
    }

    out.blink_on = (m_blink_phase & 2) != 0;
    out.lights = m_light_states;
    out.floppy_active = m_floppy_active;
    for (int row = 0; row < kRows; ++row)
    {
        for (int col = 0; col < kCols; ++col)
        {
            const size_t idx = static_cast<size_t>(row * kCols + col);
            out.chars[idx] = m_chars[row][col];
            out.attrs[idx] = m_attrs[row][col];

            const uint8_t c = m_chars[row][col];
            const uint8_t attr = m_attrs[row][col];
            const uint16_t char_segs = vfd_font[c < 96 ? c : 0];
            uint16_t segs;

            if ((attr & AT_BLINK) && !out.blink_on)
            {
                if (attr & AT_UNDERLINE)
                    segs = char_segs; // blink underline off, keep character
                else
                    segs = 0; // blink entire character off
            }
            else
            {
                segs = char_segs;
                if (attr & AT_UNDERLINE)
                    segs |= 0x8000;
            }
            out.vfd_segments[idx] = segs;
        }
    }
}
