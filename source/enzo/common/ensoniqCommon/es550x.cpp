#include "es550x.hpp"

#include <algorithm>

ES550X::ES550X(const ChipParams& params)
    : m_master_clock(params.default_clock)
    , m_sample_rate(params.default_clock / (16 * 32))
    , m_interpolation_frac_bits(params.interpolation_frac_bits)
    , m_address_integer_bits(params.address_integer_bits)
    , m_output_channel_pairs(params.output_channel_pairs)
    , m_volume_total_bits(params.volume_total_bits)
{
    get_accum_mask(params.address_integer_bits, params.address_frac_bits);
}

void ES550X::base_reset()
{
    m_current_page = 0;
    m_active_voices = 0x1f;
    m_mode = 0;
    m_irqv = 0x80;
    m_sample_rate = m_master_clock / (16 * (m_active_voices + 1));
    m_sample_cycle_accum = 0;

    const uint32_t default_vol = 1u << (m_volume_total_bits - 1);

    for (uint8_t i = 0; i < NUM_VOICES_MAX; ++i)
    {
        m_voice[i] = Voice{};
        m_voice[i].index = i;
        m_voice[i].lvol = default_vol;
        m_voice[i].rvol = default_vol;
    }

    if (m_irq_cb)
        m_irq_cb(false);

    if (m_sample_rate_changed_cb)
        m_sample_rate_changed_cb(m_sample_rate);
}

void ES550X::tick_cpu_cycles(const uint32_t cpu_cycles, const uint32_t cpu_clock_hz)
{
    if (cpu_cycles == 0 || cpu_clock_hz == 0 || m_sample_rate == 0)
        return;

    m_sample_cycle_accum += static_cast<uint64_t>(cpu_cycles) * m_sample_rate;
    const uint32_t samples = static_cast<uint32_t>(m_sample_cycle_accum / cpu_clock_hz);
    m_sample_cycle_accum %= cpu_clock_hz;

    if (!samples)
        return;

    OutputFrame frame{};
    for (uint32_t i = 0; i < samples; ++i)
    {
        generate_output_frame(frame);
        if (m_output_cb)
            m_output_cb(frame);
    }
}

void ES550X::set_clock(const uint32_t hz)
{
    if (hz == 0)
        return;

    m_master_clock = hz;
    m_sample_rate = m_master_clock / (16 * (m_active_voices + 1));
    if (m_sample_rate_changed_cb)
        m_sample_rate_changed_cb(m_sample_rate);
}

void ES550X::get_accum_mask(const uint32_t address_integer, const uint32_t address_frac)
{
    m_address_acc_shift = static_cast<int8_t>(ADDRESS_FRAC_BIT_INTERNAL - address_frac);
    m_address_acc_mask = lshift_signed<uint64_t, int8_t>(
        ((((1ULL << address_integer) - 1ULL) << address_frac) | ((1ULL << address_frac) - 1ULL)),
        m_address_acc_shift);

    if (m_address_acc_shift > 0)
        m_address_acc_mask |= ((1ULL << m_address_acc_shift) - 1ULL);
}

void ES550X::update_irq_state()
{
    if (m_irq_cb)
        m_irq_cb(true);
}

void ES550X::update_internal_irq_state()
{
    m_irqv = 0x80;
    if (m_irq_cb)
        m_irq_cb(false);
}

uint16_t ES550X::read_sample(const Voice& voice, const uint32_t addr) const
{
    if (!m_sample_reader)
        return 0;

    return m_sample_reader(static_cast<uint8_t>(get_sample_bank(voice)),
        addr & ((1u << m_address_integer_bits) - 1));
}

int32_t ES550X::interpolate(const int32_t sample1, const int32_t sample2, uint64_t accum) const
{
    const uint32_t shifted = 1u << m_interpolation_frac_bits;
    const uint32_t discard = ADDRESS_FRAC_BIT_INTERNAL - m_interpolation_frac_bits;
    const uint32_t fraction = static_cast<uint32_t>(accum & ((1u << ADDRESS_FRAC_BIT_INTERNAL) - 1u)) >> discard;
    return static_cast<int32_t>((sample1 * static_cast<int32_t>(shifted - fraction) +
                                 sample2 * static_cast<int32_t>(fraction)) >> m_interpolation_frac_bits);
}

int32_t ES550X::decode_sample(const Voice&, const uint16_t sample) const
{
    return static_cast<int16_t>(sample);
}

static inline int32_t apply_lowpass(const int32_t out, const int32_t cutoff, const int32_t in)
{
    return ((static_cast<int32_t>(cutoff >> 4) * (out - in) / static_cast<int32_t>(1 << 12)) + in);
}

static inline int32_t apply_highpass(const int32_t out, const int32_t cutoff, const int32_t in, const int32_t prev)
{
    return out - prev + ((static_cast<int32_t>(cutoff >> 4) * in) / static_cast<int32_t>(1 << 13)) + in / 2;
}

void ES550X::apply_filters(Voice& voice, int32_t& sample) const
{
    sample = apply_lowpass(sample, static_cast<int32_t>(voice.k1), voice.o1n1);
    voice.o1n1 = sample;

    sample = apply_lowpass(sample, static_cast<int32_t>(voice.k1), voice.o2n1);
    voice.o2n2 = voice.o2n1;
    voice.o2n1 = sample;

    switch (get_lp(voice.control))
    {
    case 0:
        sample = apply_highpass(sample, static_cast<int32_t>(voice.k2), voice.o3n1, voice.o2n2);
        voice.o3n2 = voice.o3n1;
        voice.o3n1 = sample;

        sample = apply_highpass(sample, static_cast<int32_t>(voice.k2), voice.o4n1, voice.o3n2);
        voice.o4n1 = sample;
        break;

    case 1:
        sample = apply_lowpass(sample, static_cast<int32_t>(voice.k1), voice.o3n1);
        voice.o3n2 = voice.o3n1;
        voice.o3n1 = sample;

        sample = apply_highpass(sample, static_cast<int32_t>(voice.k2), voice.o4n1, voice.o3n2);
        voice.o4n1 = sample;
        break;

    case 2:
        sample = apply_lowpass(sample, static_cast<int32_t>(voice.k2), voice.o3n1);
        voice.o3n2 = voice.o3n1;
        voice.o3n1 = sample;

        sample = apply_lowpass(sample, static_cast<int32_t>(voice.k2), voice.o4n1);
        voice.o4n1 = sample;
        break;

    case 3:
        sample = apply_lowpass(sample, static_cast<int32_t>(voice.k1), voice.o3n1);
        voice.o3n2 = voice.o3n1;
        voice.o3n1 = sample;

        sample = apply_lowpass(sample, static_cast<int32_t>(voice.k2), voice.o4n1);
        voice.o4n1 = sample;
        break;
    }
}

// ES5505 envelope handling: no envelopes, just clear ecount
void ES550X::update_envelopes(Voice& voice) const
{
    voice.ecount = 0;
}

// ES5505-style loop end check: BLE alone treated as stop (no trans-wave, no LEI)
void ES550X::check_for_end_forward(Voice& voice, uint64_t& accum) const
{
    if (accum > voice.end)
    {
        if (voice.control & CONTROL_IRQE)
            voice.control |= CONTROL_IRQ;

        switch (voice.control & CONTROL_LOOPMASK)
        {
        case 0:
        case CONTROL_BLE:
            voice.control |= CONTROL_STOP0;
            break;

        case CONTROL_LPE:
            accum = (voice.start + (accum - voice.end)) & m_address_acc_mask;
            break;

        case CONTROL_LPE | CONTROL_BLE:
            accum = (voice.end - (accum - voice.end)) & m_address_acc_mask;
            voice.control ^= CONTROL_DIR;
            break;
        }
    }
}

void ES550X::check_for_end_reverse(Voice& voice, uint64_t& accum) const
{
    if (accum < voice.start)
    {
        if (voice.control & CONTROL_IRQE)
            voice.control |= CONTROL_IRQ;

        switch (voice.control & CONTROL_LOOPMASK)
        {
        case 0:
        case CONTROL_BLE:
            voice.control |= CONTROL_STOP0;
            break;

        case CONTROL_LPE:
            accum = (voice.end - (voice.start - accum)) & m_address_acc_mask;
            break;

        case CONTROL_LPE | CONTROL_BLE:
            accum = (voice.start + (voice.start - accum)) & m_address_acc_mask;
            voice.control ^= CONTROL_DIR;
            break;
        }
    }
}

void ES550X::generate_pcm(Voice& voice, int32_t* dest) const
{
    const uint32_t freqcount = static_cast<uint32_t>(voice.freqcount);
    uint64_t accum = voice.accum & m_address_acc_mask;

    if (!(voice.control & CONTROL_STOPMASK))
    {
        if (!(voice.control & CONTROL_DIR))
        {
            int32_t val1 = decode_sample(voice, read_sample(voice, static_cast<uint32_t>(get_integer_addr(accum))));
            int32_t val2 = decode_sample(voice, read_sample(voice, static_cast<uint32_t>(get_integer_addr(accum, 1))));

            val1 = interpolate(val1, val2, accum);
            accum = (accum + freqcount) & m_address_acc_mask;

            apply_filters(voice, val1);

            if (voice.ecount != 0)
                update_envelopes(voice);

            dest[0] += scale_sample(voice, val1, voice.lvol, true);
            dest[1] += scale_sample(voice, val1, voice.rvol, false);

            check_for_end_forward(voice, accum);
        }
        else
        {
            int32_t val1 = decode_sample(voice, read_sample(voice, static_cast<uint32_t>(get_integer_addr(accum))));
            int32_t val2 = decode_sample(voice, read_sample(voice, static_cast<uint32_t>(get_integer_addr(accum, 1))));

            val1 = interpolate(val1, val2, accum);
            accum = (accum - freqcount) & m_address_acc_mask;

            apply_filters(voice, val1);

            if (voice.ecount != 0)
                update_envelopes(voice);

            dest[0] += scale_sample(voice, val1, voice.lvol, true);
            dest[1] += scale_sample(voice, val1, voice.rvol, false);

            check_for_end_reverse(voice, accum);
        }
    }
    else
    {
        if (voice.ecount != 0)
            update_envelopes(voice);
    }

    // ES5506 slow-envelope mode expects FILTCOUNT to advance every sample slot.
    voice.filtcount++;
    voice.accum = accum;
}

void ES550X::generate_irq(Voice& voice, const int v)
{
    if (voice.control & CONTROL_IRQ)
    {
        if (m_irqv & 0x80)
        {
            // IRQV carries a six-bit voice number. NUM_VOICES_MAX is 48,
            // not a power of two: masking with 47 aliases voices 16..31.
            m_irqv = static_cast<uint8_t>(v & 0x3f);
            voice.control &= ~CONTROL_IRQ;
            update_irq_state();
        }
    }
}

// ES5505-style output frame: no CMPD check, no start==end check
void ES550X::generate_output_frame(OutputFrame& frame)
{
    frame.fill(0);

    for (int v = 0; v <= m_active_voices; ++v)
    {
        Voice& voice = m_voice[v];
        const int channel = static_cast<int>(get_ca(voice.control));
        const int l = (channel % static_cast<int>(m_output_channel_pairs)) << 1;

        generate_pcm(voice, &frame[l]);
        generate_irq(voice, v);
    }
}
