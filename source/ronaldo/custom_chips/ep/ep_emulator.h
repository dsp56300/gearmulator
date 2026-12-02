#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace epLib
{

class EPEmulator {
public:
  // Jade is limited to 24 voices by its sample rate, but the EP has
  // memory for 32 actually - and the firmware addresses that register file with
  // a 5-bit voice select (`value & 0x1f`), so it DOES touch slots 24..31. The
  // register file therefore stays 32 entries; only rendering is capped at 24.
  // (Sizing the array by the render count instead corrupts memory past the
  // voice array as soon as the firmware selects slot >= 24.)
  static constexpr int kVoiceSlots    = 32;
  static constexpr int kMaxVoiceCount = 24;

  EPEmulator();
  // rom_ can point into rom_padded_, so a copy would read its source's buffer.
  EPEmulator(const EPEmulator&) = delete;
  EPEmulator& operator=(const EPEmulator&) = delete;

  void setROM(const uint8_t* data, size_t size);

  void write(uint16_t offset, uint8_t value);
  uint8_t read(uint16_t offset);

  void renderFrame(int32_t voices[kMaxVoiceCount]);

  bool irqPending() const { return irq_pending_; };

  // The CPU and ISP share the voice selector and byte latches. An odd-byte write commits the word.
  // EpBurst saves and restores these latches around ISP transfers as a substitute for bus arbitration.
  struct HostPortState
  {
    uint8_t selected;
    uint8_t staging[0x80];
  };
  HostPortState saveHostPort() const;
  void restoreHostPort(const HostPortState& state);

private:
  void reset();

  struct Voice {
    // RAM A (21 bit words); the state slots hold signed values kept
    // sign-extended from bit 19, the address slots plain 20 bit values
    int32_t filterState_00;
    int32_t filterState_04;
    int32_t dpcmState_08;
    int32_t unkState_0c;
    uint32_t addrEnd_10;
    uint32_t addrLoop_14;
    uint32_t addrStart_18;

    // RAM B (17 bit words)
    uint32_t voiceState_20;
    uint32_t dampening_24;
    uint32_t cutoff_28;
    uint32_t increment_2c;
    uint32_t volDest_30;
    uint32_t volCurr_34;
    uint32_t voiceFlags_38;

    // one IRQ0 request per key-on
    // TODO: those belong in voiceState_20
    bool voiceIrqHappened;
    bool voiceIrqPending;
  };

  void write16(uint16_t offset, uint16_t value);
  uint32_t readbackPacked() const;

  uint8_t romByte(uint8_t bank, uint32_t address) const;
  int exponentAt(uint8_t bank, uint32_t address) const;
  int32_t deltaAt(uint8_t bank, uint32_t address, uint8_t expByte) const;
  int32_t interpolatedDeltaAt(uint8_t bank, uint32_t address, int coefficient, uint8_t expByte) const;
  int32_t renderVoice(Voice& voice, unsigned voice_index);

  // Wave rom
  const uint8_t* rom_;
  size_t rom_size_;
  size_t rom_mask_ = 0;		// the image's power-of-two span, minus one
  std::vector<uint8_t> rom_padded_;	// a non-power-of-two image, zero-padded
  static constexpr uint8_t kNoRom = 0;
  
  uint8_t global_[0x80];
  Voice voices_[kVoiceSlots];
  uint8_t selected_voice_;
  uint32_t waverom_readback_addr_;
  uint32_t active_mask_;
  uint8_t readback_reg_;   // write-side offset (0x00-0x3c) selected for readback
  bool irq_pending_;
};

}	// namespace epLib
