#include "soniqVxCore.hpp"

#include <algorithm>
#include <assert.h>
#include <cstdio>
#include <initializer_list>

#include "mc68k/cpuState.h"
#include "mc68k/Musashi/m68k.h"

extern "C" {
int m68k_int_ack(m68ki_cpu_core* core, int int_level);
int m68k_illegal_cbk(m68ki_cpu_core* core, int opcode);
void m68k_reset_cbk(m68ki_cpu_core* core);
}

using VFXMcuCore = soniqVxLib::VFXMcu;
#define MC68K_CLASS VFXMcuCore
#include "mc68k/musashiEntry.h"

const soniqVxLib::ModelConfig& soniqVxLib::getModelConfig(const Model model)
{
    // MAME esq5505: VFX, VFX-SD and SD-1 run everything from a 10 MHz crystal, the SD-1/32 runs the CPU, the OTIS
    // and the pump at 30.47618 MHz / 2 and the DUART at 4 MHz
    static constexpr ModelConfig k21Voices{10000000, 5000000, 21};
    static constexpr ModelConfig k32Voices{15238090, 4000000, 32};

    return model == Model::Sd132 ? k32Voices : k21Voices;
}

soniqVxLib::VFXMcu::VFXMcu(const RomSet& roms)
    : Mc68k()
    , m_traits(roms.traits)
    , m_config(getModelConfig(roms.traits.model))
{
    m68k_set_cpu_type(getCpuState(), M68K_CPU_TYPE_68000);
    m68k_init(getCpuState());
    m68k_set_int_ack_callback(getCpuState(), m68k_int_ack);
    m68k_set_illg_instr_callback(getCpuState(), m68k_illegal_cbk);
    m68k_set_reset_instr_callback(getCpuState(), m68k_reset_cbk);

    // Program ROM: the hi EPROM on the even bytes, the lo one on the odd bytes. The SD-1 lo EPROM is twice the size,
    // the second half of its range has odd bytes only
    assert(roms.os_hi.size() == 0x10000);
    assert(roms.os_lo.size() == 0x10000 || roms.os_lo.size() == 0x20000);
    for (size_t i = 0; i < roms.os_hi.size(); i++)
        rom[i << 1] = roms.os_hi[i];
    for (size_t i = 0; i < roms.os_lo.size(); i++)
        rom[(i << 1) + 1] = roms.os_lo[i];

    // Wave ROM
    auto load16_byte_odd = [](const std::vector<uint8_t>& src, uint16_t* dst, const size_t dst_size, const size_t start_odd)
    {
        uint8_t* dst8 = reinterpret_cast<uint8_t*>(dst);
        for (size_t i = 0; i < src.size(); ++i)
        {
            const size_t pos = start_odd + (i << 1);
            assert(pos < (dst_size * sizeof(uint16_t)));
            dst8[pos] = src[i];
        }
    };

    auto load16_word_swap = [](const std::vector<uint8_t>& src, uint16_t* dst, const size_t dst_size, const size_t start)
    {
        assert((src.size() & 1) == 0);
        uint8_t* dst8 = reinterpret_cast<uint8_t*>(dst);
        for (size_t i = 0; i < src.size(); i += 2)
        {
            const size_t pos = start + i;
            assert(pos + 1 < (dst_size * 2));
            dst8[pos + 0] = src[i + 1];
            dst8[pos + 1] = src[i + 0];
        }
    };

    assert(roms.u34.size() == 0x080000);
    assert(roms.u35.size() == 0x080000);
    assert(roms.u36.size() == 0x080000);

    load16_byte_odd(roms.u34, waverom0.data(), waverom0.size(), 0x000001);
    load16_byte_odd(roms.u35, waverom0.data(), waverom0.size(), 0x100001);

    // The 16-bit wave bank of the SD-1. VFX and VFX-SD leave it empty
    if (!roms.u37.empty() || !roms.u38.empty())
    {
        assert(roms.u37.size() == 0x100000);
        assert(roms.u38.size() == 0x100000);
        load16_word_swap(roms.u38, waverom1.data(), waverom1.size(), 0x000000);
        load16_word_swap(roms.u37, waverom1.data(), waverom1.size(), 0x100000);
    }

    uint8_t* w0bytes = reinterpret_cast<uint8_t*>(waverom0.data());
    for (size_t i = 0; i < 0x80000; ++i)
    {
        const uint8_t nib = roms.u36[i];
        const uint8_t nibL = (nib & 0x0f) << 4;
        const uint8_t nibH = nib & 0xf0;
        w0bytes[(i << 1)] = nibH;
        w0bytes[0x100000 + (i << 1)] = nibL;
    }

    duart.set_irq_callback([this](const bool asserted)
    {
        m_duart_irq_asserted = asserted;
        refresh_irq_lines();
    });
    duart.set_outport_callback([this](const uint8_t data)
    {
        m_esp_halted = (data & 0x40) != 0;
        duart_io = data;

        // SD-1/VFX-SD floppy control on DUART output port:
        // bit3 (inverted) = side select, bit4 = drive select.
        fdc.setHead(static_cast<uint8_t>(!((data >> 3) & 1)));
        fdc.setDriveActive((data & 0x10) != 0);
        panel.set_floppy_active((data & 0x10) != 0);
        duart.ip0_w(((data & 0x10) != 0) && fdc.hasMedia());
    });
    duart.set_a_tx_byte_callback([this](const uint8_t data)
    {
        if (m_duart_a_tx_observer)
            m_duart_a_tx_observer(data);
    });
    duart.set_b_tx_byte_callback([this](const uint8_t data)
    {
        panel.rx_byte(data);
        if (m_duart_b_tx_observer)
            m_duart_b_tx_observer(data);
    });
    duart.set_clock(m_config.duartClockHz);
    duart.set_clocks(500000, 500000, 1000000, 1000000);

    otis.set_read_port_callback([this]()
    {
        const uint8_t ch = duart_io & 0x07;
        const uint16_t raw = static_cast<uint16_t>(analog_values[ch] & 0x03ff);
        return static_cast<uint16_t>(raw << 6);
    });
    otis.set_irq_callback([this](const bool asserted)
    {
        m_otis_irq_asserted = asserted;
        refresh_irq_lines();
    });
    otis.set_clock(m_config.cpuClockHz);
    otis.set_sample_rate_changed_callback([](const uint32_t) {});
    otis.set_sample_reader([this](const uint8_t bank, const uint32_t addr)
    {
        const uint32_t a = addr & 0x000fffff;
        const auto& src = (bank & 1) ? waverom1 : waverom0;
        return src[a];
    });
    esp.set_backend(ES5510::Backend::Auto);
    otis.set_output_callback([this](const ES5505::OutputFrame& frame)
    {
        const auto s0 = static_cast<int16_t>(std::clamp<int32_t>(frame[2], -32768, 32767));
        const auto s1 = static_cast<int16_t>(std::clamp<int32_t>(frame[3], -32768, 32767));
        const auto s2 = static_cast<int16_t>(std::clamp<int32_t>(frame[4], -32768, 32767));
        const auto s3 = static_cast<int16_t>(std::clamp<int32_t>(frame[5], -32768, 32767));
        const auto s4 = static_cast<int16_t>(std::clamp<int32_t>(frame[6], -32768, 32767));
        const auto s5 = static_cast<int16_t>(std::clamp<int32_t>(frame[7], -32768, 32767));

        esp.ser_w(0, s0); esp.ser_w(1, s1); esp.ser_w(2, s2);
        esp.ser_w(3, s3); esp.ser_w(4, s4); esp.ser_w(5, s5);

        if (!esp_halted())
            esp.run_once();

        const int16_t l16 = esp.ser_r(6);
        const int16_t r16 = esp.ser_r(7);

        if (m_audio_sample_cb)
            m_audio_sample_cb(l16, r16);
    });
    panel.set_tx_byte_callback([this](const uint8_t data)
    {
        inject_panel_byte(data);
    });
    panel.set_midi_tx_byte_callback([this](const uint8_t data)
    {
        inject_midi_byte(data);
    });
    panel.set_analog_callback([this](const int channel, const uint16_t value)
    {
        if (channel >= 0 && channel < static_cast<int>(analog_values.size()))
            analog_values[channel] = value;
    });

    reset();
}

void soniqVxLib::VFXMcu::run_factory_reset_offline()
{
    auto wait_cycles = [this](const uint64_t target_cycles)
    {
        uint64_t ran_cycles = 0;
        while (ran_cycles < target_cycles)
            ran_cycles += step();
    };

    auto press_key = [this, &wait_cycles](const VFXPanelDevice::Key key, const uint64_t hold_cycles, const uint64_t gap_cycles)
    {
        panel_handle_key(key, true);
        wait_cycles(hold_cycles);
        panel_handle_key(key, false);
        wait_cycles(gap_cycles);
    };

    const uint64_t bootDelayCycles = static_cast<uint64_t>(m_config.cpuClockHz) * 8;
    const uint64_t pressHoldCycles = m_config.cpuClockHz / 10;
    const uint64_t gapCycles = m_config.cpuClockHz;

    wait_cycles(bootDelayCycles);
    press_key(VFXPanelDevice::Key::MidiControl, pressHoldCycles, gapCycles);
    press_key(VFXPanelDevice::Key::MidiControl, pressHoldCycles, gapCycles);
    press_key(VFXPanelDevice::Key::ValueUp, pressHoldCycles, gapCycles);
    press_key(VFXPanelDevice::Key::Sounds, pressHoldCycles, 0);
}

void soniqVxLib::VFXMcu::set_duart_b_tx_callback(std::function<void(uint8_t)> cb)
{
    m_duart_b_tx_observer = std::move(cb);
}

void soniqVxLib::VFXMcu::set_duart_a_tx_callback(std::function<void(uint8_t)> cb)
{
    m_duart_a_tx_observer = std::move(cb);
}

void soniqVxLib::VFXMcu::set_audio_sample_callback(std::function<void(int16_t, int16_t)> cb)
{
    m_audio_sample_cb = std::move(cb);
}

void soniqVxLib::VFXMcu::panel_set_input_enabled(const bool enabled)
{
    panel.set_input_enabled(enabled);
}

void soniqVxLib::VFXMcu::panel_handle_key(const VFXPanelDevice::Key key, const bool pressed)
{
    panel.handle_key(key, pressed);
}

void soniqVxLib::VFXMcu::panel_set_analog_value(const int channel, const uint16_t value)
{
    panel.set_analog_value(channel, value);
}

void soniqVxLib::VFXMcu::panel_snapshot(const uint32_t now_ms, VFXPanelDevice::Snapshot& out)
{
    panel.snapshot(now_ms, out);
}

void soniqVxLib::VFXMcu::inject_midi_byte(const uint8_t data)
{
    duart.rx_a_byte(data);
}

void soniqVxLib::VFXMcu::inject_panel_byte(const uint8_t data)
{
    duart.rx_b_byte(data);
}

// SD-1 4.10: the F0 handler claims the command buffer by setting its end pointer $9674 to the start $9670 and keeps
// the busy flag $968F up while a SysEx is received or sent. Every OS of the family has the same handler, with its
// own addresses, see FirmwareTraits. An F0 that arrives while the buffer is claimed is NAKed
// with a "MIDI SYS-EX RECEIVE ERROR" dialog, and each further one nests in it until the task stack overflows into
// SYSTEM ERROR; one that arrives while the flag is up is dropped.
bool soniqVxLib::VFXMcu::sysex_rx_ready() const
{
    auto read32 = [this](const uint16_t addr)
    {
        return (static_cast<uint32_t>(osram[addr]) << 24) | (static_cast<uint32_t>(osram[addr + 1]) << 16) |
            (static_cast<uint32_t>(osram[addr + 2]) << 8) | osram[addr + 3];
    };

    return read32(m_traits.sysexBufferStart) != read32(m_traits.sysexBufferEnd) && osram[m_traits.sysexBusy] == 0;
}

bool soniqVxLib::VFXMcu::load_floppy_image(const std::string& path, std::string& error_message)
{
    const bool ok = fdc.loadImage(path, error_message);
    duart.ip0_w((duart_io & 0x10) != 0 && fdc.hasMedia());
    return ok;
}

void soniqVxLib::VFXMcu::unload_floppy_image()
{
    fdc.unloadImage();
    panel.set_floppy_active(false);
    duart.ip0_w(false);
}

void soniqVxLib::VFXMcu::refresh_irq_lines()
{
    if (m_duart_irq_asserted)
    {
        m68k_set_irq(getCpuState(), M68K_IRQ_3);
    }
    else if (m_otis_irq_asserted)
    {
        m68k_set_irq(getCpuState(), M68K_IRQ_1);
    }
    else
    {
        raiseIPL();
    }
}

uint32_t soniqVxLib::VFXMcu::readIrqUserVector(const uint8_t level)
{
    if (level == M68K_IRQ_3)
    {
        if (!duart.irq_pending())
            return M68K_INT_ACK_SPURIOUS;
        return duart.get_irq_vector();
    }
    return Mc68k::readIrqUserVector(level);
}

uint32_t soniqVxLib::VFXMcu::exec()
{
    const auto deltaCycles = m68k_execute(getCpuState(), 1);
    m_cycles += deltaCycles;
    duart.tick_cpu_cycles(deltaCycles, m_config.cpuClockHz);
    otis.tick_cpu_cycles(deltaCycles, m_config.cpuClockHz);
    panel.set_floppy_active(fdc.isActive());
    return deltaCycles;
}

uint8_t soniqVxLib::VFXMcu::read8(const uint32_t addr)
{
    if (addr == 0xfffff7)
        return duart.get_irq_vector();

    if (addr < 0x010000)
        return osram[addr & 0xffff];
    else if (addr >= 0x200000 && addr < 0x200020)
        return otis.read8(addr - 0x200000);
    else if (addr >= 0x280000 && addr < 0x280020)
    {
        if ((addr & 1) == 0)
            return 0xff;
        const auto reg = static_cast<uint8_t>(((addr - 0x280000) >> 1) & 0xf);
        return duart.read(reg);
    }
    else if (addr >= 0x260000 && addr < 0x260200)
    {
        if ((addr & 1) == 0)
            return 0xff;
        const auto reg = static_cast<uint16_t>(((addr - 0x260000) >> 1) & 0xff);
        return esp.host_r(reg);
    }
    else if (addr >= 0x2c0000 && addr < 0x2c0008)
    {
        if ((addr & 1) == 0)
            return 0xff;
        const auto reg = static_cast<uint8_t>(((addr - 0x2c0000) >> 1) & 0x03);
        return fdc.read(reg);
    }
    else if (addr >= 0x2e0000 && addr < 0x300000)
    {
        return 0;
    }
    else if (addr >= 0x330000 && addr < 0x380000)
        return seqram[addr - 0x330000];
    else if (addr >= 0xc00000 && addr < 0xc40000)
        return rom[addr - 0xc00000];
    else if (addr >= 0xff0000 && addr < 0x1000000)
        return osram[addr - 0xff0000];

    printf("Unhandled read8 from %06X\n", addr);
    return 0;
}

void soniqVxLib::VFXMcu::write8(const uint32_t addr, const uint8_t val)
{
    if (addr < 0x010000)
        osram[addr & 0xffff] = val;
    else if (addr >= 0x200000 && addr < 0x200020)
        otis.write8(addr - 0x200000, val);
    else if (addr >= 0x280000 && addr < 0x280020)
    {
        if ((addr & 1) == 0)
            return;
        const auto reg = static_cast<uint8_t>(((addr - 0x280000) >> 1) & 0xf);
        duart.write(reg, val);
    }
    else if (addr >= 0x260000 && addr < 0x260200)
    {
        if ((addr & 1) == 0)
            return;
        const auto reg = static_cast<uint16_t>(((addr - 0x260000) >> 1) & 0xff);
        esp.host_w(reg, val);
    }
    else if (addr >= 0x2c0000 && addr < 0x2c0008)
    {
        if ((addr & 1) == 0)
            return;
        const auto reg = static_cast<uint8_t>(((addr - 0x2c0000) >> 1) & 0x03);
        fdc.write(reg, val);
        panel.set_floppy_active(fdc.isActive());
    }
    else if (addr >= 0x2e0000 && addr < 0x300000)
    {
    }
    else if (addr >= 0x330000 && addr < 0x380000)
        seqram[addr - 0x330000] = val;
    else if (addr >= 0xff0000 && addr < 0x1000000)
        osram[addr - 0xff0000] = val;
    else
        printf("Unhandled write8 to %06X=%02X\n", addr, val);
}

uint16_t soniqVxLib::VFXMcu::read16(const uint32_t addr)
{
    if (addr >= 0x200000 && addr < 0x200020)
        return otis.read((addr - 0x200000) >> 1);

    const bool is_low_byte_8bit_reg =
        (addr >= 0x260000 && addr < 0x260200) ||
        (addr >= 0x280000 && addr < 0x280020) ||
        (addr >= 0x2c0000 && addr < 0x2c0008) ||
        (addr >= 0x2e0000 && addr < 0x300000);

    if (is_low_byte_8bit_reg)
        return static_cast<uint16_t>(0xff00 | read8(addr + 1));

    return static_cast<uint16_t>((read8(addr) << 8) | read8(addr + 1));
}

void soniqVxLib::VFXMcu::write16(uint32_t addr, uint16_t val)
{
    if (addr >= 0x200000 && addr < 0x200020)
    {
        otis.write((addr - 0x200000) >> 1, val);
        return;
    }

    const bool is_low_byte_8bit_reg =
        (addr >= 0x260000 && addr < 0x260200) ||
        (addr >= 0x280000 && addr < 0x280020) ||
        (addr >= 0x2c0000 && addr < 0x2c0008) ||
        (addr >= 0x2e0000 && addr < 0x300000);

    if (is_low_byte_8bit_reg)
    {
        write8(addr + 1, static_cast<uint8_t>(val & 0xff));
        return;
    }

    write8(addr, (val >> 8) & 0xFF);
    write8(addr + 1, val & 0xFF);
}

uint16_t soniqVxLib::VFXMcu::readImm16(uint32_t addr)
{
    if (addr < 8)
        return mc68k::memoryOps::readU16(rom.data(), addr & (rom.size() - 1));
    if (addr >= 0xc00000 && addr < 0xc40000)
        return mc68k::memoryOps::readU16(rom.data(), (addr - 0xc00000) & (rom.size() - 1));
    return read16(addr);
}

uint32_t soniqVxLib::VFXMcu::getResetSP()
{
    const uint32_t hi = mc68k::memoryOps::readU16(rom.data(), 0x0000);
    const uint32_t lo = mc68k::memoryOps::readU16(rom.data(), 0x0002);
    return (hi << 16) | lo;
}

uint32_t soniqVxLib::VFXMcu::getResetPC()
{
    const uint32_t hi = mc68k::memoryOps::readU16(rom.data(), 0x0004);
    const uint32_t lo = mc68k::memoryOps::readU16(rom.data(), 0x0006);
    return (hi << 16) | lo;
}
