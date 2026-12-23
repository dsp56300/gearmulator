#include "mc68681.h"

#include <algorithm>

/*
    68681 DUART

    Written by Mariusz Wojcieszek
    Updated by Jonathan Gevaryahu AKA Lord Nightmare
    Improved interrupt handling by R. Belmont
    Rewrite and modernization in progress by R. Belmont
*/


namespace
{
constexpr std::array<int, 16> kBaudRateAcr0 = {50, 110, 134, 200, 300, 600, 1200, 1050, 2400, 4800, 7200, 9600, 38400, 0, 0, 0};
constexpr std::array<int, 16> kBaudRateAcr1 = {75, 110, 134, 150, 300, 600, 1200, 2000, 2400, 4800, 1800, 9600, 19200, 0, 0, 0};
}

MC68681::MC68681()
{
    reset();
}

void MC68681::set_clocks(const uint32_t clk3, const uint32_t clk4, const uint32_t clk5, const uint32_t clk6)
{
    m_ip3clk = clk3;
    m_ip4clk = clk4;
    m_ip5clk = clk5;
    m_ip6clk = clk6;
}

void MC68681::Channel::reset(const int ch, MC68681& duart)
{
    CR = 0;
    CSR = 0;
    MR1 = 0;
    MR2 = 0;
    MR_ptr = 0;
    SR = 0;

    rx_enabled = 0;
    rx_fifo.fill(0);
    rx_fifo_read_ptr = 0;
    rx_fifo_write_ptr = 0;
    rx_fifo_num = 0;

    tx_break = false;
    tx_enabled = false;
    tx_baud_rate = 0;
    rx_baud_rate = 0;

    tx_shift_busy = false;
    tx_shift_data = 0;
    tx_ticks_remaining = 0;
    tx_data_in_buffer = false;
    tx_data_buffer = 0;
    pending_rx.clear();

    write_cr(0x10, ch, duart);
    write_cr(0x20, ch, duart);
    write_cr(0x30, ch, duart);
    write_cr(0x40, ch, duart);
}

void MC68681::reset()
{
    ACR = 0;
    IMR = 0;
    ISR = 0;
    OPCR = 0;
    OPR = 0;
    CTR = 0;
    IPCR = 0;
    IP_last_state = 0;

    m_irq_state = false;
    m_read_vector = false;
    IVR = IRQ_VECTOR_DEFAULT;

    m_duart_cycle_accum = 0;
    m_timer_running = false;
    m_half_period = 0;
    m_timer_divider = 1;
    m_timer_divider_accum = 0;
    m_timer_ticks_remaining = 0;

    m_chan[0].reset(0, *this);
    m_chan[1].reset(1, *this);

    if (m_irq_cb)
        m_irq_cb(false);

    write_outport();
}

void MC68681::tick_cpu_cycles(const uint32_t cpu_cycles, const uint32_t cpu_clock_hz)
{
    if (cpu_cycles == 0 || cpu_clock_hz == 0 || m_clock_hz == 0)
        return;

    m_duart_cycle_accum += static_cast<uint64_t>(cpu_cycles) * m_clock_hz;
    const uint32_t duart_cycles = static_cast<uint32_t>(m_duart_cycle_accum / cpu_clock_hz);
    m_duart_cycle_accum %= cpu_clock_hz;

    if (duart_cycles)
        advance_duart_cycles(duart_cycles);
}

void MC68681::advance_duart_cycles(const uint32_t duart_cycles)
{
    timer_tick(duart_cycles);
    m_chan[0].advance(duart_cycles, 0, *this);
    m_chan[1].advance(duart_cycles, 1, *this);
}

void MC68681::write_outport()
{
    if (m_outport_cb)
        m_outport_cb(OPR ^ 0xff);
}

void MC68681::update_interrupts()
{
    const bool pending = irq_pending();
    if (pending != m_irq_state)
    {
        m_irq_state = pending;
        if (m_irq_cb)
            m_irq_cb(pending);
    }

    if (OPCR & 0xf0)
    {
        if (OPCR & 0x10)
        {
            if (ISR & INT_RXRDY_FFULLA)
                OPR |= 0x10;
            else
                OPR &= ~0x10;
        }

        if (OPCR & 0x20)
        {
            if (ISR & INT_RXRDY_FFULLB)
                OPR |= 0x20;
            else
                OPR &= ~0x20;
        }

        if (OPCR & 0x40)
        {
            if (ISR & INT_TXRDYA)
                OPR |= 0x40;
            else
                OPR &= ~0x40;
        }

        if (OPCR & 0x80)
        {
            if (ISR & INT_TXRDYB)
                OPR |= 0x80;
            else
                OPR &= ~0x80;
        }

        write_outport();
    }

    if (!pending)
        m_read_vector = false;
}

void MC68681::clear_isr_bits(const uint8_t mask)
{
    if (ISR & mask)
    {
        ISR &= ~mask;
        update_interrupts();
    }
}

void MC68681::set_isr_bits(const uint8_t mask)
{
    if (!(ISR & mask))
    {
        ISR |= mask;
        update_interrupts();
    }
}

bool MC68681::irq_pending() const
{
    return (ISR & IMR) != 0;
}

uint8_t MC68681::get_irq_vector()
{
    m_read_vector = true;
    return IVR;
}

int MC68681::timer_driven_baud() const
{
    const uint32_t rate = get_ct_rate();
    return rate >= 16 ? static_cast<int>(rate / 16) : 0;
}

int MC68681::calc_baud(const int ch, const bool /*rx*/, const uint8_t data) const
{
    const uint8_t sel = data & 0x0f;

    if (sel == 0x0d)
    {
        if (m_mc68340)
            return static_cast<int>(uint64_t((ACR & 0x80) ? 38400 : 76800) * m_clock_hz / 3686400);
        return timer_driven_baud();
    }

    if (sel == 0x0e)
        return static_cast<int>((ch == 0 ? m_ip3clk : m_ip5clk) / 16);

    if (sel == 0x0f)
        return static_cast<int>(ch == 0 ? m_ip3clk : m_ip5clk);

    const bool acr7 = (ACR & 0x80) != 0;
    const int rate = acr7 ? kBaudRateAcr1[sel] : kBaudRateAcr0[sel];
    return m_mc68340 ? static_cast<int>(uint64_t(rate) * m_clock_hz / 3686400) : rate;
}

uint32_t MC68681::get_ct_rate() const
{
    if (ACR & 0x40)
    {
        switch ((ACR >> 4) & 3)
        {
        case 3:
            return m_clock_hz / 16;
        case 0:
        case 1:
        case 2:
        default:
            return m_clock_hz;
        }
    }

    switch ((ACR >> 4) & 3)
    {
    case 1:
        return static_cast<uint32_t>(std::max(1, m_chan[0].get_tx_rate()));
    case 2:
        return static_cast<uint32_t>(std::max(1, m_chan[1].get_tx_rate()));
    case 3:
        return m_clock_hz / 16;
    case 0:
    default:
        return m_clock_hz;
    }
}

uint16_t MC68681::timer_reload_count() const
{
    return std::max<uint16_t>(CTR, 1);
}

uint16_t MC68681::get_ct_count() const
{
    if (!m_timer_running)
        return CTR;

    return static_cast<uint16_t>(std::min<uint32_t>(m_timer_ticks_remaining, 0xffff));
}

void MC68681::update_timer_divider()
{
    const uint32_t ct_rate = std::max<uint32_t>(1, get_ct_rate());
    m_timer_divider = std::max<uint32_t>(1, m_clock_hz / ct_rate);
}

void MC68681::start_counter()
{
    update_timer_divider();
    m_timer_running = true;
    m_timer_divider_accum = 0;

    if (ACR & 0x40)
        m_half_period = 0;

    m_timer_ticks_remaining = timer_reload_count();
}

void MC68681::stop_counter()
{
    if (!(ACR & 0x40))
    {
        m_timer_running = false;
        if ((OPCR & 0x0c) == 0x04)
        {
            OPR &= ~0x08;
            write_outport();
        }
    }

    clear_isr_bits(INT_COUNTER_READY);
}

void MC68681::on_timer_expire()
{
    if (ACR & 0x40)
    {
        m_half_period ^= 1;

        if ((OPCR & 0x0c) == 0x04)
        {
            OPR ^= 0x08;
            write_outport();
        }

        if (!m_half_period)
            set_isr_bits(INT_COUNTER_READY);

        m_timer_ticks_remaining = timer_reload_count();
    }
    else
    {
        if ((OPCR & 0x0c) == 0x04)
        {
            OPR |= 0x08;
            write_outport();
        }

        set_isr_bits(INT_COUNTER_READY);
        m_timer_ticks_remaining = 0xffff;
    }
}

void MC68681::timer_tick(const uint32_t duart_cycles)
{
    if (!m_timer_running || duart_cycles == 0)
        return;

    m_timer_divider_accum += duart_cycles;
    const uint32_t ct_ticks = m_timer_divider_accum / m_timer_divider;
    m_timer_divider_accum %= m_timer_divider;

    if (ct_ticks == 0)
        return;

    uint32_t ticks_left = ct_ticks;
    while (ticks_left)
    {
        if (m_timer_ticks_remaining == 0)
            m_timer_ticks_remaining = timer_reload_count();

        if (ticks_left >= m_timer_ticks_remaining)
        {
            ticks_left -= m_timer_ticks_remaining;
            m_timer_ticks_remaining = 0;
            on_timer_expire();
        }
        else
        {
            m_timer_ticks_remaining -= ticks_left;
            ticks_left = 0;
        }
    }
}

uint8_t MC68681::Channel::read_chan_reg(const int reg, const int ch, MC68681& duart)
{
    switch (reg)
    {
    case 0:
        if (MR_ptr == 0)
        {
            MR_ptr = 1;
            return MR1;
        }
        return MR2;

    case 1:
        return SR;

    case 2:
        return 0xff;

    case 3:
        return read_rx_fifo(ch, duart);

    default:
        return 0xff;
    }
}

void MC68681::Channel::recalc_baud(const int ch, MC68681& duart)
{
    tx_baud_rate = duart.calc_baud(ch, false, CSR & 0x0f);
    rx_baud_rate = duart.calc_baud(ch, true, (CSR >> 4) & 0x0f);
}

uint32_t MC68681::Channel::char_bits() const
{
    const uint32_t data_bits = static_cast<uint32_t>((MR1 & 0x03) + 5);

    uint32_t parity_bits = 1;
    if (((MR1 >> 3) & 0x03) == 2)
        parity_bits = 0;

    uint32_t stop_bits = 1;
    switch ((MR2 >> 2) & 0x03)
    {
    case 2:
    case 3:
        stop_bits = 2;
        break;
    default:
        stop_bits = 1;
        break;
    }

    return 1 + data_bits + parity_bits + stop_bits;
}

uint32_t MC68681::Channel::char_ticks(const int baud, const MC68681& duart) const
{
    if (baud <= 0)
        return 1;

    const uint64_t ticks =
        (static_cast<uint64_t>(char_bits()) * duart.m_clock_hz + static_cast<uint64_t>(baud - 1)) /
        static_cast<uint64_t>(baud);
    return static_cast<uint32_t>(std::max<uint64_t>(1, ticks));
}

void MC68681::Channel::start_tx_shift(const uint8_t data, const MC68681& duart)
{
    tx_shift_busy = true;
    tx_shift_data = data;
    tx_ticks_remaining = char_ticks(tx_baud_rate, duart);
}

void MC68681::Channel::on_tx_complete(const int ch, MC68681& duart)
{
    const bool local_loopback = (MR2 & 0xc0) == 0x80;
    if (local_loopback)
    {
        enqueue_rx_byte(tx_shift_data, 0, ch, duart);
    }
    else
    {
        if (ch == 0 && duart.m_a_tx_byte_cb)
            duart.m_a_tx_byte_cb(tx_shift_data);
        if (ch == 1 && duart.m_b_tx_byte_cb)
            duart.m_b_tx_byte_cb(tx_shift_data);
    }

    tx_shift_busy = false;

    if (tx_data_in_buffer)
    {
        const uint8_t buffered = tx_data_buffer;
        tx_data_in_buffer = false;
        start_tx_shift(buffered, duart);
    }
    else
    {
        SR |= STATUS_TRANSMITTER_EMPTY;
        if (tx_enabled)
            SR |= STATUS_TRANSMITTER_READY;
    }

    update_interrupts(ch, duart);
}

void MC68681::Channel::advance(const uint32_t duart_cycles, const int ch, MC68681& duart)
{
    if (duart_cycles == 0)
        return;

    if (tx_shift_busy)
    {
        if (duart_cycles >= tx_ticks_remaining)
        {
            tx_ticks_remaining = 0;
            on_tx_complete(ch, duart);
        }
        else
        {
            tx_ticks_remaining -= duart_cycles;
        }
    }

    uint32_t left = duart_cycles;
    while (!pending_rx.empty() && left)
    {
        auto& rx = pending_rx.front();
        if (left >= rx.ticks_remaining)
        {
            left -= rx.ticks_remaining;
            const uint8_t d = rx.data;
            const uint8_t e = rx.errors;
            pending_rx.pop_front();

            if (rx_enabled || (MR2 & 0xc0) == 0x80)
                rx_fifo_push(d, e, ch, duart);
        }
        else
        {
            rx.ticks_remaining -= left;
            left = 0;
        }
    }
}

void MC68681::Channel::enqueue_rx_byte(const uint8_t data, const uint8_t errors, const int ch, MC68681& duart)
{
    PendingRx rx;
    rx.data = data;
    rx.errors = errors;
    rx.ticks_remaining = char_ticks(std::max(1, rx_baud_rate), duart);
    if (rx.ticks_remaining == 0)
        rx.ticks_remaining = 1;

    pending_rx.push_back(rx);

    if (pending_rx.size() == 1)
        advance(1, ch, duart);
}

void MC68681::Channel::write_chan_reg(const int reg, const uint8_t data, const int ch, MC68681& duart)
{
    switch (reg)
    {
    case 0:
        write_mr(data);
        update_interrupts(ch, duart);
        break;

    case 1:
        CSR = data;
        recalc_baud(ch, duart);
        break;

    case 2:
        write_cr(data, ch, duart);
        break;

    case 3:
        write_tx(data, ch, duart);
        break;

    default:
        break;
    }
}

void MC68681::Channel::write_mr(const uint8_t data)
{
    if (MR_ptr == 0)
    {
        MR1 = data;
        MR_ptr = 1;
    }
    else
    {
        MR2 = data;
    }
}

void MC68681::Channel::update_interrupts(const int ch, MC68681& duart)
{
    switch (MR2 & 0xc0)
    {
    case 0x40:
    case 0xc0:
        SR &= ~STATUS_TRANSMITTER_READY;
        break;
    default:
        break;
    }

    const uint8_t tx_mask = (ch == 0) ? INT_TXRDYA : INT_TXRDYB;
    if (SR & STATUS_TRANSMITTER_READY)
        duart.set_isr_bits(tx_mask);
    else
        duart.clear_isr_bits(tx_mask);

    const uint8_t rx_mask = (ch == 0) ? INT_RXRDY_FFULLA : INT_RXRDY_FFULLB;
    if (MR1 & MODE_RX_INT_SELECT_BIT)
    {
        if (SR & STATUS_FIFO_FULL)
            duart.set_isr_bits(rx_mask);
        else
            duart.clear_isr_bits(rx_mask);
    }
    else
    {
        if (SR & STATUS_RECEIVER_READY)
            duart.set_isr_bits(rx_mask);
        else
            duart.clear_isr_bits(rx_mask);
    }
}

void MC68681::Channel::write_cr(const uint8_t data, const int ch, MC68681& duart)
{
    switch ((data >> 4) & 0x07)
    {
    case 0:
        break;

    case 1:
        MR_ptr = 0;
        break;

    case 2:
        rx_enabled = 0;
        SR &= ~STATUS_RECEIVER_READY;
        SR &= ~(STATUS_RECEIVED_BREAK | STATUS_FRAMING_ERROR | STATUS_PARITY_ERROR | STATUS_OVERRUN_ERROR);
        SR &= ~STATUS_FIFO_FULL;
        rx_fifo_read_ptr = 0;
        rx_fifo_write_ptr = 0;
        rx_fifo_num = 0;
        pending_rx.clear();
        break;

    case 3:
        SR &= ~(STATUS_TRANSMITTER_READY | STATUS_TRANSMITTER_EMPTY);
        tx_enabled = false;
        tx_shift_busy = false;
        tx_data_in_buffer = false;
        tx_ticks_remaining = 0;
        break;

    case 4:
        SR &= ~(STATUS_RECEIVED_BREAK | STATUS_FRAMING_ERROR | STATUS_PARITY_ERROR | STATUS_OVERRUN_ERROR);
        break;

    case 5:
        duart.clear_isr_bits(ch == 0 ? INT_DELTA_BREAK_A : INT_DELTA_BREAK_B);
        break;

    case 6:
        if (!tx_break)
        {
            tx_break = true;
            if ((MR2 & 0xc0) == 0x80)
            {
                duart.set_isr_bits(ch == 0 ? INT_DELTA_BREAK_A : INT_DELTA_BREAK_B);
                rx_fifo_push(0, STATUS_RECEIVED_BREAK, ch, duart);
            }
        }
        break;

    case 7:
        if (tx_break)
        {
            tx_break = false;
            if ((MR2 & 0xc0) == 0x80)
                duart.set_isr_bits(ch == 0 ? INT_DELTA_BREAK_A : INT_DELTA_BREAK_B);
        }
        break;
    }

    if (data & 0x01)
        rx_enabled = 1;

    if (data & 0x02)
    {
        rx_enabled = 0;
        SR &= ~STATUS_RECEIVER_READY;
    }

    if (!(CR & 0x04) && (data & 0x04))
    {
        SR |= STATUS_TRANSMITTER_READY | STATUS_TRANSMITTER_EMPTY;
        tx_enabled = true;
    }

    if (data & 0x08)
    {
        SR &= ~(STATUS_TRANSMITTER_READY | STATUS_TRANSMITTER_EMPTY);
        tx_enabled = false;
        tx_shift_busy = false;
        tx_data_in_buffer = false;
    }

    CR = data;
    update_interrupts(ch, duart);
}

void MC68681::Channel::write_tx(const uint8_t data, const int ch, MC68681& duart)
{
    if (!(SR & STATUS_TRANSMITTER_READY))
        return;

    SR &= ~(STATUS_TRANSMITTER_READY | STATUS_TRANSMITTER_EMPTY);

    if (tx_shift_busy)
    {
        tx_data_buffer = data;
        tx_data_in_buffer = true;
    }
    else
    {
        start_tx_shift(data, duart);
    }

    update_interrupts(ch, duart);
}

void MC68681::Channel::rx_fifo_push(const uint8_t data, const uint8_t errors, const int ch, MC68681& duart)
{
    if (rx_fifo_num == (RX_FIFO_SIZE + 1))
    {
        SR |= STATUS_OVERRUN_ERROR;
        if (rx_fifo_write_ptr)
            rx_fifo_write_ptr--;
        else
            rx_fifo_write_ptr = RX_FIFO_SIZE;
    }

    rx_fifo[rx_fifo_write_ptr++] = static_cast<uint16_t>(data) | (static_cast<uint16_t>(errors) << 8);
    if (rx_fifo_write_ptr > RX_FIFO_SIZE)
        rx_fifo_write_ptr = 0;

    if (rx_fifo_num <= RX_FIFO_SIZE)
        rx_fifo_num++;

    if (rx_fifo_num == 1)
    {
        SR |= STATUS_RECEIVER_READY;
        if (!(MR1 & MODE_BLOCK_ERROR))
            SR &= ~(STATUS_RECEIVED_BREAK | STATUS_FRAMING_ERROR | STATUS_PARITY_ERROR);
        SR |= errors;
    }

    if (rx_fifo_num == RX_FIFO_SIZE)
        SR |= STATUS_FIFO_FULL;

    update_interrupts(ch, duart);
}

uint8_t MC68681::Channel::read_rx_fifo(const int ch, MC68681& duart)
{
    if (rx_fifo_num == 0)
    {
        update_interrupts(ch, duart);
        return 0;
    }

    const uint8_t rv = static_cast<uint8_t>(rx_fifo[rx_fifo_read_ptr++]);
    if (rx_fifo_read_ptr > RX_FIFO_SIZE)
        rx_fifo_read_ptr = 0;

    rx_fifo_num--;
    if (rx_fifo_num == (RX_FIFO_SIZE - 1))
        SR &= ~STATUS_FIFO_FULL;

    if (!(MR1 & MODE_BLOCK_ERROR))
        SR &= ~(STATUS_RECEIVED_BREAK | STATUS_FRAMING_ERROR | STATUS_PARITY_ERROR);

    if (rx_fifo_num == 0)
    {
        SR &= ~STATUS_RECEIVER_READY;
    }
    else
    {
        SR |= static_cast<uint8_t>(rx_fifo[rx_fifo_read_ptr] >> 8);
    }

    update_interrupts(ch, duart);
    return rv;
}

uint8_t MC68681::read(uint8_t offset)
{
    offset &= 0x0f;

    switch (offset)
    {
    case 0x00:
    case 0x01:
    case 0x03:
        return m_chan[0].read_chan_reg(offset & 3, 0, *this);

    case 0x04:
    {
        const uint8_t r = IPCR;
        IPCR &= 0x0f;
        clear_isr_bits(INT_INPUT_PORT_CHANGE);
        return r;
    }

    case 0x05:
        return ISR;

    case 0x06:
        return static_cast<uint8_t>(get_ct_count() >> 8);

    case 0x07:
        return static_cast<uint8_t>(get_ct_count() & 0xff);

    case 0x08:
    case 0x09:
    case 0x0b:
        return m_chan[1].read_chan_reg(offset & 3, 1, *this);

    case 0x0a:
        return 0x61;

    case 0x0c:
        return IVR;

    case 0x0d:
    {
        uint8_t r = static_cast<uint8_t>(IP_last_state | 0x80);
        if (m_read_vector)
            r &= ~0x40;
        else
            r |= 0x40;
        return r;
    }

    case 0x0e:
        start_counter();
        return 0;

    case 0x0f:
        stop_counter();
        return 0;

    default:
        return 0xff;
    }
}

void MC68681::write(uint8_t offset, const uint8_t data)
{
    offset &= 0x0f;

    switch (offset)
    {
    case 0x00:
    case 0x01:
    case 0x02:
    case 0x03:
        m_chan[0].write_chan_reg(offset & 3, data, 0, *this);
        break;

    case 0x04:
    {
        const uint8_t old_acr = ACR;
        ACR = data;

        if ((old_acr ^ data) & 0x40)
        {
            if (data & 0x40)
                start_counter();
            else
                m_timer_running = false;
        }

        if ((((IPCR >> 4) & data) & 0x0f) != 0)
            set_isr_bits(INT_INPUT_PORT_CHANGE);

        m_chan[0].recalc_baud(0, *this);
        m_chan[1].recalc_baud(1, *this);
        m_chan[0].update_interrupts(0, *this);
        m_chan[1].update_interrupts(1, *this);
        break;
    }

    case 0x05:
        IMR = data;
        update_interrupts();
        break;

    case 0x06:
        CTR = static_cast<uint16_t>((CTR & 0x00ff) | (static_cast<uint16_t>(data) << 8));
        break;

    case 0x07:
        CTR = static_cast<uint16_t>((CTR & 0xff00) | data);
        break;

    case 0x08:
    case 0x09:
    case 0x0a:
    case 0x0b:
        m_chan[1].write_chan_reg(offset & 3, data, 1, *this);
        break;

    case 0x0c:
        IVR = data;
        break;

    case 0x0d:
        OPCR = data;
        break;

    case 0x0e:
        OPR = static_cast<uint8_t>(OPR | data);
        write_outport();
        break;

    case 0x0f:
        OPR = static_cast<uint8_t>(OPR & ~data);
        write_outport();
        break;

    default:
        break;
    }
}

void MC68681::update_ip_bit(const uint8_t bit_mask, const bool state)
{
    const uint8_t new_state = state ? static_cast<uint8_t>(IP_last_state | bit_mask)
                                    : static_cast<uint8_t>(IP_last_state & ~bit_mask);

    if (new_state != IP_last_state)
    {
        IPCR &= m_accumulate_input_changes ? 0xf0 : 0x0f;
        IPCR |= static_cast<uint8_t>(new_state & 0x0f);

        switch (bit_mask)
        {
        case 0x01: IPCR |= 0x10; break;
        case 0x02: IPCR |= 0x20; break;
        case 0x04: IPCR |= 0x40; break;
        case 0x08: IPCR |= 0x80; break;
        default: break;
        }

        if (ACR & bit_mask)
            set_isr_bits(INT_INPUT_PORT_CHANGE);
    }

    IP_last_state = new_state;
}

void MC68681::ip0_w(const bool state)
{
    update_ip_bit(0x01, state);
}

void MC68681::ip1_w(const bool state)
{
    update_ip_bit(0x02, state);
}

void MC68681::ip2_w(const bool state)
{
    update_ip_bit(0x04, state);
}

void MC68681::ip3_w(const bool state)
{
    update_ip_bit(0x08, state);
}

void MC68681::rx_a_byte(const uint8_t data, const uint8_t errors)
{
    m_chan[0].enqueue_rx_byte(data, errors, 0, *this);
}

void MC68681::rx_b_byte(const uint8_t data, const uint8_t errors)
{
    m_chan[1].enqueue_rx_byte(data, errors, 1, *this);
}

uint8_t MC68681::read_mode(unsigned channel, unsigned mode) const
{
    return mode ? m_chan.at(channel).MR2 : m_chan.at(channel).MR1;
}

void MC68681::write_mode(unsigned channel, unsigned mode, uint8_t value)
{
    auto& ch = m_chan.at(channel);
    const auto pointer = ch.MR_ptr;
    ch.MR_ptr = mode ? 1 : 0;
    ch.write_chan_reg(0, value, static_cast<int>(channel), *this);
    ch.MR_ptr = pointer;
}
