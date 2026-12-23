#include "es5505.hpp"

static constexpr uint32_t ADDRESS_INTEGER_BIT_ES5505 = 20;
static constexpr uint32_t ADDRESS_FRAC_BIT_ES5505 = 9;

ES5505::ES5505()
    : ES550X({
        ADDRESS_INTEGER_BIT_ES5505,  // address_integer_bits
        ADDRESS_FRAC_BIT_ES5505,     // address_frac_bits
        9,                           // interpolation_frac_bits
        16,                          // volume_total_bits (full 16-bit float; default vol = 0x8000)
        10000000,                    // default_clock
        4                            // output_channel_pairs
    })
{
    reset();
}

void ES5505::reset()
{
    base_reset();   // default volume (0x8000) is derived from volume_total_bits in base_reset()
}

int32_t ES5505::scale_sample(Voice&, const int32_t sample, const uint32_t volume, const bool) const
{
    // Volume is decoded as a 16-bit float: 4-bit exponent [15:12] + 8-bit mantissa [11:4] (implicit
    // leading 1), low 4 bits [3:0] sub-mantissa that the firmware ramps for fine envelope control.
    //
    // The original OTIS ES5505 manual specifies an *8-bit* volume (4-bit exp + 4-bit mantissa, high
    // byte only) and MAME models exactly that. But the SD-1 ships OTISR2 (the rev-2 die), which
    // widened the volume to this 16-bit format — measured on silicon: the firmware ramps a full
    // 16-bit value and the dry output steps ~1% (min 1/256), not the ~4% an 8-bit volume floors at
    // (see doc/es5505_otisr2_volume.md and es5510_investigation/la_capture). This 16-bit decode is
    // BACKWARD-COMPATIBLE: with the low byte 0 (original-OTIS firmware) it reduces bit-for-bit to the
    // 4+4 result, so it's safe for plain OTIS too. The old per-sample IIR "volume smoothing" only
    // existed to mask the truncation artifact and is gone with it.
    const uint32_t exponent = (volume >> 12) & 0x0fu;
    const uint32_t mantissa = (volume >> 4) & 0xffu;
    const uint32_t gain = (0x100u + mantissa) << exponent;          // up to 0x1ff << 15 ~= 2^24
    const int64_t product = static_cast<int64_t>(sample) * static_cast<int64_t>(gain);
    return static_cast<int32_t>(product >> 24);
}

// ---- Register write: low page ----

void ES5505::reg_write_low(Voice& voice, const uint32_t offset, const uint16_t data, const uint16_t mem_mask)
{
    switch (offset)
    {
    case 0x00: // CR
        voice.control |= 0xf000;
        if (accessing_low(mem_mask))
        {
            voice.control &= ~0x00ff;
            voice.control |= (data & 0x00ff);
        }
        if (accessing_high(mem_mask))
            voice.control = (voice.control & ~0x0f00) | (data & 0x0f00);
        break;

    case 0x01: // FC
        if (accessing_low(mem_mask))
            voice.freqcount = (voice.freqcount & ~get_address_acc_shifted_val(0x00fe, 1)) |
                              (get_address_acc_shifted_val((data & 0x00fe), 1));
        if (accessing_high(mem_mask))
            voice.freqcount = (voice.freqcount & ~get_address_acc_shifted_val(0xff00, 1)) |
                              (get_address_acc_shifted_val((data & 0xff00), 1));
        break;

    case 0x02: // STRT (hi)
        if (accessing_low(mem_mask))
            voice.start = (voice.start & ~get_address_acc_shifted_val(0x00ff0000)) |
                          (get_address_acc_shifted_val((data & 0x00ff) << 16));
        if (accessing_high(mem_mask))
            voice.start = (voice.start & ~get_address_acc_shifted_val(0x1f000000)) |
                          (get_address_acc_shifted_val((data & 0x1f00) << 16));
        break;

    case 0x03: // STRT (lo)
        if (accessing_low(mem_mask))
            voice.start = (voice.start & ~get_address_acc_shifted_val(0x000000e0)) |
                          (get_address_acc_shifted_val(data & 0x00e0));
        if (accessing_high(mem_mask))
            voice.start = (voice.start & ~get_address_acc_shifted_val(0x0000ff00)) |
                          (get_address_acc_shifted_val(data & 0xff00));
        break;

    case 0x04: // END (hi)
        if (accessing_low(mem_mask))
            voice.end = (voice.end & ~get_address_acc_shifted_val(0x00ff0000)) |
                        (get_address_acc_shifted_val((data & 0x00ff) << 16));
        if (accessing_high(mem_mask))
            voice.end = (voice.end & ~get_address_acc_shifted_val(0x1f000000)) |
                        (get_address_acc_shifted_val((data & 0x1f00) << 16));
        break;

    case 0x05: // END (lo)
        if (accessing_low(mem_mask))
            voice.end = (voice.end & ~get_address_acc_shifted_val(0x000000e0)) |
                        (get_address_acc_shifted_val(data & 0x00e0));
        if (accessing_high(mem_mask))
            voice.end = (voice.end & ~get_address_acc_shifted_val(0x0000ff00)) |
                        (get_address_acc_shifted_val(data & 0xff00));
        break;

    case 0x06: // K2
        if (accessing_low(mem_mask))
            voice.k2 = (voice.k2 & ~0x00f0) | (data & 0x00f0);
        if (accessing_high(mem_mask))
            voice.k2 = (voice.k2 & ~0xff00) | (data & 0xff00);
        break;

    case 0x07: // K1
        if (accessing_low(mem_mask))
            voice.k1 = (voice.k1 & ~0x00f0) | (data & 0x00f0);
        if (accessing_high(mem_mask))
            voice.k1 = (voice.k1 & ~0xff00) | (data & 0xff00);
        break;

    case 0x08: // LVOL — keep the full 16-bit volume the firmware writes (see scale_sample)
        if (accessing_high(mem_mask))
            voice.lvol = (voice.lvol & ~0xff00u) | (data & 0xff00u);
        if (accessing_low(mem_mask))
            voice.lvol = (voice.lvol & ~0x00ffu) | (data & 0x00ffu);
        break;

    case 0x09: // RVOL
        if (accessing_high(mem_mask))
            voice.rvol = (voice.rvol & ~0xff00u) | (data & 0xff00u);
        if (accessing_low(mem_mask))
            voice.rvol = (voice.rvol & ~0x00ffu) | (data & 0x00ffu);
        break;

    case 0x0a: // ACC (hi)
        if (accessing_low(mem_mask))
            voice.accum = (voice.accum & ~get_address_acc_shifted_val(0x00ff0000)) |
                          (get_address_acc_shifted_val((data & 0x00ff) << 16));
        if (accessing_high(mem_mask))
            voice.accum = (voice.accum & ~get_address_acc_shifted_val(0x1f000000)) |
                          (get_address_acc_shifted_val((data & 0x1f00) << 16));
        break;

    case 0x0b: // ACC (lo)
        if (accessing_low(mem_mask))
            voice.accum = (voice.accum & ~get_address_acc_shifted_val(0x000000ff)) |
                          (get_address_acc_shifted_val(data & 0x00ff));
        if (accessing_high(mem_mask))
            voice.accum = (voice.accum & ~get_address_acc_shifted_val(0x0000ff00)) |
                          (get_address_acc_shifted_val(data & 0xff00));
        break;

    case 0x0d: // ACT
        if (accessing_low(mem_mask))
        {
            m_active_voices = data & 0x1f;
            m_sample_rate = m_master_clock / (16 * (m_active_voices + 1));
            if (m_sample_rate_changed_cb)
                m_sample_rate_changed_cb(m_sample_rate);
        }
        break;

    case 0x0f: // PAGE
        if (accessing_low(mem_mask))
            m_current_page = data & 0x7f;
        break;

    default:
        break;
    }
}

// ---- Register write: high page ----

void ES5505::reg_write_high(Voice& voice, const uint32_t offset, const uint16_t data, const uint16_t mem_mask)
{
    switch (offset)
    {
    case 0x00: // CR
        voice.control |= 0xf000;
        if (accessing_low(mem_mask))
            voice.control = (voice.control & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.control = (voice.control & ~0x0f00) | (data & 0x0f00);
        break;

    case 0x01: // O4(n-1)
        if (accessing_low(mem_mask))
            voice.o4n1 = (voice.o4n1 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o4n1 = static_cast<int16_t>((voice.o4n1 & ~0xff00) | (data & 0xff00));
        break;

    case 0x02: // O3(n-1)
        if (accessing_low(mem_mask))
            voice.o3n1 = (voice.o3n1 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o3n1 = static_cast<int16_t>((voice.o3n1 & ~0xff00) | (data & 0xff00));
        break;

    case 0x03: // O3(n-2)
        if (accessing_low(mem_mask))
            voice.o3n2 = (voice.o3n2 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o3n2 = static_cast<int16_t>((voice.o3n2 & ~0xff00) | (data & 0xff00));
        break;

    case 0x04: // O2(n-1)
        if (accessing_low(mem_mask))
            voice.o2n1 = (voice.o2n1 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o2n1 = static_cast<int16_t>((voice.o2n1 & ~0xff00) | (data & 0xff00));
        break;

    case 0x05: // O2(n-2)
        if (accessing_low(mem_mask))
            voice.o2n2 = (voice.o2n2 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o2n2 = static_cast<int16_t>((voice.o2n2 & ~0xff00) | (data & 0xff00));
        break;

    case 0x06: // O1(n-1)
        if (accessing_low(mem_mask))
            voice.o1n1 = (voice.o1n1 & ~0x00ff) | (data & 0x00ff);
        if (accessing_high(mem_mask))
            voice.o1n1 = static_cast<int16_t>((voice.o1n1 & ~0xff00) | (data & 0xff00));
        break;

    case 0x0d: // ACT
        if (accessing_low(mem_mask))
        {
            m_active_voices = data & 0x1f;
            m_sample_rate = m_master_clock / (16 * (m_active_voices + 1));
            if (m_sample_rate_changed_cb)
                m_sample_rate_changed_cb(m_sample_rate);
        }
        break;

    case 0x0f: // PAGE
        if (accessing_low(mem_mask))
            m_current_page = data & 0x7f;
        break;

    default:
        break;
    }
}

// ---- Register write: test page ----

void ES5505::reg_write_test(Voice& /*voice*/, const uint32_t offset, const uint16_t data, const uint16_t mem_mask)
{
    switch (offset)
    {
    case 0x08: // SERMODE
        m_mode |= 0x7f8;
        if (accessing_high(mem_mask))
            m_mode = (m_mode & ~0xf800) | (data & 0xf800);
        if (accessing_low(mem_mask))
            m_mode = (m_mode & ~0x0007) | (data & 0x0007);
        break;

    case 0x0d: // ACT
        if (accessing_low(mem_mask))
        {
            m_active_voices = data & 0x1f;
            m_sample_rate = m_master_clock / (16 * (m_active_voices + 1));
            if (m_sample_rate_changed_cb)
                m_sample_rate_changed_cb(m_sample_rate);
        }
        break;

    case 0x0f: // PAGE
        if (accessing_low(mem_mask))
            m_current_page = data & 0x7f;
        break;

    default:
        break;
    }
}

void ES5505::write(const uint32_t word_offset, const uint16_t data, const uint16_t mem_mask)
{
    const uint32_t reg = word_offset & 0x0f;

    Voice& voice = m_voice[m_current_page & 0x1f];
    const bool low_page = (m_current_page < 0x20);

    if (low_page)
        reg_write_low(voice, reg, data, mem_mask);
    else if (m_current_page < 0x40)
        reg_write_high(voice, reg, data, mem_mask);
    else
        reg_write_test(voice, reg, data, mem_mask);
}

// ---- Register read: low page ----

uint16_t ES5505::reg_read_low(Voice& voice, const uint32_t offset)
{
    switch (offset)
    {
    case 0x00: return static_cast<uint16_t>(voice.control | 0xf000);
    case 0x01: return static_cast<uint16_t>(get_address_acc_res(voice.freqcount, 1));
    case 0x02: return static_cast<uint16_t>(get_address_acc_res(voice.start) >> 16);
    case 0x03: return static_cast<uint16_t>(get_address_acc_res(voice.start));
    case 0x04: return static_cast<uint16_t>(get_address_acc_res(voice.end) >> 16);
    case 0x05: return static_cast<uint16_t>(get_address_acc_res(voice.end));
    case 0x06: return static_cast<uint16_t>(voice.k2);
    case 0x07: return static_cast<uint16_t>(voice.k1);
    case 0x08: return static_cast<uint16_t>(voice.lvol);   // full 16-bit volume
    case 0x09: return static_cast<uint16_t>(voice.rvol);
    case 0x0a: return static_cast<uint16_t>(get_address_acc_res(voice.accum) >> 16);
    case 0x0b: return static_cast<uint16_t>(get_address_acc_res(voice.accum));
    case 0x0d: return m_active_voices;
    case 0x0e:
    {
        const uint16_t result = m_irqv;
        update_internal_irq_state();
        return result;
    }
    case 0x0f: return m_current_page;
    default: return 0;
    }
}

// ---- Register read: high page ----

uint16_t ES5505::reg_read_high(Voice& voice, const uint32_t offset)
{
    switch (offset)
    {
    case 0x00: return static_cast<uint16_t>(voice.control | 0xf000);
    case 0x01: return static_cast<uint16_t>(voice.o4n1);
    case 0x02: return static_cast<uint16_t>(voice.o3n1);
    case 0x03: return static_cast<uint16_t>(voice.o3n2);
    case 0x04: return static_cast<uint16_t>(voice.o2n1);
    case 0x05: return static_cast<uint16_t>(voice.o2n2);
    case 0x06: return static_cast<uint16_t>(voice.o1n1);
    case 0x0d: return m_active_voices;
    case 0x0e:
    {
        const uint16_t result = m_irqv;
        update_internal_irq_state();
        return result;
    }
    case 0x0f: return m_current_page;
    default: return 0;
    }
}

// ---- Register read: test page ----

uint16_t ES5505::reg_read_test(Voice& /*voice*/, const uint32_t offset)
{
    switch (offset)
    {
    case 0x08: return static_cast<uint16_t>(m_mode | 0x7f8);
    case 0x09:
        if (m_read_port_cb)
            return static_cast<uint16_t>(m_read_port_cb() & 0xffc0);
        return 0;
    case 0x0d: return m_active_voices;
    case 0x0e:
    {
        const uint16_t result = m_irqv;
        update_internal_irq_state();
        return result;
    }
    case 0x0f: return m_current_page;
    default: return 0;
    }
}

uint16_t ES5505::read(const uint32_t word_offset)
{
    Voice& voice = m_voice[m_current_page & 0x1f];

    if (m_current_page < 0x20)
        return reg_read_low(voice, word_offset & 0x0f);
    if (m_current_page < 0x40)
        return reg_read_high(voice, word_offset & 0x0f);
    return reg_read_test(voice, word_offset & 0x0f);
}

uint8_t ES5505::read8(const uint32_t byte_offset)
{
    const uint16_t word = read((byte_offset >> 1) & 0x0f);
    return (byte_offset & 1) ? static_cast<uint8_t>(word & 0xff) : static_cast<uint8_t>((word >> 8) & 0xff);
}

void ES5505::write8(const uint32_t byte_offset, const uint8_t data)
{
    const uint32_t word_offset = (byte_offset >> 1) & 0x0f;
    if (byte_offset & 1)
    {
        write(word_offset, data, 0xff00);
    }
    else
    {
        write(word_offset, static_cast<uint16_t>(data << 8), 0x00ff);
    }
}
