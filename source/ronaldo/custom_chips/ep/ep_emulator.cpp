#include "ep_emulator.h"
#include "../pcmInterpolation.h"

#include <algorithm>
#include <string.h>
#include <stdio.h>

// Hardware limits outside this model include the RAM A state-word fractions and playback above three source steps
// per tick (pitch increments above 0xbfff). Register 0x0c reads −128.0 at key-on. Its role and address-word
// bit 0 are unknown. Write-latch timing, glide, volume reset and pitch bit 16 are also unresolved.

// MB87731A EP chip emulator
// 32 voices DPCM sample player with interpolated volume modulation and filter
// ~24 cycles per voice per sample
// Internally, the die features the following components:
// - 16bit x 14bit => 21bit multiplier
// - 14bit x 512word ROM (interpolation LUT, only 384 words used, upper 128 words all 1s)
// - RAM A: 21bit x 7word/voice (filter/dpcm/envelope state, sample addresses)
// - RAM B: 17bit x 7word/voice (subphase, state, flags, pitch, volume/filter control)
// - ~1000 Fujitsu standard cells

// The DPCM accumulator saturates at 17 signed bits. RAM A stores the accumulator in a 21-bit 17.4 state word.

// Jade clocks SYNC after 24 voices for 44.1 kHz playback. It bypasses the EP filter and uses volume modulation only for muting.

// The host interface exposes 32 bit aligned registers, paged by voice.
// The addresses from 0x00 to 0x3f are writeable, the addresses from 0x40 to 0x7f
// are used to select which register to read from. To read the register 0x00, for
// example, perform a write on 0x40 with the desired voice and then read the value
// some time later from 0x00 and 0x02.

// Host interface map (on write):
// 0x00: Filter state            (21 bit, per voice)
// 0x04: Filter state            (21 bit, per voice)
// 0x08: DPCM state              (21 bit, per voice)
// 0x0c: Unknown volume state?   (21 bit, per voice)
//      gets set to ((volume_dest&0xffff)>>3)>>2 when writing to 0x30
//      firmware always resets it to 0xffc before playing a voice
// 0x10: Wave address end        (21 bit, per voice)
// 0x14: Wave address loop       (21 bit, per voice)
// 0x18: Wave address start      (21 bit, per voice)
// 0x1c: Voice enable mask       (32 bit, global, read-only)
// 0x20: Voice state             (17 bit, per voice)
//      b0:      IRQ happened
//      b1:      IRQ pending
//      b2-b15:  subphase accumulator
//      b16:     alternate loop direction
// 0x24: Filter dampening        (17 bit, per voice)
// 0x28: Filter cutoff           (17 bit, per voice)
// 0x2c: Phase increment/pitch   (17 bit, per voice)
//      b16 ignore current pitch, use the pitch of the previous voice?
// 0x30: Volume destination      (17 bit, per voice)
//      unit gain seems to be 0x2000, volume wraps after 0x7fff
//      role of b15 and b16 is unknown (changes between firmware version?)
//      b15 might be the per-voice IRQ arm
//      when >=0x8000, 0x34 overshoots a bit before settling
// 0x34: Volume current          (17 bit, per voice)
//      when set to 0x0000, it slowly glides to volume_dest<<1 (+-8 per fs/2 tick?)
// 0x38: Voice flags             (17 bit, per voice)
//      b0:      unknown
//      b1:      IRQ disabled (1: sets IRQ happened instead of IRQ pending)
//      b2:      bidirectional loop
//      b3:      0: LFP, 1: HPF
//      b4-b7:   wave address bank
//      b8-b11:  unknown
//      b12-b15: some pre filter and pre volume gain? firmware sets it to 0x8
//      b17:     unknown
// 0x3c: Wave ROM readback addr  (global, read-only)
// 0x40-0x78: Mirror of 0x00-0x38, write voice number to read address-0x40
// 0x7c: Voice select            (write-only, per voice)

// Host interface map (on read):
// 0x00: Readback from 0x40-0x78 (packed)
// 0x04: Wave ROM readback byte
// 0x08: IRQ voice index

// The chip also has an IRQ line that fires every time a voice reaches the playback
// end address for the first time. Reading 0x09 clears the IRQ line, returning the voice.
// The IRQ state of each voice is stored in the voice state register (0x20), and every
// cycle the IRQ pending is updated to reflect whether any voice has an IRQ pending.
// This basically implements a FIFO: if multiple voices need to be serviced, the IRQ
// line will stay low until all of the IRQ pending bits are cleared by reading 0x09.
// Making a voice inactive will clear its voice state, but the IRQ will stay down until ack.

// RAM A packs a 21-bit word across two host registers. Register +2 holds bits 20:5,
// and bits 15:11 of register +0 hold bits 4:0. Pipeline bits appear at +0 bits 10:8.
// Address slots (0x10–0x18) hold the address in bits 20:1. State slots (0x00–0x0c)
// use signed 17.4 fixed point. Slot 0x08 carries DPCM rounding residue in its fraction.

// 17 bit register packing (0x20-0x38):
// reg + 0 = (val >> 16) << 15
// reg + 2 = val & 0xffff

// 24 bit register packing (0x3c, wave ROM readback addr):
// reg + 0 = (val & 0xff) << 8
// reg + 2 = val >> 8


// Jade doesn't use the filter at all, disabling it for performance.
static constexpr bool EP_FILTER_ENABLED = false;

namespace epLib
{

static inline int32_t epMul16x14(int64_t a, int64_t b, int shift) {
  // 16x14 unmodelled for now
  return int32_t((a * b) >> shift);
}

static int32_t clip20(int64_t value) {
  if (value > 0x7ffff) return 0x7ffff;
  if (value < -0x80000) return -0x80000;
  return int32_t(value);
}

static int32_t clip17(int64_t value) {
  if (value > 0xffff) return 0xffff;
  if (value < -0x10000) return -0x10000;
  return int32_t(value);
}

static constexpr auto& kInterpolation = pcmInterpolation::interpolationCoefficients;

EPEmulator::EPEmulator() : rom_(&kNoRom), rom_size_(0) {
  reset();
}

void EPEmulator::reset() {
  memset(global_, 0, sizeof(global_));
  memset(voices_, 0, sizeof(voices_));
  selected_voice_ = 0;
  active_mask_ = 0;
  readback_reg_ = 0;
  waverom_readback_addr_ = 0;
  irq_pending_ = false;
}

// The PCM read is a single mask: the image is a power of two, and an address
// past it wraps the way the address lines a board leaves unconnected do. A
// caller's power-of-two buffer is used in place; anything else is copied into
// a zero-padded one, so pass a power of two to avoid that copy.
void EPEmulator::setROM(const uint8_t* data, size_t size) {
  rom_size_ = data ? size : 0;
  rom_padded_.clear();
  if (!rom_size_) {
    rom_ = &kNoRom;
    rom_mask_ = 0;
    return;
  }
  size_t span = 1;
  while (span < rom_size_)
    span <<= 1;
  if (span == rom_size_) {
    rom_ = data;
  } else {
    rom_padded_.assign(span, 0);
    std::copy(data, data + size, rom_padded_.begin());
    rom_ = rom_padded_.data();
  }
  rom_mask_ = span - 1;
}

static int32_t signExtend17(uint32_t raw) {
  return int32_t(raw ^ 0x10000) - 0x10000;
}

// Pack host readback with address bit 0 and the unmodeled state fraction cleared.
static void writeAddr21Word0(uint32_t *dest, uint16_t w0) {
  const uint32_t word = ((*dest << 1) & 0x1fffe0) | ((w0 >> 11) & 0x1f);
  *dest = (word >> 1) & 0xfffff;
}
static void writeAddr21Word2(uint32_t *dest, uint16_t w2) {
  const uint32_t word = ((*dest << 1) & 0x1f) | (uint32_t(w2) << 5);
  *dest = (word >> 1) & 0xfffff;
}
static uint32_t packAddr21(uint32_t addr) {
  const uint32_t word = (addr << 1) & 0x1ffffe;
  return (((word & 0x1f) << 11) & 0xffff) | ((word >> 5) << 16);
}
static void writeState21Word0(int32_t *dest, uint16_t w0) {
  const uint32_t word = ((uint32_t(*dest) << 4) & 0x1fffe0) | ((w0 >> 11) & 0x1f);
  *dest = signExtend17(word >> 4);
}
static void writeState21Word2(int32_t *dest, uint16_t w2) {
  const uint32_t word = ((uint32_t(*dest) << 4) & 0x1f) | (uint32_t(w2) << 5);
  *dest = signExtend17(word >> 4);
}
static uint32_t packState21(int32_t value) {
  const uint32_t word = (uint32_t(value) << 4) & 0x1ffff0;
  return (((word & 0x1f) << 11) & 0xffff) | ((word >> 5) << 16);
}

// 17 bit registers, split across the two bus words as
//   reg + 0 = (val >> 16) << 15
//   reg + 2 = val & 0xffff
static void writeReg17Word0(uint32_t *dest, uint16_t value) {
  *dest = (*dest & 0x0ffff) | (uint32_t((value >> 15) & 1) << 16);
}
static void writeReg17Word2(uint32_t *dest, uint16_t value) {
  *dest = (*dest & 0x10000) | value;
}
static uint32_t packReg17(uint32_t value) {
  return (((value >> 16) & 1) << 15) | ((value & 0xffff) << 16);
}

void EPEmulator::write16(uint16_t offset, uint16_t value) {
  if (offset >= 0x40)
    selected_voice_ = value & 0x1f;

  Voice& voice = voices_[selected_voice_];

  switch (offset)
  {
  case 0x00: writeState21Word0(&voice.filterState_00, value); break;
  case 0x02: writeState21Word2(&voice.filterState_00, value); break;
  case 0x04: writeState21Word0(&voice.filterState_04, value); break;
  case 0x06: writeState21Word2(&voice.filterState_04, value); break;
  case 0x08: writeState21Word0(&voice.dpcmState_08, value); break;
  case 0x0a: writeState21Word2(&voice.dpcmState_08, value); break;
  case 0x0c: writeState21Word0(&voice.unkState_0c, value); break;
  case 0x0e: writeState21Word2(&voice.unkState_0c, value); break;
  case 0x10: writeAddr21Word0(&voice.addrEnd_10, value); break;
  case 0x12: writeAddr21Word2(&voice.addrEnd_10, value); break;
  case 0x14: writeAddr21Word0(&voice.addrLoop_14, value); break;
  case 0x16: writeAddr21Word2(&voice.addrLoop_14, value); break;
  case 0x18: writeAddr21Word0(&voice.addrStart_18, value); break;
  case 0x1a:
    writeAddr21Word2(&voice.addrStart_18, value);
    // HACK: silicon might not do this, but this is the simplest way to make ISP-driven solo sync work
    // When restarting from a new start address, the subphase and DPCM accumulator have to be reset to 0,
    // otherwise playback will drift. It's unclear how the ISP does this, if it quickly sets the voice off
    // and then on again or if it actually does a wrote to all those 3 registers.
    if ((active_mask_ >> selected_voice_) & 1) {
      voice.voiceState_20 &= 0x10000;
      voice.dpcmState_08 = 0;
    }
    break;
  case 0x1c: active_mask_ = (active_mask_ & 0xffff0000) | value; break;
  case 0x1e: active_mask_ = (active_mask_ & 0x0000ffff) | (uint32_t(value) << 16); break;
  case 0x20: writeReg17Word0(&voice.voiceState_20, value); break;
  case 0x22:
    writeReg17Word2(&voice.voiceState_20, value);
    voice.voiceIrqHappened = voice.voiceState_20 & 1;
    voice.voiceIrqPending = (voice.voiceState_20 >> 1) & 1;
    break;
  case 0x24: writeReg17Word0(&voice.dampening_24, value); break;
  case 0x26: writeReg17Word2(&voice.dampening_24, value); break;
  case 0x28: writeReg17Word0(&voice.cutoff_28, value); break;
  case 0x2a: writeReg17Word2(&voice.cutoff_28, value); break;
  case 0x2c: writeReg17Word0(&voice.increment_2c, value); break;
  case 0x2e: writeReg17Word2(&voice.increment_2c, value); break;
  case 0x30: writeReg17Word0(&voice.volDest_30, value); break;
  case 0x32: writeReg17Word2(&voice.volDest_30, value); break;
  case 0x34: writeReg17Word0(&voice.volCurr_34, value); break;
  case 0x36: writeReg17Word2(&voice.volCurr_34, value); break;
  case 0x38: writeReg17Word0(&voice.voiceFlags_38, value); break;
  case 0x3a: writeReg17Word2(&voice.voiceFlags_38, value); break;
  case 0x3c: waverom_readback_addr_ = (waverom_readback_addr_ & 0xffff00) | (value >> 8); break;
  case 0x3e: waverom_readback_addr_ = (waverom_readback_addr_ & 0x0000ff) | (uint32_t(value) << 8); break;

  default:
    // 0x40-0x7e: select which write-side register the read port mirrors
    // (the voice number was latched from the written value above)
    readback_reg_ = offset & 0x3c;
    break;
  }
}

// Packed value of the selected readback register: the low half is the 16 bit
// word visible at read offset 0x00, the high half the word at 0x02.
uint32_t EPEmulator::readbackPacked() const {
  const Voice& voice = voices_[selected_voice_];

  switch (readback_reg_)
  {
  case 0x00: return packState21(voice.filterState_00);
  case 0x04: return packState21(voice.filterState_04);
  case 0x08: return packState21(voice.dpcmState_08);
  case 0x0c: return packState21(voice.unkState_0c);
  case 0x10: return packAddr21(voice.addrEnd_10);
  case 0x14: return packAddr21(voice.addrLoop_14);
  case 0x18: return packAddr21(voice.addrStart_18);
  case 0x1c: return 0xffff; // TODO: can the voice enable mask be read back?
  case 0x20: return packReg17(voice.voiceState_20); // TODO: return the IRQ state as well
  case 0x24: return packReg17(voice.dampening_24);
  case 0x28: return packReg17(voice.cutoff_28);
  case 0x2c: return packReg17(voice.increment_2c);
  case 0x30: return packReg17(voice.volDest_30);
  case 0x34: return packReg17(voice.volCurr_34);
  case 0x38: return packReg17(voice.voiceFlags_38);
  case 0x3c: return 0xffff; // TODO: does writing to 0x7c allow reading anything?
  default: return 0;
  }
}


void EPEmulator::write(uint16_t offset, uint8_t value) {
  offset &= 0x7f;
  global_[offset] = value;
  if (offset & 1) {
    uint16_t word = uint16_t(global_[offset - 1] << 8) | (uint16_t(value));
    write16(offset - 1, word);
  }
}

EPEmulator::HostPortState EPEmulator::saveHostPort() const {
  HostPortState s;
  s.selected = selected_voice_;
  memcpy(s.staging, global_, sizeof(global_));
  return s;
}

void EPEmulator::restoreHostPort(const HostPortState& state) {
  selected_voice_ = state.selected;
  memcpy(global_, state.staging, sizeof(global_));
}

uint8_t EPEmulator::read(uint16_t offset) {
  offset &= 0x0f;

  switch (offset)
  {
  // Register readback, big-endian byte lanes of the two packed words
  case 0x00: return uint8_t(readbackPacked() >> 8);
  case 0x01: return uint8_t(readbackPacked() >> 0);
  case 0x02: return uint8_t(readbackPacked() >> 24);
  case 0x03: return uint8_t(readbackPacked() >> 16);
  
  // Wave ROM readback. The byte comes back in the LOW lane of whatever width
  // the host reads: the JD-990 reads the 16-bit word at 0x04 and takes 0x05,
  // a host reading the 32-bit long at 0x04 takes 0x07.
  case 0x04: return 0x00;
  case 0x06: return 0x00;
  case 0x05:
  case 0x07: return waverom_readback_addr_ < rom_size_ ? rom_[waverom_readback_addr_] : 0xff;
  
  // IRQ voice status
  case 0x08: return 0x00;
  case 0x09:
    irq_pending_ = false; // no voice -> cleans the latch anyways
    for (uint8_t i = 0; i < kMaxVoiceCount; i++) {
      // reading the IRQ low byte clears the IRQ pending state for that voice
      if (voices_[i].voiceIrqPending) {
        voices_[i].voiceIrqPending = false;
        voices_[i].voiceIrqHappened = true;
        return i;
      }
    }
    return 0;

  default:
    printf("ep: unhandled read %04x\n", offset);
    return 0;
  }
}

inline uint8_t EPEmulator::romByte(uint8_t bank, uint32_t address) const {
  return rom_[((size_t(bank) << 20) | (address & 0xfffff)) & rom_mask_];
}

// Each 4-bit exponent nibble is shared by 16 consecutive samples: the byte
// lives at sample>>5 and bit 4 of the address selects the nibble. Split so a
// caller advancing through one block can read the byte once (see renderVoice).
static inline uint32_t exponentByteAddr(uint32_t address) {
  return (address & 0xfffff) >> 5;
}
static inline int exponentFromByte(uint32_t address, uint8_t packed) {
  return (address & 0x10) ? (packed >> 4) & 0x0f : packed & 0x0f;
}

inline int EPEmulator::exponentAt(uint8_t bank, uint32_t address) const {
  return exponentFromByte(address, romByte(bank, exponentByteAddr(address)));
}

// The exponent byte is passed in — the DPCM loop shares it across steps that
// stay inside one 32-sample block (and its first step reuses the byte the
// interpolation already read for the same address).
inline int32_t EPEmulator::deltaAt(uint8_t bank, uint32_t address, uint8_t expByte) const {
  int sample = int(romByte(bank, address));
  if (sample & 0x80) sample -= 0x100;
  const int exponent = exponentFromByte(address, expByte);

  int32_t preshift = int32_t(sample * 1024);
  int shift = (10 - exponent) & 15;
  int32_t shifted = int32_t((int64_t(preshift) * 2) >> shift);
  return (shifted >> 1) + (shifted & 1);
}

// The exponent byte is passed in (the caller shares it across interpolation
// taps that fall in the same 32-sample block); the sample byte is per-address.
inline int32_t EPEmulator::interpolatedDeltaAt(uint8_t bank,
                                        uint32_t address,
                                        int coefficient,
                                        uint8_t expByte) const {
  int sample = int(romByte(bank, address));
  if (sample & 0x80) sample -= 0x100;
  const int exponent = exponentFromByte(address, expByte);

  int32_t step = epMul16x14(coefficient, sample, 2);  // == (coeff<<6)*sample>>8
  const int shift = (10 - exponent) & 15;
  int32_t shifted = int32_t((int64_t(step) * 2) >> shift);
  return (shifted >> 1) + (shifted & 1);
}

static uint32_t nextAddress(uint32_t address, uint32_t loop,
                            uint32_t end, bool* reached_end) {
  if ((address & 0xfffff) == (end & 0xfffff)) {
    if (reached_end) *reached_end = true;
    return loop & 0xfffff;
  }
  if (reached_end) *reached_end = false;
  return (address + 1) & 0xfffff;
}

static uint32_t bounceAddress(uint32_t address, uint32_t loop,
                                uint32_t end, bool* reverse) {
  address &= 0xfffff;
  loop &= 0xfffff;
  end &= 0xfffff;
  if (address == (*reverse ? loop : end)) {
    *reverse = !*reverse;
    return address;
  }
  return *reverse ? (address - 1) & 0xfffff : (address + 1) & 0xfffff;
}

inline int32_t EPEmulator::renderVoice(Voice& voice, unsigned voice_index) {
  if (!(active_mask_ & (1u << voice_index))) {
    // inactive voices get reset every cycle
    voice.filterState_00 = 0;
    voice.filterState_04 = 0;
    voice.dpcmState_08 = 0;
    voice.voiceState_20 = 0;
    voice.voiceIrqHappened = false;
    voice.voiceIrqPending = false;
    // NOTE: inactive voices get voiceState_20 and the IRQ flags reset,
    // but the IRQ stays down anyways until it's serviced
    return 0;
  }

  // Address generator
  const uint32_t bank = (uint32_t(voice.voiceFlags_38) >> 4) & 0x0f;
  const bool bidir_loop_mode = (voice.voiceFlags_38 >> 2) & 1;
  const uint32_t sub_phase = (voice.voiceState_20 >> 2) & 0x3fff;
  bool bidir_loop_state = (voice.voiceState_20 >> 16) & 1;
  const int ratio = (sub_phase >> 7) & 127;
  const uint32_t loopAddr = voice.addrLoop_14;
  const uint32_t endAddr  = voice.addrEnd_10;

  uint32_t address0 = voice.addrStart_18;
  uint32_t address1;
  uint32_t address2;
  if (bidir_loop_mode) {
    // The lookahead must not disturb the playback direction state: a bounce
    // seen by the interpolation would otherwise flip the advance loop's
    // direction one step early.
    bool lookahead_state = bidir_loop_state;
    address1 = bounceAddress(address0, loopAddr, endAddr, &lookahead_state);
    address2 = bounceAddress(address1, loopAddr, endAddr, &lookahead_state);
  } else {
    address1 = nextAddress(address0, loopAddr, endAddr, 0);
    address2 = nextAddress(address1, loopAddr, endAddr, 0);
  }

  // Interpolation. The three taps almost always fall in the same 32-sample
  // exponent block, so read that byte once and reuse it (dedup is branchless —
  // csel, no misprediction on the ~6% block-crossing case).
  const uint32_t expAddr0 = exponentByteAddr(address0);
  const uint32_t expAddr1 = exponentByteAddr(address1);
  const uint32_t expAddr2 = exponentByteAddr(address2);
  const uint8_t expByte0 = romByte(bank, expAddr0);
  const uint8_t expByte1 = (expAddr1 == expAddr0) ? expByte0 : romByte(bank, expAddr1);
  const uint8_t expByte2 = (expAddr2 == expAddr1) ? expByte1 : romByte(bank, expAddr2);
  int64_t output = voice.dpcmState_08;
  output = clip17(output + interpolatedDeltaAt(bank, address0, kInterpolation[0][ratio], expByte0));
  output = clip17(output + interpolatedDeltaAt(bank, address1, kInterpolation[1][ratio], expByte1));
  output = clip17(output + interpolatedDeltaAt(bank, address2, kInterpolation[2][ratio], expByte2));

  if constexpr (EP_FILTER_ENABLED) {
    // This disabled filter needs full 17.4 state precision. The clip20 bounds use a different scale,
    // and the hardware overflow behavior is unresolved.
    output = epMul16x14(output, (voice.voiceFlags_38 >> 12) & 0x0f, 3);

    // Filter (b16 of the coefficient registers has an unknown role, not used)
    const bool hpf = (voice.voiceFlags_38 >> 3) & 1;
    const uint32_t cutoff = voice.cutoff_28 & 0xffff;
    const uint32_t dampening = voice.dampening_24 & 0xffff;
    voice.filterState_00 = clip20(int64_t(voice.filterState_00) + epMul16x14(cutoff, voice.filterState_04, 15));
    const int32_t hp = clip20(int64_t(output) - voice.filterState_00 - epMul16x14(dampening, voice.filterState_04, 15));
    voice.filterState_04 = clip20(int64_t(voice.filterState_04) + epMul16x14(cutoff, hp, 15));
    output = hpf ? hp : voice.filterState_00;
  }

  // Volume
  // TODO: volume envelopes, using volDest_30 as shortcut for now
  output = epMul16x14(output, (voice.volDest_30 & 0x7fff) << 1, 14);

  // DPCM
  // TODO: pitch b16
  const uint32_t next_phase = sub_phase + (voice.increment_2c & 0xffff);
  unsigned next_phase_int = next_phase >> 14;
  // Loop-invariants hoisted out of the per-step loop; the bidirectional and
  // forward cases are split so the mode test leaves the hot path. The
  // exponent byte is shared across steps in the same 32-sample block
  // (branchless dedup, like the interpolation taps) — the first step is at
  // address0, whose byte the interpolation above already loaded (expByte0).
  uint32_t curExpAddr = expAddr0;
  uint8_t  curExpByte = expByte0;
  if (bidir_loop_mode) {
    while (next_phase_int--) {
      const uint32_t ea = exponentByteAddr(address0);
      curExpByte = (ea == curExpAddr) ? curExpByte : romByte(bank, ea);
      curExpAddr = ea;
      voice.dpcmState_08 = clip17(int64_t(voice.dpcmState_08) + deltaAt(bank, address0, curExpByte));
      address0 = bounceAddress(address0, loopAddr, endAddr, &bidir_loop_state);
    }
  } else {
    const bool irq_enabled = !((voice.voiceFlags_38 >> 1) & 1);
    while (next_phase_int--) {
      const uint32_t ea = exponentByteAddr(address0);
      curExpByte = (ea == curExpAddr) ? curExpByte : romByte(bank, ea);
      curExpAddr = ea;
      voice.dpcmState_08 = clip17(int64_t(voice.dpcmState_08) + deltaAt(bank, address0, curExpByte));
      bool reached_end = false;
      address0 = nextAddress(address0, loopAddr, endAddr, &reached_end);
      if (reached_end && !voice.voiceIrqHappened) {
        voice.voiceIrqHappened = true;
        voice.voiceIrqPending = irq_enabled;
      }
    }
  }

  voice.voiceState_20 = (uint32_t(bidir_loop_state) << 16) | ((next_phase & 0x3fff) << 2);
  voice.addrStart_18 = address0;

  if (voice.voiceIrqPending) {
    irq_pending_ = true;
  }

  return output;
}

void EPEmulator::renderFrame(int32_t voices[kMaxVoiceCount]) {
  for (unsigned voice = 0; voice < kMaxVoiceCount; ++voice) {
    voices[voice] = renderVoice(voices_[voice], voice);
  }
}

}	// namespace epLib
