#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

class ES550X
{
public:
    static constexpr int MAX_OUTPUT_CHANNELS = 12;
    using OutputFrame = std::array<int32_t, MAX_OUTPUT_CHANNELS>;

    virtual ~ES550X() = default;

    void tick_cpu_cycles(uint32_t cpu_cycles, uint32_t cpu_clock_hz);
    void set_clock(uint32_t hz);

    void set_irq_callback(std::function<void(bool)> cb) { m_irq_cb = std::move(cb); }
    void set_read_port_callback(std::function<uint16_t()> cb) { m_read_port_cb = std::move(cb); }
    void set_sample_rate_changed_callback(std::function<void(uint32_t)> cb) { m_sample_rate_changed_cb = std::move(cb); }
    void set_output_callback(std::function<void(const OutputFrame&)> cb) { m_output_cb = std::move(cb); }

    // bank is 0-3 (ES5506) or 0-1 (ES5505), addr is word address
    void set_sample_reader(std::function<uint16_t(uint8_t bank, uint32_t addr)> cb) { m_sample_reader = std::move(cb); }

    uint8_t get_current_page() const { return m_current_page; }
    uint8_t get_active_voices() const { return m_active_voices; }
    uint32_t get_sample_rate() const { return m_sample_rate; }

protected:
    static constexpr uint8_t NUM_VOICES_MAX = 48;

    // Control register bits shared between ES5505 and ES5506
    static constexpr uint32_t CONTROL_IRQ      = 0x00000080;
    static constexpr uint32_t CONTROL_DIR      = 0x00000040;
    static constexpr uint32_t CONTROL_IRQE     = 0x00000020;
    static constexpr uint32_t CONTROL_BLE      = 0x00000010;
    static constexpr uint32_t CONTROL_LPE      = 0x00000008;
    static constexpr uint32_t CONTROL_STOP1    = 0x00000002;
    static constexpr uint32_t CONTROL_STOP0    = 0x00000001;

    static constexpr uint32_t CONTROL_LOOPMASK = (CONTROL_BLE | CONTROL_LPE);
    static constexpr uint32_t CONTROL_STOPMASK = (CONTROL_STOP1 | CONTROL_STOP0);

    static constexpr uint32_t ADDRESS_FRAC_BIT_INTERNAL = 11;

    struct Voice
    {
        uint32_t control = CONTROL_STOPMASK;
        uint64_t freqcount = 0;
        uint64_t start = 0;
        uint32_t lvol = 0;
        uint64_t end = 0;
        uint32_t lvramp = 0;
        uint64_t accum = 0;
        uint32_t rvol = 0;
        uint32_t rvramp = 0;
        uint32_t ecount = 0;
        uint32_t k2 = 0;
        uint32_t k2ramp = 0;
        uint32_t k1 = 0;
        uint32_t k1ramp = 0;
        int32_t o4n1 = 0;
        int32_t o3n1 = 0;
        int32_t o3n2 = 0;
        int32_t o2n1 = 0;
        int32_t o2n2 = 0;
        int32_t o1n1 = 0;
        uint64_t exbank = 0;
        uint8_t index = 0;
        uint8_t filtcount = 0;
    };

    struct ChipParams
    {
        uint32_t address_integer_bits;
        uint32_t address_frac_bits;
        uint32_t interpolation_frac_bits;
        uint32_t volume_total_bits;
        uint32_t default_clock;
        uint32_t output_channel_pairs;  // 4 for ES5505, 6 for ES5506
    };

    explicit ES550X(const ChipParams& params);

    void base_reset();

    // Chip-specific virtual methods for control register decoding
    virtual uint32_t get_bank(uint32_t control) const = 0;
    virtual uint32_t get_sample_bank(const Voice& voice) const { return get_bank(voice.control); }
    virtual uint32_t get_ca(uint32_t control) const = 0;
    virtual uint32_t get_lp(uint32_t control) const = 0;

    // Virtual methods for chip-specific audio behavior
    virtual void update_envelopes(Voice& voice) const;
    virtual void check_for_end_forward(Voice& voice, uint64_t& accum) const;
    virtual void check_for_end_reverse(Voice& voice, uint64_t& accum) const;
    virtual void generate_output_frame(OutputFrame& frame);

    // Shared audio generation
    void update_irq_state();
    void update_internal_irq_state();

    uint16_t read_sample(const Voice& voice, uint32_t addr) const;
    virtual int32_t decode_sample(const Voice& voice, uint16_t sample) const;
    int32_t interpolate(int32_t sample1, int32_t sample2, uint64_t accum) const;
    virtual void apply_filters(Voice& voice, int32_t& sample) const;

    void generate_pcm(Voice& voice, int32_t* dest) const;
    void generate_irq(Voice& voice, int v);

    // Shift helpers
    template <typename T, typename U>
    static inline T lshift_signed(T val, U shift)
    {
        return (shift >= 0) ? static_cast<T>(val << shift) : static_cast<T>(val >> (-shift));
    }

    template <typename T, typename U>
    static inline T rshift_signed(T val, U shift)
    {
        return (shift >= 0) ? static_cast<T>(val >> shift) : static_cast<T>(val << (-shift));
    }

    inline uint64_t get_address_acc_shifted_val(uint64_t val, int bias = 0) const
    {
        return lshift_signed<uint64_t, int8_t>(val, m_address_acc_shift - bias);
    }

    inline uint64_t get_address_acc_res(uint64_t val, int bias = 0) const
    {
        return rshift_signed<uint64_t, int8_t>(val, m_address_acc_shift - bias);
    }

    inline uint64_t get_integer_addr(uint64_t accum, int32_t bias = 0) const
    {
        return ((accum + (static_cast<int64_t>(bias) << ADDRESS_FRAC_BIT_INTERNAL)) & m_address_acc_mask) >> ADDRESS_FRAC_BIT_INTERNAL;
    }

    virtual int32_t scale_sample(Voice& voice, int32_t sample, uint32_t volume, bool left_channel) const = 0;

    // State
    std::array<Voice, NUM_VOICES_MAX> m_voice{};

    uint8_t m_current_page = 0;
    uint8_t m_active_voices = 0x1f;
    uint32_t m_mode = 0;
    uint8_t m_irqv = 0x80;

    uint32_t m_master_clock;
    uint32_t m_sample_rate;

    uint64_t m_sample_cycle_accum = 0;

    int8_t m_address_acc_shift = 0;
    uint64_t m_address_acc_mask = 0;
    uint32_t m_interpolation_frac_bits = ADDRESS_FRAC_BIT_INTERNAL;

    std::function<void(bool)> m_irq_cb;
    std::function<uint16_t()> m_read_port_cb;
    std::function<void(uint32_t)> m_sample_rate_changed_cb;
    std::function<void(const OutputFrame&)> m_output_cb;
    std::function<uint16_t(uint8_t bank, uint32_t addr)> m_sample_reader;

private:
    void get_accum_mask(uint32_t address_integer, uint32_t address_frac);

    uint32_t m_address_integer_bits;
    uint32_t m_output_channel_pairs;
    uint32_t m_volume_total_bits;
};
