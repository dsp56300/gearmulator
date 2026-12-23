#pragma once

#include "es550x.hpp"

class ES5505 : public ES550X
{
public:
    ES5505();

    void reset();

    uint16_t read(uint32_t word_offset);
    // mem_mask follows MAME semantics: bit=0 means byte lane is written.
    // Full 16-bit write is 0x0000.
    void write(uint32_t word_offset, uint16_t data, uint16_t mem_mask = 0x0000);

    uint8_t read8(uint32_t byte_offset);
    void write8(uint32_t byte_offset, uint8_t data);

protected:
    uint32_t get_bank(uint32_t control) const override { return (control >> 2) & 1; }
    uint32_t get_ca(uint32_t control) const override { return (control >> 8) & 3; }
    uint32_t get_lp(uint32_t control) const override { return (control >> 10) & 3; }
    int32_t scale_sample(Voice& voice, int32_t sample, uint32_t volume, bool left_channel) const override;

private:
    static inline bool accessing_low(uint16_t mem_mask) { return (mem_mask & 0x00ff) == 0; }
    static inline bool accessing_high(uint16_t mem_mask) { return (mem_mask & 0xff00) == 0; }

    void reg_write_low(Voice& voice, uint32_t offset, uint16_t data, uint16_t mem_mask);
    void reg_write_high(Voice& voice, uint32_t offset, uint16_t data, uint16_t mem_mask);
    void reg_write_test(Voice& voice, uint32_t offset, uint16_t data, uint16_t mem_mask);

    uint16_t reg_read_low(Voice& voice, uint32_t offset);
    uint16_t reg_read_high(Voice& voice, uint32_t offset);
    uint16_t reg_read_test(Voice& voice, uint32_t offset);
};
