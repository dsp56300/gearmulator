#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "es5505.hpp"
#include "es5510.hpp"
#include "hardwareLib/mc68681.h"
#include "mc68k/mc68k.h"
#include "vfxpanel_device.hpp"
#include "ensoniqCommon/wd1772_lite.hpp"

namespace soniqVxLib
{
// The hardware generations. All share one board design and memory map; they differ in clocks and voice count
enum class Model : uint8_t
{
    Vfx,
    VfxSd,
    Sd1,
    Sd132,
};

struct ModelConfig
{
    uint32_t cpuClockHz;    // the 68000, the OTIS and the sample pump
    uint32_t duartClockHz;
    uint32_t voices;        // the OTIS sample rate is cpuClockHz / (16 * voices)
};

const ModelConfig& getModelConfig(Model model);

// What the core needs to know about the OS it runs: the model it was built for, and where it keeps its SysEx
// command buffer pointers and busy flag (absolute short addresses, in OS RAM)
struct FirmwareTraits
{
    Model model = Model::Sd132;
    uint16_t sysexBufferStart = 0;
    uint16_t sysexBufferEnd = 0;
    uint16_t sysexBusy = 0;
};

class VFXMcu : public mc68k::Mc68k
{
public:
    struct RomSet
    {
        FirmwareTraits traits;
        std::vector<uint8_t> os_hi;     // even bytes, 64K
        std::vector<uint8_t> os_lo;     // odd bytes, 64K (VFX, VFX-SD) or 128K (SD-1)
        std::vector<uint8_t> u34;
        std::vector<uint8_t> u35;
        std::vector<uint8_t> u36;
        std::vector<uint8_t> u37;      // u37 and u38 are SD-1 only, empty otherwise
        std::vector<uint8_t> u38;
    };

    explicit VFXMcu(const RomSet& roms);
    ~VFXMcu() override = default;
    uint32_t exec() override;
    uint8_t read8(uint32_t addr) override;
    uint16_t read16(uint32_t addr) override;
    void write8(uint32_t addr, uint8_t val) override;
    void write16(uint32_t addr, uint16_t val) override;
    uint16_t readImm16(uint32_t addr) override;
    uint32_t readIrqUserVector(uint8_t level) override;
    uint32_t getResetPC() override;
    uint32_t getResetSP() override;
    uint32_t step() { return exec(); }
    void set_duart_a_tx_callback(std::function<void(uint8_t)> cb);
    void set_duart_b_tx_callback(std::function<void(uint8_t)> cb);
    void set_audio_sample_callback(std::function<void(int16_t, int16_t)> cb);
    void panel_set_input_enabled(bool enabled);
    void panel_handle_key(VFXPanelDevice::Key key, bool pressed);
    void panel_set_analog_value(int channel, uint16_t value);
    void panel_snapshot(uint32_t now_ms, VFXPanelDevice::Snapshot& out);
    void inject_midi_byte(uint8_t data);
    void inject_panel_byte(uint8_t data);
    void refresh_irq_lines();
    bool esp_halted() const { return m_esp_halted; }
    bool sysex_rx_ready() const;
    void run_factory_reset_offline();
    bool load_floppy_image(const std::string& path, std::string& error_message);
    Model model() const { return m_traits.model; }
    uint32_t cpu_clock_hz() const { return m_config.cpuClockHz; }
    void unload_floppy_image();

    std::array<uint8_t, 0x40000> rom = {0};
    std::array<uint16_t, 0x100000> waverom0 = {0};
    std::array<uint16_t, 0x100000> waverom1 = {0};
    std::array<uint8_t, 0x10000> osram = {0};
    std::array<uint8_t, 0x50000> seqram = {0};
    // pitch bend, patch select, mod wheel, data entry, pedal, volume, battery, voltage reference. VFX-SD 1.33 warns
    // of a low battery up to 0x23f, the other OS versions accept less
    std::array<uint16_t, 8> analog_values = {0x1ff, 0x000, 0x3ff, 0x333, 0x3ff, 0x3ff, 0x280, 0x155};
    uint8_t duart_io = 0;

    MC68681 duart;
    ES5505 otis;
    ES5510 esp;
    VFXPanelDevice panel;
    ensoniq::Wd1772Lite fdc;

private:
    const FirmwareTraits m_traits;
    const ModelConfig& m_config;
    std::function<void(uint8_t)> m_duart_a_tx_observer;
    std::function<void(uint8_t)> m_duart_b_tx_observer;
    std::function<void(int16_t, int16_t)> m_audio_sample_cb;
    bool m_duart_irq_asserted = false;
    bool m_otis_irq_asserted = false;
    bool m_esp_halted = true;
};
}
