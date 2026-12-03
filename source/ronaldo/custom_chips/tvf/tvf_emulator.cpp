#include "tvf_emulator.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// MB87424 TVF chip emulator
// 32 voices amplitude and state-variable filter with resonance and params interpolation
// 16 cycles per voice per sample
//
// Internally, the die features the following components:
// - multiplier: ONE 14x18 array (top 25 bits, >>7)
// - 24bit adder (DSP accumulator)
// - 18bit adder (param interpolation / envelope)
// - RAM A: 24bit x 128word (4 words/voice: filter state, damping, mode)
// - RAM B: 20bit x 192word (6 words/voice: cutoff, gain, steps, targets)
//

// Host interface map (on write):
// 0x00: SVF integrator, BP tap      (24 bit, per voice)
// 0x04: Working/result word         (normal modes: post-gain output; see below)
// 0x08: Damping + filter flags      (24 bit, per voice)
//      b0:      ring sum (also sum the ring's B input into its output)
//      b1-b2:   filter mode (0=LPF, 1=HPF, 2=BPF, 3=previous filter tap)
//      b3-b4:   structure (4 topologies)
//      b5-b7:   unused
//      b8-b20:  damping / resonance (Q12, 0x1000 == 1.0, 0x0000 == self-osc)
// 0x0c: SVF integrator, LP tap      (24 bit, per voice)
// 0x10: Voice enable mask, high     (16 bit, global)
// 0x12: Voice enable mask, low      (16 bit, global)
// 0x14: Voice/ramp scan control      (16 bit, global)
//      [12:8] first voice, [4:0] last voice; wrap switches cutoff/gain pass.
//      Frame sync also ends a partial pass. The usual firmware configuration is 0x001f.
// 0x16: Output accumulation: low 3 bits select independent / groups / continuous
// 0x18: Glide rate                  (16 bit, global, low 5 bits)
// 0x1a-0x1e: no effect in tested ramp/DC/dynamic single-voice cases
// 0x20: Cutoff current              (20 bit, per voice)
// 0x24: Gain current                (20 bit, per voice)
// 0x28: Cutoff glide step           (20 bit, per voice, signed, host-writable)
// 0x2c: Gain glide step             (20 bit, per voice, signed, host-writable)
// 0x30: Cutoff target               (20 bit, per voice)
//      b19:     1 = full-distance step (rate 0), 0 = use global glide rate
//      b4-b18:  destination (Q14, cutoff word << 4)
// 0x34: Gain target                 (20 bit, per voice, same layout)
// 0x38: reserved/limit (reads railed 0x0fffff, no firmware writer)
// 0x3c: selector retains the preceding read latch; no storage word
// 0x40-0x7c: Mirror of 0x00-0x3c, write voice number to read address-0x40.
//      Bit1 is ignored everywhere, bit4 additionally in the 0x40 block, so e.g.
//      0x4a aliases 0x48. Also sets the WRITE context.

// Host interface map (on read):
// 0x00: Read port, lane A (low 16 bits of the selected 24 bit value)
// 0x02: Read port, lane B (high 8 bits)
// ...aliased across the whole window; only address bit A1 decodes.

// 24 bit register packing (0x00-0x0c), one RAM A word over two bus words:
// on write:    reg + 0 = val >> 8
//              reg + 2 = (val & 0xff) << 8      (low byte of that word unused)
// on readback: reg + 0 = val & 0xffff
//              reg + 2 = val >> 16
// The firmware writes reg+2 FIRST and reg+0 second at every site (ROM 0x355BA,
// 0x3BB02, 0x32B5A), so the reg+0 write is the commit point.
//

// 20 bit register packing (0x20-0x3c), one RAM B word over two bus words:
// on write:    reg + 0 = val >> 4
//              reg + 2 = (val & 0xf) << 12
// on readback: reg + 0 = val & 0xffff
//              reg + 2 = val >> 16

namespace tvfLib
{

namespace {

constexpr int mulUnity = 0x4000;

// THE multiplier: one 14x18 array shared by everything (TVA, ring, mix, both
// SVF integrators), feeding the one 24-bit accumulator. Everything in the
// accumulator/RAM domain is DIE SCALE (working << 6). The signal port takes
// an 18-bit WORKING value -- bus audio directly, die-scale words as word>>6
// (their 6 fraction bits exist only for the accumulator and are dropped at
// the port; the shifts are explicit at the call sites). The product = top 25
// bits of the array = (signal * Q14coeff) >> 8, landing at die scale.
inline int64_t mul18x14(int64_t signal_18, int64_t coeff_14) {
  return (signal_18 * coeff_14) >> 8;
}

// TVA's working-scale product wraps to signed 19 bits before output summation.
// Only min18*min16 overflows; neighboring products remain wide, not sat18.
inline int64_t tvaProduct(int64_t signal, int64_t gain) {
  const uint32_t raw = uint32_t((signal * gain) >> 14) & 0x7ffff;
  return int64_t(int32_t(raw ^ 0x40000) - 0x40000) * 64;
}

inline int32_t signExtend24(uint32_t raw) {
  return int32_t(raw ^ 0x800000) - 0x800000;
}

inline int32_t sat24(int64_t value) {
  constexpr int64_t kSampleMax = (1 << 23) - 1;   // +8388607
  constexpr int64_t kSampleMin = -(1 << 23);      // -8388608
  if (value > kSampleMax) return kSampleMax;
  if (value < kSampleMin) return kSampleMin;
  return int32_t(value);
}

// The subtract path rounds the product toward negative infinity before subtraction. Its limiter detects
// sign reversal. Damping uses the full-sum limiter below.
inline int32_t addAudio(int64_t acc, int64_t term) {
  const int32_t result = signExtend24(uint32_t(acc + term) & 0xffffff);
  if (acc >= 0 && term >= 0 && result < 0) return 0x7fffff;
  if (acc < 0 && term < 0 && result >= 0) return -0x800000;
  return result;
}
inline int32_t mac(int64_t acc, int64_t sig_18, int64_t coeff_14) {
  return addAudio(acc, mul18x14(sig_18, coeff_14));
}
inline int32_t macSub(int64_t acc, int64_t sig_18, int64_t coeff_14) {
  return addAudio(acc, -mul18x14(sig_18, coeff_14));
}

inline int32_t integrate(int64_t acc, int64_t signal, int64_t coefficient) {
  const int64_t sum = acc + mul18x14(signal, coefficient);
  const int32_t result = signExtend24(uint32_t(sum) & 0xffffff);
  // Limit sign reversal, including opposite-sign operands whose wide product
  // dominates. A whole-modulus wrap that retains the true sum sign survives.
  if (sum < 0 && result >= 0) return -0x800000;
  if (sum >= 0 && result < 0) return 0x7fffff;
  return result;
}

inline int32_t ringMac(int64_t acc, int64_t a, int64_t b) {
  // One 14x18 array: clamp A to signed 15 bits, discard its low bit, then
  // retain the top 25 product bits. This is distinct from the gain operation.
  if (a > 16383) a = 16383;
  if (a < -16384) a = -16384;
  // The 24-bit adder receives the signed-minimum product +0x800000 as -0x800000.
  return addAudio(acc, signExtend24(uint32_t(((a >> 1) * b) >> 7) & 0xffffff));
}

// Main words commit the shared fractional latch, not a read/modify/write of RAM.
void writeReg24(uint32_t* dest, uint16_t value, uint8_t fraction) {
  *dest = (uint32_t(value) << 8) | fraction;
}
void writeReg24(int32_t* dest, uint16_t value, uint8_t fraction) {
  *dest = signExtend24((uint32_t(value) << 8) | fraction);
}
void writeReg20(uint32_t* dest, uint16_t value, uint8_t fraction) {
  *dest = (uint32_t(value) << 4) | (fraction >> 4);
}

}  // namespace

TVFEmulator::TVFEmulator(const bool littleEndianBus) : little_endian_bus_(littleEndianBus) { reset(); }

void TVFEmulator::reset() {
  memset(global_, 0, sizeof(global_));
  memset(voices_, 0, sizeof(voices_));
  active_mask_ = 0;
  ramp_scan_ = 0;
  glide_rate_ = 0;
  selected_voice_ = 0;
  host_fraction_ = 0;
  ramp_parameter_ = 0;
  filter_latch_ = 0;
  output_latch_ = 0;
  bus_latch_ = 0;
  audio_control_ = 0;
  port_reg_ = 0;
  port_voice_ = 0;
  port_latch_ = 0;
}


int32_t TVFEmulator::glideStep(int32_t dist20, uint8_t rate) {
  if ((rate & 0x1f) == 0) return dist20 | 1;
  if ((rate & 0x1f) == 0x1f) return int32_t(int64_t(dist20) >> 10) | 1;
  static const int kMant[4] = {16, 13, 11, 9};
  const int shift = (rate >> 2) & 7;
  // The final rate group rounds odd mantissas down to even, giving 12 and 10 for rates 29 and 30.
  const int mantissa = shift == 7 ? (kMant[rate & 3] & ~1) : kMant[rate & 3];
  const int64_t step = (int64_t(dist20) * mantissa) >> (6 + shift);
  return int32_t(step) | 1;
}

void TVFEmulator::armGlide(int32_t cur20, int32_t tgt20, uint8_t rate,
                           int32_t* step20) {
  // The step generator uses the integer target, but endpoint comparison keeps
  // its fractional nibble. Even equal endpoints generate a persistent +1 step.
  // Hardware random reloads and all low nibbles: quantize the distance to
  // a multiple of four before rate scaling, even with the full-step flag.
  const int32_t dist = ((tgt20 & ~15) - (cur20 & 0x7ffff)) & ~3;
  *step20 = glideStep(dist, rate);
}

void TVFEmulator::write(uint16_t offset, uint8_t value) {
  offset &= 0x7f;
  global_[offset] = value;
  if (offset & 1) {
    const uint16_t word = little_endian_bus_
        ? uint16_t(global_[offset - 1]) | (uint16_t(value) << 8)
        : (uint16_t(global_[offset - 1]) << 8) | uint16_t(value);
    write16(uint16_t(offset - 1), word);
  }
}

void TVFEmulator::write16(uint16_t offset, uint16_t value) {
  // global control block
  switch (offset) {
    case 0x10: active_mask_ = (active_mask_ & 0x0000ffff) | (uint32_t(value) << 16); return;
    case 0x12: active_mask_ = (active_mask_ & 0xffff0000) | value; return;
    case 0x14: ramp_scan_ = value; return;
    case 0x16: audio_control_ = value & 7; return;
    case 0x18: glide_rate_ = uint8_t(value); return;
    case 0x1a: return;
    case 0x1c: return;
    case 0x1e: return;
    default: break;
  }

  // voice read/select
  if (offset >= 0x40) {
    selected_voice_ = value & 0x1f;
    host_fraction_ = 0;
    port_reg_ = offset < 0x60 ? uint8_t(offset & 0x0c)
                              : uint8_t(0x20 | (offset & 0x1c));
    port_voice_ = uint8_t(value & 0x1f);
    port_latch_ = readPort24();  // Approximation: silicon fetch needs subsequent clocks.
    return;
  }

  // Tail transfers only change the shared input latch. Any selector clears it;
  // global writes leave it alone. Pending-write retargeting still needs clocks.
  if ((offset < 0x10 || (offset >= 0x20 && offset < 0x38)) && (offset & 2)) {
    host_fraction_ = uint8_t(value >> 8);
    return;
  }
  Voice& voice = voices_[selected_voice_];

  // per-voice block
  switch (offset) {
  case 0x00: writeReg24(&voice.svfStateBand_00, value, host_fraction_); break;
  case 0x04: writeReg24(&voice.result_04, value, host_fraction_); break;

  case 0x08: writeReg24(&voice.filterControl_08, value, host_fraction_); break;

  case 0x0c: writeReg24(&voice.svfStateLow_0c, value, host_fraction_); break;

  case 0x20:
    writeReg20(&voice.cutoffCurrent_20, value, host_fraction_);
    break;
  case 0x24:
    writeReg20(&voice.gainCurrent_24, value, host_fraction_);
    break;

  // The signed 20-bit step words are host writable, including during a glide.
  // Zero freezes it; a replacement step is used on
  // the next tick, with the ordinary endpoint comparison/clamp.
  case 0x28: case 0x2c: {
    int32_t& destination = offset < 0x2c ? voice.cutoffStep_28 : voice.gainStep_2c;
    uint32_t raw = uint32_t(destination) & 0xfffff;
    writeReg20(&raw, value, host_fraction_);
    destination = int32_t(raw ^ 0x80000) - 0x80000;
    break;
  }

  case 0x30:
    writeReg20(&voice.cutoffTarget_30, value, host_fraction_);
    {
      armGlide(int32_t(voice.cutoffCurrent_20),
               int32_t(voice.cutoffTarget_30 & kTargetValue),
               (voice.cutoffTarget_30 & kTargetFullStep) ? 0 : glide_rate_,
               &voice.cutoffStep_28);
    }
    break;
  case 0x34:
    writeReg20(&voice.gainTarget_34, value, host_fraction_);
    {
      armGlide(int32_t(voice.gainCurrent_24),
               int32_t(voice.gainTarget_34 & kTargetValue),
               (voice.gainTarget_34 & kTargetFullStep) ? 0 : glide_rate_,
               &voice.gainStep_2c);
    }
    break;

  default: break;
  }
}

uint32_t TVFEmulator::readPort24() const {
  const Voice& voice = voices_[port_voice_];
  switch (port_reg_) {
    case 0x00: return uint32_t(voice.svfStateBand_00) & 0xffffff;  // SVF BP integrator (die scale)
    case 0x04: return uint32_t(voice.result_04) & 0xffffff;  // normal-mode post-gain result
    case 0x08: return voice.filterControl_08 & 0xffffff;
    case 0x0c: return uint32_t(voice.svfStateLow_0c) & 0xffffff;   // SVF LP integrator (die scale)
    case 0x20: return voice.cutoffCurrent_20 & 0xfffff;
    case 0x24: return voice.gainCurrent_24 & 0xfffff;
    case 0x28: return uint32_t(voice.cutoffStep_28) & 0xfffff;
    case 0x2c: return uint32_t(voice.gainStep_2c) & 0xfffff;
    case 0x30: return voice.cutoffTarget_30 & 0xfffff;
    case 0x34: return voice.gainTarget_34 & 0xfffff;
    case 0x38: return 0x0fffff;
    case 0x3c: return port_latch_;
    default: return 0;
  }
}

uint8_t TVFEmulator::read(uint16_t offset) const {
  offset &= 0x7f;
  // The hardware also holds the selected value across frames. Bus byte order
  // changes lane packing, not whether the read port is latched.
  const uint32_t v24 = port_latch_;
  const uint16_t lane = (offset & 2) ? uint16_t(v24 >> 16)
                                     : uint16_t(v24 & 0xffff);
  return little_endian_bus_ ? uint8_t((offset & 1) ? (lane >> 8) : lane)
                            : uint8_t((offset & 1) ? lane : (lane >> 8));
}

enum class MuxMode : uint8_t {
    LowPass = 0,
    HighPass = 1,
    BandPass = 2,
    Previous = 3,
};

enum class MuxStructure : uint8_t {
    Single = 0,
    Serial = 1,
    RingPre = 2,
    RingPost = 3,
};

[[noreturn]] static void invalidMuxSelector() {
    assert(false && "TVF mux selector outside its two-bit range");
    abort();
}

static inline int32_t filterModeMux(MuxMode mode, int32_t svfStateLow_00, int32_t svfStateHigh_04, int32_t svfStateBand_0c, int32_t previous) {
    switch (mode) {
        case MuxMode::LowPass: return svfStateLow_00;
        case MuxMode::HighPass: return svfStateHigh_04;
        case MuxMode::BandPass: return svfStateBand_0c;
        case MuxMode::Previous: return previous;
    }
    invalidMuxSelector();
}

static inline int32_t preRingBypassMux(int32_t input, MuxStructure struct_, int32_t bypass) {
    switch (struct_) {
        case MuxStructure::Single: return input;
        case MuxStructure::Serial: return input;
        case MuxStructure::RingPre: return bypass ? input : 0;
        case MuxStructure::RingPost: return input;
    }
    invalidMuxSelector();
}

static inline int32_t postRingBypassMux(int32_t input, MuxStructure struct_, int32_t bypass) {
    switch (struct_) {
        case MuxStructure::Single: return input;
        case MuxStructure::Serial: return input;
        case MuxStructure::RingPre: return input;
        case MuxStructure::RingPost: return bypass ? input : 0;
    }
    invalidMuxSelector();
}

static inline int32_t mixMux(int32_t input, MuxStructure struct_) {
    switch (struct_) {
        case MuxStructure::Single: return 0;
        case MuxStructure::Serial: return input;
        case MuxStructure::RingPre: return 0;
        case MuxStructure::RingPost: return 0;
    }
    invalidMuxSelector();
}

static inline int32_t preTvaAMux(int32_t gainA, MuxStructure struct_) {
    switch (struct_) {
        case MuxStructure::Single: return mulUnity;
        case MuxStructure::Serial: return mulUnity;
        case MuxStructure::RingPre: return gainA;
        case MuxStructure::RingPost: return mulUnity;
    }
    invalidMuxSelector();
}

static inline int64_t& tvfAMux(MuxStructure struct_, int64_t& accA, int64_t& accB) {
    switch (struct_) {
        case MuxStructure::Single: return accA;
        case MuxStructure::Serial: return accB;
        case MuxStructure::RingPre: return accB;
        case MuxStructure::RingPost: return accA;
    }
    invalidMuxSelector();
}

template<size_t RenderVoiceCount>
void TVFEmulator::processFrame(const int32_t* const in_voices,
                               int32_t* const out_voices) {
  static_assert(RenderVoiceCount > 0, "TVF must render at least one voice");
  static_assert(RenderVoiceCount <= kVoiceSlots, "TVF render count exceeds its physical voice slots");
  static_assert((RenderVoiceCount & 1) == 0, "TVF renders paired voice contexts");
  const uint32_t active_mask = active_mask_;

  const auto advance = [](uint32_t current, int32_t step, uint32_t target, uint32_t retained) {
    int32_t next = int32_t(current & 0x7ffff) + step;
    const int32_t endpoint = int32_t(target & 0x7ffff);
    if ((step >= 0 && next >= endpoint) || (step < 0 && next <= endpoint))
      next = endpoint & ~15;
    return (uint32_t(next) & 0x7ffff) | retained;
  };
  
  const auto advanceRamps = [&]() {
    const unsigned first = (ramp_scan_ >> 8) & 31;
    const unsigned last = ramp_scan_ & 31;
    unsigned rampVoice = first;
    bool wrapped = false;
    for (size_t slot = 0; slot < RenderVoiceCount; ++slot) {
      Voice& voice = voices_[rampVoice];
      if (active_mask & (1u << rampVoice)) {
        if (ramp_parameter_ == 0)
          voice.cutoffCurrent_20 = advance(voice.cutoffCurrent_20, voice.cutoffStep_28,
                                          voice.cutoffTarget_30, voice.gainCurrent_24 & 0x80000);
        else
          voice.gainCurrent_24 = advance(voice.gainCurrent_24, voice.gainStep_2c,
                                        voice.gainTarget_34, voice.gainCurrent_24 & 0x80000);
      }
      wrapped = rampVoice == last;
      if (wrapped) {
        rampVoice = first;
        ramp_parameter_ ^= 1;
      } else {
        rampVoice = (rampVoice + 1) & 31;
      }
    }
    if (!wrapped) ramp_parameter_ ^= 1;
  };

  for (size_t index = 0; index < RenderVoiceCount; index += 2) {
    Voice& vA = voices_[index];
    Voice& vB = voices_[index + 1];
    
    const bool active_A = ((active_mask >> index) & 1) != 0;
    const bool active_B = ((active_mask >> (index + 1)) & 1) != 0;
    
    const uint32_t flags_A = vA.filterControl_08 & 0xff;
    const uint32_t flags_B = vB.filterControl_08 & 0xff;
    
    const int32_t input_A = in_voices[index];
    const int32_t input_B = in_voices[index + 1];
    const int32_t gain_A = int16_t(vA.gainCurrent_24 >> 4);
    const int32_t gain_B = int16_t(vB.gainCurrent_24 >> 4);
    const int32_t f_A = int32_t((vA.cutoffCurrent_20 & 0x7ffc0) >> 4);
    const int32_t f_B = int32_t((vB.cutoffCurrent_20 & 0x7ffc0) >> 4);
    const int32_t q_A = int32_t((vA.filterControl_08 >> 8) & 0x1fff) << 2;
    const int32_t q_B = int32_t((vB.filterControl_08 >> 8) & 0x1fff) << 2;
    int32_t &svfStateBand_00_A = vA.svfStateBand_00;
    int32_t &svfStateBand_00_B = vB.svfStateBand_00;
    int32_t svfStateHigh_04_A = 0;
    int32_t svfStateHigh_04_B = 0;
    int32_t &svfStateLow_0c_A = vA.svfStateLow_0c;
    int32_t &svfStateLow_0c_B = vB.svfStateLow_0c;
    const auto mode_A = static_cast<MuxMode>((vA.filterControl_08 & 0x06) >> 1);
    const auto mode_B = static_cast<MuxMode>((vB.filterControl_08 & 0x06) >> 1);
    const auto struct_A = static_cast<MuxStructure>((vA.filterControl_08 & 0x18) >> 3);
    // const uint32_t struct_B = (vB.filterControl_08 & 0x18) >> 3; // doesn't depend on this
    const uint32_t tvfRingBypass_A = (vA.filterControl_08 & 0x01) != 0;
    // const uint32_t tvfRingBypass_B = (vB.filterControl_08 & 0x01) != 0; // doesn't depend on this

    //
    // algorithm
    // ===================================

    // The accumulator (out_A/out_B) and the RAM A states run at DIE SCALE
    // (working << 6): sat24 on them clamps the working values at +-2^17 --
    // the hardware's resonance amplitude limiter. The multiplier's 18-bit
    // signal port takes WORKING values: bus inputs directly (input_A/B),
    // die-scale values as >>6 -- every >>6 below is that port.
    int64_t out_A = 0, out_B = 0;

    // 0: ??
    out_A = mac(0, input_A, preTvaAMux(gain_A, struct_A));  // 1: pre TVA A
    // Serial mix injects B through the clamped 14-bit path (8191/128),
    // whereas its A contribution retains exact unity scaling.
    out_B = struct_A == MuxStructure::Serial ? ringMac(out_A, 16383, input_B) :
            mac(mixMux(out_A, struct_A), input_B, mulUnity);  // 2: mix A + B
    out_B = ringMac(preRingBypassMux(out_B, struct_A, tvfRingBypass_A), (struct_A == MuxStructure::RingPre && active_A ? out_A >> 6 : 0), out_B >> 6);  // 3: pre RING

    const int32_t pre_filter_result = int32_t(out_B);

    // The active bitmap gates ramps, final output and the ring multiplicand.
    // Normal/serial LP input still excites the filter with the bitmap clear;
    // disabling A in pre-ring mode removes its multiplicative excitation.

    // 4/5/6/7: TVF A
    svfStateLow_0c_A  = integrate(svfStateLow_0c_A,                       svfStateBand_00_A >> 6, f_A);   // 4
    svfStateHigh_04_A = integrate(svfStateLow_0c_A, svfStateBand_00_A >> 6, q_A);  // 5: LP + damping
    // Serial/pre-ring A input comes from the preceding A04 SRAM word. The
    // newly calculated mix is stored below for the next frame (host-injection proof).
    svfStateHigh_04_A = sat24((struct_A == MuxStructure::Serial || struct_A == MuxStructure::RingPre ? vA.result_04 : out_A) - svfStateHigh_04_A);  // 6: full-width subtraction
    svfStateBand_00_A = integrate(svfStateBand_00_A,                      svfStateHigh_04_A >> 6, f_A);   // 7
    filter_latch_ = filterModeMux(mode_A, svfStateLow_0c_A, svfStateHigh_04_A, svfStateBand_00_A, filter_latch_);
    tvfAMux(struct_A, out_A, out_B) = filter_latch_;

    // 8/9/a/b: TVF B
    svfStateLow_0c_B  = integrate(svfStateLow_0c_B,     svfStateBand_00_B >> 6, f_B);   // 8
    svfStateHigh_04_B = integrate(svfStateLow_0c_B, svfStateBand_00_B >> 6, q_B);  // 9: LP + damping
    svfStateHigh_04_B = sat24(out_B - svfStateHigh_04_B);  // a: full-width subtraction
    svfStateBand_00_B = integrate(svfStateBand_00_B,    svfStateHigh_04_B >> 6, f_B);   // b
    filter_latch_ = filterModeMux(mode_B, svfStateLow_0c_B, svfStateHigh_04_B, svfStateBand_00_B, filter_latch_);
    out_B = filter_latch_;

    // Post-gain readback retains the wide product: the hardware reports values
    // outside signed 18 bits. The filter's sat24 limiter does not apply here.
    if (struct_A == MuxStructure::Single || struct_A == MuxStructure::RingPost)
      out_A = tvaProduct(out_A >> 6, gain_A);  // c: post TVA A
    out_B = ringMac(postRingBypassMux(out_B, struct_A, tvfRingBypass_A), (struct_A == MuxStructure::RingPost && active_A ? out_A >> 6 : 0), out_B >> 6);  // d: post RING
    const int32_t ring_result = int32_t(out_B);
    // A direct host overwrite of even 04 appears once in the next odd result.
    // Post-ring therefore consumes the old SRAM word, before storing ring_result.
    out_B = tvaProduct((struct_A == MuxStructure::RingPost ? vA.result_04 : out_B) >> 6, gain_B);  // e: TVA B
    // f: ??

    const auto keepSum = [this](size_t voice) {
      switch (audio_control_) {
        case 0: return false;
        case 1: return (voice & 1) != 0;
        case 2: return (voice & 3) != 0;
        case 3: return (voice & 7) != 0;
        case 4: return voice != 0;
        default: return true;
      }
    };
    const int32_t previous_output = output_latch_;
    vA.result_04 = struct_A == MuxStructure::RingPost ? ring_result :
                   struct_A == MuxStructure::Serial || struct_A == MuxStructure::RingPre ? pre_filter_result :
                   active_A ? int32_t(out_A >> 6) : 0;
    if (uint32_t(struct_A) == 0 && keepSum(index))
      vA.result_04 = sat24(int64_t(vA.result_04) + previous_output);
    const bool coupledCarry = audio_control_ == 0 ? index == 0 : keepSum(index);
    const int32_t carry = uint32_t(struct_A) != 0 ?
                          (coupledCarry ? previous_output : 0) :
                          keepSum(index + 1) ? vA.result_04 : 0;
    vB.result_04 = sat24((active_B ? out_B >> 6 : 0) + carry);
    output_latch_ = vB.result_04;
    // The output bus emits completed sums, not every SRAM-04 writeback.
    // Coupled even words hold internal staging and never drive an audio slot.
    const auto emit = [this](size_t voice) {
      switch (audio_control_) {
        case 0: return true;
        case 1: return (voice & 1) == 1;
        case 2: return (voice & 3) == 3;
        case 3: return (voice & 7) == 7;
        case 4: return voice == 31;
        default: return false;
      }
    };
    if (struct_A == MuxStructure::Single && emit(index)) bus_latch_ = vA.result_04;
    out_voices[index] = bus_latch_;
    if (emit(index + 1)) bus_latch_ = vB.result_04;
    out_voices[index + 1] = bus_latch_;
  }
  // Coefficients feed audio before this frame's ramp writeback.
  advanceRamps();
}

template void TVFEmulator::processFrame<24>(const int32_t*, int32_t*);
template void TVFEmulator::processFrame<32>(const int32_t*, int32_t*);

}	// namespace tvfLib
