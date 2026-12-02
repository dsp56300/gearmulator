// NEC V55-PI (uPD70433) / V25 (uPD70320) core: shared types.
//
// Both chips run the V30 instruction set with the NEC register-bank
// extensions; they differ in the on-chip peripherals, the SFR map, the reset
// register bank and the interrupt controller.
#pragma once
#include <bit>

#include "common/types.hpp"

namespace v55 {

using emu::s16;
using emu::s32;
using emu::s64;
using emu::s8;
using emu::u16;
using emu::u32;
using emu::u64;
using emu::u8;

enum class Variant : u8 { V55, V25 };

// Timing model: every executed instruction (prefixes and a complete REP loop
// included) takes a fixed number of states, and an interrupt entry takes
// none.  This is the average-clock approximation the boards were tuned
// against; per-instruction tables can replace it later.
constexpr u32 kStatesPerInstruction = 20;

// Register file: 256 words of internal RAM, one 16-word bank per register
// bank (16 banks on the V55, 8 on the V25).  Indices within a bank.
enum WordReg : u8 {
  kDS2 = 0, kDS3 = 1,
  kVectorPc = 1, kPswSave = 2, kPcSave = 3,
  kDS0 = 4, kSS = 5, kPS = 6, kDS1 = 7,
  kIY = 8, kIX = 9, kBP = 10, kSP = 11, kBW = 12, kDW = 13, kCW = 14, kAW = 15,
};
// Byte registers: byte offsets within a bank (little-endian host order).
enum ByteReg : u8 {
  kBL = 0x18, kBH = 0x19, kDL = 0x1A, kDH = 0x1B, kCL = 0x1C, kCH = 0x1D, kAL = 0x1E, kAH = 0x1F,
};
constexpr u8 kNoSeg = 0xFF;

// PSW bits (the packed form used by PUSHF / interrupts / bank switches).
constexpr u16 kPswCy = 0x0001, kPswIbrk = 0x0002, kPswP = 0x0004, kPswAc = 0x0010, kPswZ = 0x0040,
              kPswS = 0x0080, kPswBrk = 0x0100, kPswIe = 0x0200, kPswDir = 0x0400, kPswV = 0x0800;

// Interrupt vectors.
enum Vector : u8 {
  kVecDivide = 0, kVecTrap = 1, kVecNmi = 2, kVecBrk3 = 3, kVecBrkV = 4, kVecChkind = 5,
  kVecWdt = 8, kVecIntP0 = 9, kVecIntP1 = 10, kVecIntP2 = 11, kVecIntP3 = 12, kVecIntP4 = 13, kVecIntP5 = 14,
  kVecCm00 = 16, kVecCm01 = 17, kVecCm10 = 18, kVecCm11 = 19, kVecCm21 = 20, kVecCm31 = 21,
  kVecIntD0 = 22, kVecIntD0S = 23, kVecIntD1 = 24, kVecIntD1S = 25,
  kVecSer0 = 26, kVecSer1 = 27, kVecSr0 = 28, kVecSr1 = 29, kVecSt0 = 30, kVecSt1 = 31,
};

// Interrupt request sources (bit masks of the pending word).
enum IrqBit : u32 {
  kIrqNmi = 1u << 1, kIrqWdt = 1u << 2,
  kIrqIntP0 = 1u << 3, kIrqIntP1 = 1u << 4, kIrqIntP2 = 1u << 5, kIrqIntP3 = 1u << 6, kIrqIntP4 = 1u << 7, kIrqIntP5 = 1u << 8,
  kIrqCm00 = 1u << 9, kIrqCm01 = 1u << 10, kIrqCm10 = 1u << 11, kIrqCm11 = 1u << 12, kIrqCm21 = 1u << 13, kIrqCm31 = 1u << 14,
  kIrqD0 = 1u << 15, kIrqD0S = 1u << 16, kIrqD1 = 1u << 17, kIrqD1S = 1u << 18,
  kIrqSer0 = 1u << 19, kIrqSer1 = 1u << 20, kIrqSr0 = 1u << 21, kIrqSr1 = 1u << 22, kIrqSt0 = 1u << 23, kIrqSt1 = 1u << 24,
  kIrqSit = 1u << 25, kIrqPai = 1u << 26, kIrqAd = 1u << 27,
  // V25 timer unit / INTP sources (its own numbering)
  kIrqV25Tm0 = 1u << 2, kIrqV25Tm1 = 1u << 3, kIrqV25Tm2 = 1u << 4,
  kIrqV25P0 = 1u << 7, kIrqV25P1 = 1u << 8, kIrqV25P2 = 1u << 9,
  kIrqV25Tb = 1u << 10, kIrqV25D0 = 1u << 11, kIrqV25D1 = 1u << 12,
};

// PSW.P: even parity of the low byte of the last result.
inline bool parity_even(u8 v) { return (std::popcount(unsigned(v)) & 1) == 0; }

}  // namespace v55
