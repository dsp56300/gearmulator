#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>

class MC68681
{
public:
    static constexpr uint8_t IRQ_VECTOR_DEFAULT = 0x0f;

    MC68681();

    void reset();

    uint8_t read(uint8_t offset);
    void write(uint8_t offset, uint8_t data);

    uint8_t get_irq_vector();
    bool irq_pending() const;

    void tick_cpu_cycles(uint32_t cpu_cycles, uint32_t cpu_clock_hz);
    void set_mc68340_mode(bool enabled) { m_mc68340 = enabled; }
    // IPCR keeps the changes of all inputs until it is read and shows their present levels, as the data sheet has it.
    // Off by default: a change then hides the earlier ones of the other inputs
    void set_accumulate_input_changes(bool enabled) { m_accumulate_input_changes = enabled; }
    uint8_t read_mode(unsigned channel, unsigned mode) const;
    void write_mode(unsigned channel, unsigned mode, uint8_t value);

    void set_clock(uint32_t clock_hz) { m_clock_hz = clock_hz; }
    void set_clocks(uint32_t clk3, uint32_t clk4, uint32_t clk5, uint32_t clk6);

    void ip0_w(bool state);
    void ip1_w(bool state);
    void ip2_w(bool state);
    void ip3_w(bool state);

    void rx_a_byte(uint8_t data, uint8_t errors = 0);
    void rx_b_byte(uint8_t data, uint8_t errors = 0);

    // Debug helpers for IRQ/vector tracing.
    uint8_t debug_isr() const { return ISR; }
    uint8_t debug_imr() const { return IMR; }
    uint8_t debug_ivr() const { return IVR; }
    bool debug_irq_state() const { return m_irq_state; }
    uint8_t debug_chan_sr(int ch) const { return m_chan[ch].SR; }
    uint8_t debug_chan_rx_enabled(int ch) const { return m_chan[ch].rx_enabled; }
    int debug_chan_rx_fifo_num(int ch) const { return m_chan[ch].rx_fifo_num; }
    size_t debug_chan_pending_rx_size(int ch) const { return m_chan[ch].pending_rx.size(); }

    void set_irq_callback(std::function<void(bool)> cb) { m_irq_cb = std::move(cb); }
    void set_outport_callback(std::function<void(uint8_t)> cb) { m_outport_cb = std::move(cb); }
    void set_a_tx_byte_callback(std::function<void(uint8_t)> cb) { m_a_tx_byte_cb = std::move(cb); }
    void set_b_tx_byte_callback(std::function<void(uint8_t)> cb) { m_b_tx_byte_cb = std::move(cb); }

private:
    static constexpr int RX_FIFO_SIZE = 3;

    static constexpr uint8_t INT_INPUT_PORT_CHANGE = 0x80;
    static constexpr uint8_t INT_DELTA_BREAK_B = 0x40;
    static constexpr uint8_t INT_RXRDY_FFULLB = 0x20;
    static constexpr uint8_t INT_TXRDYB = 0x10;
    static constexpr uint8_t INT_COUNTER_READY = 0x08;
    static constexpr uint8_t INT_DELTA_BREAK_A = 0x04;
    static constexpr uint8_t INT_RXRDY_FFULLA = 0x02;
    static constexpr uint8_t INT_TXRDYA = 0x01;

    static constexpr uint8_t STATUS_RECEIVED_BREAK = 0x80;
    static constexpr uint8_t STATUS_FRAMING_ERROR = 0x40;
    static constexpr uint8_t STATUS_PARITY_ERROR = 0x20;
    static constexpr uint8_t STATUS_OVERRUN_ERROR = 0x10;
    static constexpr uint8_t STATUS_TRANSMITTER_EMPTY = 0x08;
    static constexpr uint8_t STATUS_TRANSMITTER_READY = 0x04;
    static constexpr uint8_t STATUS_FIFO_FULL = 0x02;
    static constexpr uint8_t STATUS_RECEIVER_READY = 0x01;

    static constexpr uint8_t MODE_RX_INT_SELECT_BIT = 0x40;
    static constexpr uint8_t MODE_BLOCK_ERROR = 0x20;

    struct Channel
    {
        friend class MC68681;

        struct PendingRx
        {
            uint8_t data = 0;
            uint8_t errors = 0;
            uint32_t ticks_remaining = 0;
        };

        uint8_t CR = 0;
        uint8_t CSR = 0;
        uint8_t MR1 = 0;
        uint8_t MR2 = 0;
        uint8_t MR_ptr = 0;
        uint8_t SR = 0;

        uint8_t rx_enabled = 0;

        std::array<uint16_t, RX_FIFO_SIZE + 1> rx_fifo{};
        int rx_fifo_read_ptr = 0;
        int rx_fifo_write_ptr = 0;
        int rx_fifo_num = 0;

        bool tx_break = false;
        bool tx_enabled = false;

        int tx_baud_rate = 0;
        int rx_baud_rate = 0;

        bool tx_shift_busy = false;
        uint8_t tx_shift_data = 0;
        uint32_t tx_ticks_remaining = 0;
        bool tx_data_in_buffer = false;
        uint8_t tx_data_buffer = 0;

        std::deque<PendingRx> pending_rx;

        void reset(int ch, MC68681& duart);
        uint8_t read_chan_reg(int reg, int ch, MC68681& duart);
        void write_chan_reg(int reg, uint8_t data, int ch, MC68681& duart);
        void advance(uint32_t duart_cycles, int ch, MC68681& duart);
        void enqueue_rx_byte(uint8_t data, uint8_t errors, int ch, MC68681& duart);

        int get_tx_rate() const { return tx_baud_rate; }

    private:
        void update_interrupts(int ch, MC68681& duart);
        void write_mr(uint8_t data);
        void write_cr(uint8_t data, int ch, MC68681& duart);
        void write_tx(uint8_t data, int ch, MC68681& duart);

        void rx_fifo_push(uint8_t data, uint8_t errors, int ch, MC68681& duart);
        uint8_t read_rx_fifo(int ch, MC68681& duart);

        void recalc_baud(int ch, MC68681& duart);
        uint32_t char_ticks(int baud, const MC68681& duart) const;
        uint32_t char_bits() const;
        void start_tx_shift(uint8_t data, const MC68681& duart);
        void on_tx_complete(int ch, MC68681& duart);
    };

    std::array<Channel, 2> m_chan;

    uint8_t ACR = 0;
    uint8_t IMR = 0;
    uint8_t ISR = 0;
    uint8_t OPCR = 0;
    uint8_t OPR = 0;
    uint16_t CTR = 0;
    uint8_t IPCR = 0;
    uint8_t IP_last_state = 0;

    bool m_irq_state = false;
    bool m_read_vector = false;

    uint8_t IVR = IRQ_VECTOR_DEFAULT;

    bool m_mc68340 = false;
    bool m_accumulate_input_changes = false;
    uint32_t m_clock_hz = 5000000;
    uint32_t m_ip3clk = 0;
    uint32_t m_ip4clk = 0;
    uint32_t m_ip5clk = 0;
    uint32_t m_ip6clk = 0;

    uint64_t m_duart_cycle_accum = 0;

    bool m_timer_running = false;
    uint8_t m_half_period = 0;
    uint32_t m_timer_divider = 1;
    uint32_t m_timer_divider_accum = 0;
    uint32_t m_timer_ticks_remaining = 0;

    std::function<void(bool)> m_irq_cb;
    std::function<void(uint8_t)> m_outport_cb;
    std::function<void(uint8_t)> m_a_tx_byte_cb;
    std::function<void(uint8_t)> m_b_tx_byte_cb;

    void update_interrupts();
    void clear_isr_bits(uint8_t mask);
    void set_isr_bits(uint8_t mask);

    void write_outport();
    void update_ip_bit(uint8_t bit_mask, bool state);

    void advance_duart_cycles(uint32_t duart_cycles);

    uint32_t get_ct_rate() const;
    uint16_t get_ct_count() const;
    uint16_t timer_reload_count() const;
    void update_timer_divider();
    void start_counter();
    void stop_counter();
    void timer_tick(uint32_t duart_cycles);
    void on_timer_expire();

    int calc_baud(int ch, bool rx, uint8_t data) const;
    int timer_driven_baud() const;
};
