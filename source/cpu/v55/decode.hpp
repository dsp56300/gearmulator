// Byte-level instruction parse: prefixes, opcode, mod-reg-r/m, displacement
// and immediates, plus the total length.  Handler selection is the fill's
// business (exec.cpp); this only establishes the layout.
#pragma once
#include "cpu/v55/icache.hpp"
#include "cpu/v55/types.hpp"

namespace v55 {

struct DecodedInsn {
  u8 opcode = 0;   // primary opcode
  u8 sub = 0;      // second opcode byte of the 0F group
  u8 modrm = 0;
  u16 imm = 0;
  u16 disp = 0;
  u8 len = 0;
  u8 seg = kNoSeg;
  u8 x = 0;        // kCellIram | REP kind
  bool has_modrm = false;
};

// Layout of the operands that follow a primary opcode.
enum class OperandForm : u8 {
  None,      // no bytes
  ModRm,     // mod-reg-r/m (+ displacement)
  ModRmI8,   // mod-reg-r/m + imm8
  ModRmI16,  // mod-reg-r/m + imm16
  I8,        // imm8 / rel8 / port
  I16,       // imm16 / rel16 / direct address
  Far,       // imm16 offset + imm16 segment
  I16I8,     // ENTER: imm16 + imm8
  Group3,    // F6 / F7: mod-reg-r/m, plus an immediate for TEST (/0)
  Prefix,    // handled by the prefix loop
  Secondary, // 0F: second opcode byte
};

inline OperandForm operand_form(u8 op, Variant v) {
  switch (op) {
    case 0x26: case 0x2E: case 0x36: case 0x3E: case 0x64: case 0x65: case 0xF2: case 0xF3: return OperandForm::Prefix;
    case 0xF1: return v == Variant::V25 ? OperandForm::I8 : OperandForm::Prefix;  // BRKS imm8 / IRAM prefix
    case 0x0F: return OperandForm::Secondary;
    case 0x63: return v == Variant::V25 ? OperandForm::I8 : OperandForm::None;   // BRKN imm8 / (DS2, unimplemented)
    case 0x9A: case 0xEA: return OperandForm::Far;
    case 0xC8: return OperandForm::I16I8;
    case 0xF6: case 0xF7: return OperandForm::Group3;
    default: break;
  }
  if (op < 0x40) {
    switch (op & 7) {
      case 0: case 1: case 2: case 3: return OperandForm::ModRm;
      case 4: return OperandForm::I8;
      case 5: return OperandForm::I16;
      default: return OperandForm::None;  // segment push/pop, decimal adjusts
    }
  }
  if (op < 0x60) return OperandForm::None;
  if (op < 0x70) {
    switch (op) {
      case 0x62: case 0x6B: return op == 0x6B ? OperandForm::ModRmI8 : OperandForm::ModRm;
      case 0x68: return OperandForm::I16;
      case 0x69: return OperandForm::ModRmI16;
      case 0x6A: return OperandForm::I8;
      default: return OperandForm::None;
    }
  }
  if (op < 0x80) return OperandForm::I8;
  if (op < 0x90) {
    switch (op) {
      case 0x80: case 0x82: case 0x83: return OperandForm::ModRmI8;
      case 0x81: return OperandForm::ModRmI16;
      default: return OperandForm::ModRm;
    }
  }
  if (op < 0xA0) return OperandForm::None;
  if (op < 0xA4) return OperandForm::I16;
  if (op < 0xA8) return OperandForm::None;
  if (op == 0xA8) return OperandForm::I8;
  if (op == 0xA9) return OperandForm::I16;
  if (op < 0xB0) return OperandForm::None;
  if (op < 0xB8) return OperandForm::I8;
  if (op < 0xC0) return OperandForm::I16;
  switch (op) {
    case 0xC0: case 0xC1: case 0xC6: return OperandForm::ModRmI8;
    case 0xC2: case 0xCA: return OperandForm::I16;
    case 0xC4: case 0xC5: return OperandForm::ModRm;
    case 0xC7: return OperandForm::ModRmI16;
    case 0xCD: return OperandForm::I8;
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: return OperandForm::ModRm;
    case 0xD4: case 0xD5: return OperandForm::I8;
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: return OperandForm::ModRm;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: case 0xE7: return OperandForm::I8;
    case 0xE8: case 0xE9: return OperandForm::I16;
    case 0xEB: return OperandForm::I8;
    case 0xFE: case 0xFF: return OperandForm::ModRm;
    default: return OperandForm::None;
  }
}

// Operand bytes of the 0F secondary group.
inline OperandForm secondary_form(u8 sub) {
  if (sub >= 0x10 && sub <= 0x17) return OperandForm::ModRm;       // bit ops, bit in CL
  if (sub >= 0x18 && sub <= 0x1F) return OperandForm::ModRmI8;     // bit ops, immediate bit
  switch (sub) {
    case 0x28: case 0x2A: case 0x2D: case 0x94: case 0x95: return OperandForm::ModRm;
    case 0x31: case 0x33: return OperandForm::I8;  // bitfield INS/EXT: unimplemented, one byte consumed
    default: return OperandForm::None;
  }
}

// `fetch(i)` returns code byte i relative to the instruction start.
template <class Fetch>
DecodedInsn decode(Fetch fetch, Variant v) {
  DecodedInsn d;
  unsigned pos = 0;
  // Prefixes: segment overrides, REP, IRAM.  The last override wins.
  for (;;) {
    const u8 b = fetch(pos);
    if (b == 0x26) { d.seg = kDS1; ++pos; continue; }
    if (b == 0x2E) { d.seg = kPS; ++pos; continue; }
    if (b == 0x36) { d.seg = kSS; ++pos; continue; }
    if (b == 0x3E) { d.seg = kDS0; ++pos; continue; }
    if (b == 0xF1 && v == Variant::V55) { d.x |= kCellIram; ++pos; continue; }
    if (b == 0xF2 || b == 0xF3 || b == 0x64 || b == 0x65) {
      const RepKind k = b == 0xF2 ? RepKind::RepNe : b == 0xF3 ? RepKind::RepE : b == 0x64 ? RepKind::RepNc : RepKind::RepC;
      d.x = u8((d.x & ~kCellRepMask) | (u8(k) << kCellRepShift));
      ++pos;
      continue;
    }
    if (pos >= 8) break;  // runaway prefix chain: stop decoding prefixes
    break;
  }
  d.opcode = fetch(pos++);
  OperandForm form = operand_form(d.opcode, v);
  if (form == OperandForm::Secondary) {
    d.sub = fetch(pos++);
    form = secondary_form(d.sub);
  } else if (form == OperandForm::Prefix) {
    form = OperandForm::None;  // cannot happen: consumed above; a 9th prefix executes as nothing
  }
  auto modrm = [&] {
    d.has_modrm = true;
    d.modrm = fetch(pos++);
    const u8 mod = d.modrm >> 6, rm = d.modrm & 7;
    if (mod == 0 && rm == 6) { d.disp = u16(fetch(pos) | (fetch(pos + 1) << 8)); pos += 2; }
    else if (mod == 1) { d.disp = u16(s16(s8(fetch(pos++)))); }
    else if (mod == 2) { d.disp = u16(fetch(pos) | (fetch(pos + 1) << 8)); pos += 2; }
  };
  switch (form) {
    case OperandForm::None: break;
    case OperandForm::ModRm: modrm(); break;
    case OperandForm::ModRmI8: modrm(); d.imm = fetch(pos++); break;
    case OperandForm::ModRmI16: modrm(); d.imm = u16(fetch(pos) | (fetch(pos + 1) << 8)); pos += 2; break;
    case OperandForm::I8: d.imm = fetch(pos++); break;
    case OperandForm::I16: d.imm = u16(fetch(pos) | (fetch(pos + 1) << 8)); pos += 2; break;
    case OperandForm::Far:
      d.imm = u16(fetch(pos) | (fetch(pos + 1) << 8));
      d.disp = u16(fetch(pos + 2) | (fetch(pos + 3) << 8));
      pos += 4;
      break;
    case OperandForm::I16I8:
      d.imm = u16(fetch(pos) | (fetch(pos + 1) << 8));
      d.modrm = fetch(pos + 2);  // level
      pos += 3;
      break;
    case OperandForm::Group3:
      modrm();
      if ((d.modrm & 0x38) == 0) {
        if (d.opcode == 0xF6) d.imm = fetch(pos++);
        else { d.imm = u16(fetch(pos) | (fetch(pos + 1) << 8)); pos += 2; }
      }
      break;
    default: break;
  }
  d.len = u8(pos);
  return d;
}

}  // namespace v55
