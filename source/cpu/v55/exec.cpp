// Instruction handlers ("threaded code") and instruction-cache fill.
//
// Semantics follow the NEC V-series user's manual as implemented by the
// MAME NEC core this replaces, quirks included (the decimal adjusts, the
// unmasked shift counts, the I/O port space reading as zero).  Every
// instruction costs kStatesPerInstruction; see types.hpp.
#include <algorithm>
#include <cstdio>

#include "cpu/v55/cpu.hpp"

namespace v55 {

namespace {
constexpr u8 kRegW[8] = {kAW, kCW, kDW, kBW, kSP, kBP, kIX, kIY};
constexpr u8 kRegB[8] = {kAL, kCL, kDL, kBL, kAH, kCH, kDH, kBH};
}  // namespace

struct ExecImpl {
  // --- registers and flags -------------------------------------------------------------
  static u16& W(Cpu& c, unsigned r) { return c.iram_.w[c.rbw_ + r]; }
  static u8& B(Cpu& c, unsigned r) { return c.iram_.b[c.rbb_ + r]; }
  static u16& reg_w(Cpu& c, const Cell* ip) { return W(c, kRegW[(ip->modrm >> 3) & 7]); }
  static u8& reg_b(Cpu& c, const Cell* ip) { return B(c, kRegB[(ip->modrm >> 3) & 7]); }
  static bool CF(const Cpu& c) { return c.carry_ != 0; }
  static bool SF(const Cpu& c) { return c.sign_ < 0; }
  static bool ZF(const Cpu& c) { return c.zero_ == 0; }
  static bool PF(const Cpu& c) { return parity_even(u8(c.parity_)); }
  static bool AF(const Cpu& c) { return c.aux_ != 0; }
  static bool OF(const Cpu& c) { return c.over_ != 0; }
  static void szp8(Cpu& c, u32 v) { c.sign_ = c.zero_ = c.parity_ = u32(s32(s8(v))); c.sign_ = s32(s8(v)); }
  static void szp16(Cpu& c, u32 v) { c.sign_ = c.zero_ = c.parity_ = u32(s32(s16(v))); c.sign_ = s32(s16(v)); }
  static void set_af(Cpu& c, u32 res, u32 src, u32 dst) { c.aux_ = (res ^ (src ^ dst)) & 0x10; }

  // --- effective addresses ------------------------------------------------------------
  // Segment base for an operand whose default segment is `seg`; an override
  // replaces DS0 and SS only; the IRAM prefix removes segmentation.
  static u32 base(const Cpu& c, const Cell* ip, u8 seg) {
    if (c.iram_prefix_) return 0;
    if (ip->seg != kNoSeg && (seg == kDS0 || seg == kSS)) seg = ip->seg;
    return u32(c.sreg(seg)) << 4;
  }
  // Linear address of the mod-r/m memory operand; `eo` receives the offset.
  static u32 ea(Cpu& c, const Cell* ip, u16* eo = nullptr) {
    const u8 m = ip->modrm;
    u16 off;
    u8 seg = kDS0;
    switch (m & 7) {
      case 0: off = u16(W(c, kBW) + W(c, kIX)); break;
      case 1: off = u16(W(c, kBW) + W(c, kIY)); break;
      case 2: off = u16(W(c, kBP) + W(c, kIX)); seg = kSS; break;
      case 3: off = u16(W(c, kBP) + W(c, kIY)); seg = kSS; break;
      case 4: off = W(c, kIX); break;
      case 5: off = W(c, kIY); break;
      case 6: if ((m >> 6) == 0) off = 0; else { off = W(c, kBP); seg = kSS; } break;
      default: off = W(c, kBW); break;
    }
    off = u16(off + ip->disp);
    if (eo) *eo = off;
    return base(c, ip, seg) + off;
  }
  // The word following a memory operand (LES / LDS / far indirect).
  static u16 next_word(Cpu& c, u32 a) { return c.rd16((a & 0xF0000) | ((a + 2) & 0xFFFF)); }

  static bool is_reg(const Cell* ip) { return ip->modrm >= 0xC0; }
  static u32 rm8_read(Cpu& c, const Cell* ip, u32& a) {
    if (is_reg(ip)) return B(c, kRegB[ip->modrm & 7]);
    a = ea(c, ip);
    return c.rd8(a);
  }
  static u32 rm16_read(Cpu& c, const Cell* ip, u32& a) {
    if (is_reg(ip)) return W(c, kRegW[ip->modrm & 7]);
    a = ea(c, ip);
    return c.rd16(a);
  }
  static void rm8_write(Cpu& c, const Cell* ip, u32 a, u32 v) {
    if (is_reg(ip)) B(c, kRegB[ip->modrm & 7]) = u8(v);
    else c.wr8(a, u8(v));
  }
  static void rm16_write(Cpu& c, const Cell* ip, u32 a, u32 v) {
    if (is_reg(ip)) W(c, kRegW[ip->modrm & 7]) = u16(v);
    else c.wr16(a, u16(v));
  }
  static void rm8_put(Cpu& c, const Cell* ip, u32 v) {
    if (is_reg(ip)) B(c, kRegB[ip->modrm & 7]) = u8(v);
    else c.wr8(ea(c, ip), u8(v));
  }
  static void rm16_put(Cpu& c, const Cell* ip, u32 v) {
    if (is_reg(ip)) W(c, kRegW[ip->modrm & 7]) = u16(v);
    else c.wr16(ea(c, ip), u16(v));
  }

  // --- arithmetic --------------------------------------------------------------------------
  enum class Alu : u8 { Add, Or, Adc, Sbb, And, Sub, Xor, Cmp };

  template <bool Word>
  static u32 add(Cpu& c, u32 dst, u32 src, bool with_carry) {
    constexpr u32 msb = Word ? 0x8000 : 0x80, cbit = Word ? 0x10000 : 0x100, mask = Word ? 0xFFFF : 0xFF;
    const u32 res = dst + src + (with_carry && CF(c) ? 1 : 0);
    c.carry_ = res & cbit;
    c.over_ = (res ^ src) & (res ^ dst) & msb;
    set_af(c, res, src, dst);
    if (Word) szp16(c, res); else szp8(c, res);
    return res & mask;
  }
  template <bool Word>
  static u32 sub(Cpu& c, u32 dst, u32 src, bool with_borrow) {
    constexpr u32 msb = Word ? 0x8000 : 0x80, cbit = Word ? 0x10000 : 0x100, mask = Word ? 0xFFFF : 0xFF;
    if (with_borrow) {
      const u32 cf = CF(c) ? 1 : 0;
      const u32 res = dst - src - cf;
      c.carry_ = dst < src + cf;
      c.over_ = (dst ^ src) & (dst ^ res) & msb;
      set_af(c, res, src, dst);
      if (Word) szp16(c, res); else szp8(c, res);
      return res & mask;
    }
    const u32 res = dst - src;
    c.carry_ = res & cbit;
    c.over_ = (dst ^ src) & (dst ^ res) & msb;
    set_af(c, res, src, dst);
    if (Word) szp16(c, res); else szp8(c, res);
    return res & mask;
  }
  template <bool Word>
  static u32 logic(Cpu& c, u32 res) {
    c.carry_ = c.over_ = c.aux_ = 0;
    if (Word) szp16(c, res); else szp8(c, res);
    return res & (Word ? 0xFFFF : 0xFF);
  }
  // Returns the result; Cmp leaves the destination unchanged (result unused).
  template <Alu K, bool Word>
  static u32 alu(Cpu& c, u32 dst, u32 src) {
    if constexpr (K == Alu::Add) return add<Word>(c, dst, src, false);
    else if constexpr (K == Alu::Adc) return add<Word>(c, dst, src, true);
    else if constexpr (K == Alu::Sub || K == Alu::Cmp) return sub<Word>(c, dst, src, false);
    else if constexpr (K == Alu::Sbb) return sub<Word>(c, dst, src, true);
    else if constexpr (K == Alu::Or) return logic<Word>(c, dst | src);
    else if constexpr (K == Alu::And) return logic<Word>(c, dst & src);
    else return logic<Word>(c, dst ^ src);
  }

  static void inc16(Cpu& c, u16& r) {
    const u32 tmp = r, tmp1 = tmp + 1;
    c.over_ = tmp == 0x7FFF;
    set_af(c, tmp1, tmp, 1);
    szp16(c, tmp1);
    r = u16(tmp1);
  }
  static void dec16(Cpu& c, u16& r) {
    const u32 tmp = r, tmp1 = tmp - 1;
    c.over_ = tmp == 0x8000;
    set_af(c, tmp1, tmp, 1);
    szp16(c, tmp1);
    r = u16(tmp1);
  }

  // --- prologue / epilogue ------------------------------------------------------------------
#define BEGIN                                            \
  c.cur_ip_ = ip;                                        \
  c.iram_prefix_ = (ip->x & kCellIram) != 0
#define NEXT EMU_END(c, ip + ip->len, kStatesPerInstruction)
#define JUMP_TO(pc) EMU_END(c, c.cell_at(pc), kStatesPerInstruction)
#define H(name) static const Cell* name(Cpu& c, const Cell* ip)

  static u16 ip_next(const Cpu& c, const Cell* ip) { return u16(c.ip_of(ip) + ip->len); }
  // Take a software interrupt / trap after this instruction.
  static const Cell* trap(Cpu& c, const Cell* ip, u8 vector) {
    c.ip_ = ip_next(c, ip);
    c.enter_interrupt(vector);
    c.reeval_irq();
    return c.cell_at(c.pc());
  }

  // --- ALU family ---------------------------------------------------------------------------
  template <Alu K> H(h_alu_br8) {  // op r/m8, reg8
    BEGIN;
    u32 a = 0;
    const u32 dst = rm8_read(c, ip, a);
    const u32 res = alu<K, false>(c, dst, reg_b(c, ip));
    if constexpr (K != Alu::Cmp) rm8_write(c, ip, a, res);
    NEXT;
  }
  template <Alu K> H(h_alu_wr16) {  // op r/m16, reg16
    BEGIN;
    u32 a = 0;
    const u32 dst = rm16_read(c, ip, a);
    const u32 res = alu<K, true>(c, dst, reg_w(c, ip));
    if constexpr (K != Alu::Cmp) rm16_write(c, ip, a, res);
    NEXT;
  }
  template <Alu K> H(h_alu_r8b) {  // op reg8, r/m8
    BEGIN;
    u32 a = 0;
    const u32 src = rm8_read(c, ip, a);
    const u32 res = alu<K, false>(c, reg_b(c, ip), src);
    if constexpr (K != Alu::Cmp) reg_b(c, ip) = u8(res);
    NEXT;
  }
  template <Alu K> H(h_alu_r16w) {  // op reg16, r/m16
    BEGIN;
    u32 a = 0;
    const u32 src = rm16_read(c, ip, a);
    const u32 res = alu<K, true>(c, reg_w(c, ip), src);
    if constexpr (K != Alu::Cmp) reg_w(c, ip) = u16(res);
    NEXT;
  }
  template <Alu K> H(h_alu_ald8) {
    BEGIN;
    const u32 res = alu<K, false>(c, B(c, kAL), ip->imm);
    if constexpr (K != Alu::Cmp) B(c, kAL) = u8(res);
    NEXT;
  }
  template <Alu K> H(h_alu_axd16) {
    BEGIN;
    const u32 res = alu<K, true>(c, W(c, kAW), ip->imm);
    if constexpr (K != Alu::Cmp) W(c, kAW) = u16(res);
    NEXT;
  }
  // 80 / 82: op r/m8, imm8;  81: op r/m16, imm16;  83: op r/m16, sign-extended imm8
  template <Alu K> H(h_grp8) {
    BEGIN;
    u32 a = 0;
    const u32 dst = rm8_read(c, ip, a);
    const u32 res = alu<K, false>(c, dst, u8(ip->imm));
    if constexpr (K != Alu::Cmp) rm8_write(c, ip, a, res);
    NEXT;
  }
  template <Alu K, bool SignExt> H(h_grp16) {
    BEGIN;
    u32 a = 0;
    const u32 dst = rm16_read(c, ip, a);
    const u32 src = SignExt ? u16(s16(s8(ip->imm))) : ip->imm;
    const u32 res = alu<K, true>(c, dst, src);
    if constexpr (K != Alu::Cmp) rm16_write(c, ip, a, res);
    NEXT;
  }

  // --- stack, registers ----------------------------------------------------------------------
  template <u8 R> H(h_push_w) { BEGIN; c.push16(W(c, R)); NEXT; }
  template <u8 R> H(h_pop_w) { BEGIN; W(c, R) = c.pop16(); NEXT; }
  H(h_pop_ss) { BEGIN; W(c, kSS) = c.pop16(); c.hold_off(); NEXT; }
  template <u8 R> H(h_inc_w) { BEGIN; inc16(c, W(c, R)); NEXT; }
  template <u8 R> H(h_dec_w) { BEGIN; dec16(c, W(c, R)); NEXT; }
  template <u8 R> H(h_xchg_aw) { BEGIN; const u16 t = W(c, R); W(c, R) = W(c, kAW); W(c, kAW) = t; NEXT; }
  template <u8 R> H(h_mov_b_imm) { BEGIN; B(c, R) = u8(ip->imm); NEXT; }
  template <u8 R> H(h_mov_w_imm) { BEGIN; W(c, R) = ip->imm; NEXT; }
  H(h_pusha) {
    BEGIN;
    const u16 sp = W(c, kSP);
    c.push16(W(c, kAW)); c.push16(W(c, kCW)); c.push16(W(c, kDW)); c.push16(W(c, kBW));
    c.push16(sp); c.push16(W(c, kBP)); c.push16(W(c, kIX)); c.push16(W(c, kIY));
    NEXT;
  }
  H(h_popa) {
    BEGIN;
    W(c, kIY) = c.pop16(); W(c, kIX) = c.pop16(); W(c, kBP) = c.pop16(); (void)c.pop16();
    W(c, kBW) = c.pop16(); W(c, kDW) = c.pop16(); W(c, kCW) = c.pop16(); W(c, kAW) = c.pop16();
    NEXT;
  }
  H(h_push_imm) { BEGIN; c.push16(ip->imm); NEXT; }
  H(h_push_imm8) { BEGIN; c.push16(u16(s16(s8(ip->imm)))); NEXT; }
  H(h_pop_rm) { BEGIN; const u16 t = c.pop16(); rm16_put(c, ip, t); NEXT; }
  H(h_pushf) { BEGIN; c.push16(c.psw()); NEXT; }
  H(h_popf) { BEGIN; c.set_psw(c.pop16()); c.reeval_irq(); NEXT; }
  H(h_sahf) { BEGIN; c.set_psw(u16((c.psw() & 0xFF00) | (B(c, kAH) & 0xD5))); NEXT; }
  H(h_lahf) { BEGIN; B(c, kAH) = u8(c.psw()); NEXT; }
  H(h_nop) { BEGIN; NEXT; }
  H(h_cbw) { BEGIN; B(c, kAH) = (B(c, kAL) & 0x80) ? 0xFF : 0; NEXT; }
  H(h_cwd) { BEGIN; W(c, kDW) = (B(c, kAH) & 0x80) ? 0xFFFF : 0; NEXT; }
  H(h_clc) { BEGIN; c.carry_ = 0; NEXT; }
  H(h_stc) { BEGIN; c.carry_ = 1; NEXT; }
  H(h_cmc) { BEGIN; c.carry_ = !CF(c); NEXT; }
  H(h_cld) { BEGIN; c.df_ = 0; NEXT; }
  H(h_std) { BEGIN; c.df_ = 1; NEXT; }
  H(h_di) { BEGIN; c.if_ = 0; c.reeval_irq(); NEXT; }
  H(h_ei) { BEGIN; c.if_ = 1; c.reeval_irq(); NEXT; }
  H(h_lock) { BEGIN; c.hold_off(); NEXT; }
  H(h_wait) { BEGIN; NEXT; }  // POLL pin never asserted
  H(h_hlt) {
    BEGIN;
    c.halted_ = true;
    c.raise(Cpu::kPendHalt);
    NEXT;
  }
  H(h_invalid) { BEGIN; NEXT; }  // logged by the old core only; executes as nothing

  // --- moves -----------------------------------------------------------------------------------
  H(h_mov_br8) { BEGIN; rm8_put(c, ip, reg_b(c, ip)); NEXT; }
  H(h_mov_wr16) { BEGIN; rm16_put(c, ip, reg_w(c, ip)); NEXT; }
  H(h_mov_r8b) { BEGIN; u32 a = 0; reg_b(c, ip) = u8(rm8_read(c, ip, a)); NEXT; }
  H(h_mov_r16w) { BEGIN; u32 a = 0; reg_w(c, ip) = u16(rm16_read(c, ip, a)); NEXT; }
  static u8 sreg_of(u8 modrm) {
    switch (modrm & 0x38) { case 0x00: return kDS1; case 0x08: return kPS; case 0x10: return kSS; case 0x18: return kDS0; default: return kNoSeg; }
  }
  H(h_mov_wsreg) {
    BEGIN;
    const u8 s = sreg_of(ip->modrm);
    if (s != kNoSeg) rm16_put(c, ip, W(c, s));
    NEXT;
  }
  H(h_mov_sregw) {
    BEGIN;
    u32 a = 0;
    const u16 v = u16(rm16_read(c, ip, a));
    const u8 s = sreg_of(ip->modrm);
    if (s != kNoSeg) W(c, s) = v;
    c.hold_off();
    NEXT;
  }
  H(h_lea) {
    BEGIN;
    if (!is_reg(ip)) { u16 eo; (void)ea(c, ip, &eo); reg_w(c, ip) = eo; }
    NEXT;
  }
  template <u8 S> H(h_lxs) {  // LES / LDS
    BEGIN;
    u32 a = 0;
    const u16 v = u16(rm16_read(c, ip, a));
    reg_w(c, ip) = v;
    W(c, S) = next_word(c, a);
    NEXT;
  }
  H(h_mov_bd8) { BEGIN; rm8_put(c, ip, ip->imm); NEXT; }
  H(h_mov_wd16) { BEGIN; rm16_put(c, ip, ip->imm); NEXT; }
  H(h_mov_aldisp) { BEGIN; B(c, kAL) = c.rd8(base(c, ip, kDS0) + ip->imm); NEXT; }
  H(h_mov_axdisp) { BEGIN; W(c, kAW) = c.rd16(base(c, ip, kDS0) + ip->imm); NEXT; }
  H(h_mov_dispal) { BEGIN; c.wr8(base(c, ip, kDS0) + ip->imm, B(c, kAL)); NEXT; }
  H(h_mov_dispax) { BEGIN; c.wr16(base(c, ip, kDS0) + ip->imm, W(c, kAW)); NEXT; }
  H(h_xchg_br8) {
    BEGIN;
    u32 a = 0;
    const u32 dst = rm8_read(c, ip, a);
    const u8 src = reg_b(c, ip);
    reg_b(c, ip) = u8(dst);
    rm8_write(c, ip, a, src);
    NEXT;
  }
  H(h_xchg_wr16) {
    BEGIN;
    u32 a = 0;
    const u32 dst = rm16_read(c, ip, a);
    const u16 src = reg_w(c, ip);
    reg_w(c, ip) = u16(dst);
    rm16_write(c, ip, a, src);
    NEXT;
  }
  H(h_test_br8) { BEGIN; u32 a = 0; logic<false>(c, rm8_read(c, ip, a) & reg_b(c, ip)); NEXT; }
  H(h_test_wr16) { BEGIN; u32 a = 0; logic<true>(c, rm16_read(c, ip, a) & reg_w(c, ip)); NEXT; }
  H(h_test_ald8) { BEGIN; logic<false>(c, B(c, kAL) & ip->imm); NEXT; }
  H(h_test_axd16) { BEGIN; logic<true>(c, W(c, kAW) & ip->imm); NEXT; }
  H(h_xlat) { BEGIN; B(c, kAL) = c.rd8(base(c, ip, kDS0) + ((W(c, kBW) + B(c, kAL)) & 0xFFFF)); NEXT; }
  H(h_in_al) { BEGIN; B(c, kAL) = 0; NEXT; }   // the I/O port space is not implemented
  H(h_in_aw) { BEGIN; W(c, kAW) = 0; NEXT; }
  H(h_out) { BEGIN; NEXT; }
  H(h_fpo) { BEGIN; u32 a = 0; (void)rm8_read(c, ip, a); NEXT; }  // FPO1: operand fetched, no coprocessor

  // --- decimal ------------------------------------------------------------------------------
  static void adj4(Cpu& c, int p1, int p2) {
    if (AF(c) || (B(c, kAL) & 0x0F) > 9) {
      const u16 tmp = u16(int(B(c, kAL)) + p1);
      B(c, kAL) = u8(tmp);
      c.aux_ = 1;
      c.carry_ |= tmp & 0x100;
    }
    if (CF(c) || B(c, kAL) > 0x9F) {
      B(c, kAL) = u8(int(B(c, kAL)) + p2);
      c.carry_ = 1;
    }
    szp8(c, B(c, kAL));
  }
  H(h_daa) { BEGIN; adj4(c, 6, 0x60); NEXT; }
  H(h_das) { BEGIN; adj4(c, -6, -0x60); NEXT; }
  // The AH adjustment is evaluated after AL has been adjusted (inherited quirk).
  H(h_aaa) {
    BEGIN;
    if (AF(c) || (B(c, kAL) & 0x0F) > 9) {
      B(c, kAL) = u8(B(c, kAL) + 6);
      B(c, kAH) = u8(B(c, kAH) + (B(c, kAL) > 0xF9 ? 2 : 1));
      c.aux_ = 1;
      c.carry_ = 1;
    } else {
      c.aux_ = 0;
      c.carry_ = 0;
    }
    B(c, kAL) &= 0x0F;
    NEXT;
  }
  H(h_aas) {
    BEGIN;
    if (AF(c) || (B(c, kAL) & 0x0F) > 9) {
      B(c, kAL) = u8(B(c, kAL) - 6);
      B(c, kAH) = u8(B(c, kAH) + (B(c, kAL) < 6 ? -2 : -1));
      c.aux_ = 1;
      c.carry_ = 1;
    } else {
      c.aux_ = 0;
      c.carry_ = 0;
    }
    B(c, kAL) &= 0x0F;
    NEXT;
  }
  H(h_aam) {
    BEGIN;
    const u8 divisor = u8(ip->imm);
    if (divisor == 0) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
    B(c, kAH) = u8(B(c, kAL) / divisor);
    B(c, kAL) = u8(B(c, kAL) % divisor);
    szp8(c, B(c, kAL));
    NEXT;
  }
  H(h_aad) {
    BEGIN;
    B(c, kAL) = u8(B(c, kAH) * u8(ip->imm) + B(c, kAL));
    B(c, kAH) = 0;
    szp8(c, B(c, kAL));
    NEXT;
  }

  // --- multiply -------------------------------------------------------------------------------
  template <bool Imm8> H(h_imul) {
    BEGIN;
    u32 a = 0;
    const u32 src = rm16_read(c, ip, a);
    const u32 m = Imm8 ? u16(s16(s8(ip->imm))) : ip->imm;
    const u32 dst = u32(s32(s16(src)) * s32(s16(m)));
    c.carry_ = c.over_ = (s32(dst) >> 15) != 0 && (s32(dst) >> 15) != -1;
    reg_w(c, ip) = u16(dst);
    NEXT;
  }

  // --- jumps, calls ----------------------------------------------------------------------------
  enum class Cond : u8 { O, NO, C, NC, Z, NZ, CE, NCE, S, NS, P, NP, L, NL, LE, NLE };
  template <Cond K> static bool cond(const Cpu& c) {
    switch (K) {
      case Cond::O: return OF(c);
      case Cond::NO: return !OF(c);
      case Cond::C: return CF(c);
      case Cond::NC: return !CF(c);
      case Cond::Z: return ZF(c);
      case Cond::NZ: return !ZF(c);
      case Cond::CE: return CF(c) || ZF(c);
      case Cond::NCE: return !(CF(c) || ZF(c));
      case Cond::S: return SF(c);
      case Cond::NS: return !SF(c);
      case Cond::P: return PF(c);
      case Cond::NP: return !PF(c);
      case Cond::L: return SF(c) != OF(c);
      case Cond::NL: return SF(c) == OF(c);
      case Cond::LE: return ZF(c) || (SF(c) != OF(c));
      default: return (SF(c) == OF(c)) && !ZF(c);
    }
  }
  static u32 linear(const Cpu& c, u16 ip) { return ((u32(c.sreg(kPS)) << 4) + ip) & kAddrMask; }
  template <Cond K> H(h_jcc) {
    BEGIN;
    if (cond<K>(c)) JUMP_TO(linear(c, u16(ip_next(c, ip) + s8(ip->imm))));
    NEXT;
  }
  H(h_jmp_d8) { BEGIN; JUMP_TO(linear(c, u16(ip_next(c, ip) + s8(ip->imm)))); }
  H(h_jmp_d16) { BEGIN; JUMP_TO(linear(c, u16(ip_next(c, ip) + s16(ip->imm)))); }
  H(h_jmp_far) { BEGIN; W(c, kPS) = ip->disp; JUMP_TO(linear(c, ip->imm)); }
  H(h_call_d16) {
    BEGIN;
    const u16 next = ip_next(c, ip);
    c.push16(next);
    JUMP_TO(linear(c, u16(next + s16(ip->imm))));
  }
  H(h_call_far) {
    BEGIN;
    c.push16(W(c, kPS));
    c.push16(ip_next(c, ip));
    W(c, kPS) = ip->disp;
    JUMP_TO(linear(c, ip->imm));
  }
  H(h_ret) { BEGIN; const u16 t = c.pop16(); JUMP_TO(linear(c, t)); }
  H(h_ret_d16) { BEGIN; const u16 t = c.pop16(); W(c, kSP) = u16(W(c, kSP) + ip->imm); JUMP_TO(linear(c, t)); }
  H(h_retf) { BEGIN; const u16 t = c.pop16(); W(c, kPS) = c.pop16(); JUMP_TO(linear(c, t)); }
  H(h_retf_d16) {
    BEGIN;
    const u16 t = c.pop16();
    W(c, kPS) = c.pop16();
    W(c, kSP) = u16(W(c, kSP) + ip->imm);
    JUMP_TO(linear(c, t));
  }
  H(h_iret) {
    BEGIN;
    const u16 t = c.pop16();
    W(c, kPS) = c.pop16();
    c.set_psw(c.pop16());
    c.reeval_irq();
    JUMP_TO(linear(c, t));
  }
  H(h_int3) { BEGIN; EMU_END(c, trap(c, ip, kVecBrk3), kStatesPerInstruction); }
  H(h_int) { BEGIN; EMU_END(c, trap(c, ip, u8(ip->imm)), kStatesPerInstruction); }
  H(h_into) {
    BEGIN;
    if (OF(c)) EMU_END(c, trap(c, ip, kVecBrkV), kStatesPerInstruction);
    NEXT;
  }
  template <int K> H(h_loop) {  // 0 LOOPNE, 1 LOOPE, 2 LOOP, 3 JCXZ
    BEGIN;
    bool taken;
    if constexpr (K == 3) taken = W(c, kCW) == 0;
    else {
      W(c, kCW) = u16(W(c, kCW) - 1);
      if constexpr (K == 0) taken = !ZF(c) && W(c, kCW) != 0;
      else if constexpr (K == 1) taken = ZF(c) && W(c, kCW) != 0;
      else taken = W(c, kCW) != 0;
    }
    if (taken) JUMP_TO(linear(c, u16(ip_next(c, ip) + s8(ip->imm))));
    NEXT;
  }
  H(h_chkind) {
    BEGIN;
    u32 a = 0;
    const u32 low = rm16_read(c, ip, a);
    const u32 high = next_word(c, a);
    const u16 v = reg_w(c, ip);
    if (s16(v) < s16(low) || s16(v) > s16(high)) EMU_END(c, trap(c, ip, kVecChkind), kStatesPerInstruction);
    NEXT;
  }
  H(h_enter) {
    BEGIN;
    const u16 nb = ip->imm;
    const unsigned level = ip->modrm & 0x1F;
    c.push16(W(c, kBP));
    const u16 frame = W(c, kSP);
    for (unsigned i = 1; i < level; ++i) {
      W(c, kBP) = u16(W(c, kBP) - 2);
      c.push16(c.rd16(base(c, ip, kSS) + W(c, kBP)));
    }
    if (level) c.push16(frame);
    W(c, kBP) = frame;
    W(c, kSP) = u16(W(c, kSP) - nb);
    NEXT;
  }
  H(h_leave) { BEGIN; W(c, kSP) = W(c, kBP); W(c, kBP) = c.pop16(); NEXT; }

  // --- shifts and rotates ---------------------------------------------------------------------
  // The count is unmasked (0-255); shifts clamp it so the host shift stays defined.
  static unsigned clamp_count(unsigned n) { return n > 31 ? 31 : n; }
  template <bool Word> static void rol(Cpu& c, u32& dst) {
    c.carry_ = dst & (Word ? 0x8000 : 0x80);
    dst = (dst << 1) + (CF(c) ? 1 : 0);
  }
  template <bool Word> static void ror(Cpu& c, u32& dst) {
    c.carry_ = dst & 1;
    dst = (dst >> 1) + ((CF(c) ? 1u : 0u) << (Word ? 15 : 7));
  }
  template <bool Word> static void rolc(Cpu& c, u32& dst) {
    dst = (dst << 1) + (CF(c) ? 1 : 0);
    c.carry_ = dst & (Word ? 0x10000 : 0x100);
  }
  template <bool Word> static void rorc(Cpu& c, u32& dst) {
    dst = ((CF(c) ? 1u : 0u) << (Word ? 16 : 8)) + dst;
    c.carry_ = dst & 1;
    dst >>= 1;
  }
  template <bool Word> static void shl(Cpu& c, u32& dst, unsigned n) {
    dst <<= clamp_count(n);
    c.carry_ = dst & (Word ? 0x10000 : 0x100);
    if (Word) szp16(c, dst); else szp8(c, dst);
  }
  template <bool Word> static void shr(Cpu& c, u32& dst, unsigned n) {
    const unsigned sc = clamp_count(n);
    dst >>= (sc == 0 ? 0 : sc - 1);
    c.carry_ = dst & 1;
    if (sc) dst >>= 1;
    if (Word) szp16(c, dst); else szp8(c, dst);
  }
  template <bool Word> static void shla(Cpu& c, u32& dst, unsigned n) {
    dst = (dst & (Word ? 0xFFFF : 0xFF)) << clamp_count(n);
    c.carry_ = dst & (Word ? 0x10000 : 0x100);
    if (Word) szp16(c, dst); else szp8(c, dst);
  }
  template <bool Word> static void shra(Cpu& c, u32& dst, unsigned n) {
    const unsigned sc = clamp_count(n);
    const s32 sv = Word ? s32(s16(dst)) : s32(s8(dst));
    dst = u32(sv >> (sc == 0 ? 0 : sc - 1));
    c.carry_ = dst & 1;
    if (sc) dst = Word ? u32(s32(s16(u16(dst))) >> 1) : u32(s32(s8(u8(dst))) >> 1);
    if (Word) szp16(c, dst); else szp8(c, dst);
  }
  template <bool Word> static u32 rm_read(Cpu& c, const Cell* ip, u32& a) { return Word ? rm16_read(c, ip, a) : rm8_read(c, ip, a); }
  template <bool Word> static void rm_write(Cpu& c, const Cell* ip, u32 a, u32 v) { if (Word) rm16_write(c, ip, a, v); else rm8_write(c, ip, a, v); }

  // C0 / C1 (count = imm8), D2 / D3 (count = CL): a multi-bit rotate or shift.
  template <unsigned Sub, bool Word, bool CountInCl> H(h_shift_n) {
    BEGIN;
    u32 a = 0;
    u32 dst = rm_read<Word>(c, ip, a);
    unsigned n = CountInCl ? B(c, kCL) : u8(ip->imm);
    if (n) {
      switch (Sub) {
        case 0: do { rol<Word>(c, dst); } while (--n); rm_write<Word>(c, ip, a, dst); break;
        case 1: do { ror<Word>(c, dst); } while (--n); rm_write<Word>(c, ip, a, dst); break;
        case 2: do { rolc<Word>(c, dst); } while (--n); rm_write<Word>(c, ip, a, dst); break;
        case 3: do { rorc<Word>(c, dst); } while (--n); rm_write<Word>(c, ip, a, dst); break;
        case 4: shl<Word>(c, dst, n); rm_write<Word>(c, ip, a, dst); break;
        case 5: shr<Word>(c, dst, n); rm_write<Word>(c, ip, a, dst); break;
        case 6: if (!CountInCl) { shla<Word>(c, dst, n); rm_write<Word>(c, ip, a, dst); } break;  // undefined with CL
        default: shra<Word>(c, dst, n); rm_write<Word>(c, ip, a, dst); break;
      }
    }
    NEXT;
  }
  // D0 / D1: by one, with V.
  template <unsigned Sub, bool Word> H(h_shift_1) {
    BEGIN;
    u32 a = 0;
    u32 dst = rm_read<Word>(c, ip, a);
    const u32 src = dst;
    constexpr u32 msb = Word ? 0x8000 : 0x80;
    switch (Sub) {
      case 0: rol<Word>(c, dst); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 1: ror<Word>(c, dst); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 2: rolc<Word>(c, dst); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 3: rorc<Word>(c, dst); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 4: shl<Word>(c, dst, 1); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 5: shr<Word>(c, dst, 1); rm_write<Word>(c, ip, a, dst); c.over_ = (src ^ dst) & msb; break;
      case 6: break;  // undefined
      default: shra<Word>(c, dst, 1); rm_write<Word>(c, ip, a, dst); c.over_ = 0; break;
    }
    NEXT;
  }

  // --- group 3 (F6 / F7) ----------------------------------------------------------------------
  template <unsigned Sub> H(h_grp3_b) {
    BEGIN;
    u32 a = 0;
    u32 tmp = rm8_read(c, ip, a);
    switch (Sub) {
      case 0: c.carry_ = c.over_ = 0; szp8(c, tmp & u8(ip->imm)); break;  // TEST (AC unchanged in this form)
      case 1: break;                                      // undefined
      case 2: rm8_write(c, ip, a, ~tmp); break;           // NOT
      case 3:                                             // NEG
        c.carry_ = tmp != 0;
        c.over_ = tmp == 0x80;
        c.aux_ = (tmp & 0x0F) != 0;
        tmp = (~tmp) + 1;
        szp8(c, tmp);
        rm8_write(c, ip, a, tmp & 0xFF);
        break;
      case 4: {  // MULU
        const u32 r = B(c, kAL) * tmp;
        W(c, kAW) = u16(r);
        c.carry_ = c.over_ = B(c, kAH) != 0;
        break;
      }
      case 5: {  // MUL
        const s32 r = s32(s16(s8(B(c, kAL)))) * s32(s16(s8(tmp)));
        W(c, kAW) = u16(r);
        c.carry_ = c.over_ = r < -128 || r > 127;
        break;
      }
      case 6: {  // DIVU
        if (tmp == 0) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        const u32 q = W(c, kAW) / tmp, r = W(c, kAW) % tmp;
        if (q > 0xFF) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        B(c, kAL) = u8(q);
        B(c, kAH) = u8(r);
        break;
      }
      default: {  // DIV
        if (tmp == 0) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        const s32 d = s16(W(c, kAW));
        const s32 q = d / s16(s8(tmp)), r = d % s16(s8(tmp));
        if (q > 0x7F || q < -0x80) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        B(c, kAL) = u8(q);
        B(c, kAH) = u8(r);
        break;
      }
    }
    NEXT;
  }
  template <unsigned Sub> H(h_grp3_w) {
    BEGIN;
    u32 a = 0;
    u32 tmp = rm16_read(c, ip, a);
    switch (Sub) {
      case 0: c.carry_ = c.over_ = 0; szp16(c, tmp & ip->imm); break;  // TEST (AC unchanged in this form)
      case 1: break;
      case 2: rm16_write(c, ip, a, ~tmp); break;
      case 3:
        c.carry_ = tmp != 0;
        c.over_ = tmp == 0x8000;
        c.aux_ = (tmp & 0x0F) != 0;
        tmp = (~tmp) + 1;
        szp16(c, tmp);
        rm16_write(c, ip, a, tmp & 0xFFFF);
        break;
      case 4: {
        const u32 r = W(c, kAW) * tmp;
        W(c, kAW) = u16(r);
        W(c, kDW) = u16(r >> 16);
        c.carry_ = c.over_ = W(c, kDW) != 0;
        break;
      }
      case 5: {
        const s32 r = s32(s16(W(c, kAW))) * s32(s16(tmp));
        W(c, kAW) = u16(r);
        W(c, kDW) = u16(u32(r) >> 16);
        c.carry_ = c.over_ = r < -32768 || r > 32767;
        break;
      }
      case 6: {
        if (tmp == 0) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        const u32 d = (u32(W(c, kDW)) << 16) | W(c, kAW);
        const u32 q = d / tmp, r = d % tmp;
        if (q > 0xFFFF) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        W(c, kAW) = u16(q);
        W(c, kDW) = u16(r);
        break;
      }
      default: {
        if (tmp == 0) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        const s32 d = s32((u32(W(c, kDW)) << 16) + W(c, kAW));
        const s32 q = d / s16(tmp), r = d % s16(tmp);
        if (q > 0x7FFF || q < -0x8000) EMU_END(c, trap(c, ip, kVecDivide), kStatesPerInstruction);
        W(c, kAW) = u16(q);
        W(c, kDW) = u16(r);
        break;
      }
    }
    NEXT;
  }

  // --- groups 4 / 5 (FE / FF) --------------------------------------------------------------------
  template <unsigned Sub> H(h_grp4) {
    BEGIN;
    u32 a = 0;
    const u32 tmp = rm8_read(c, ip, a);
    if constexpr (Sub == 0) {
      const u32 t1 = tmp + 1;
      c.over_ = tmp == 0x7F;
      set_af(c, t1, tmp, 1);
      szp8(c, t1);
      rm8_write(c, ip, a, t1);
    } else if constexpr (Sub == 1) {
      const u32 t1 = tmp - 1;
      c.over_ = tmp == 0x80;
      set_af(c, t1, tmp, 1);
      szp8(c, t1);
      rm8_write(c, ip, a, t1);
    }
    NEXT;
  }
  template <unsigned Sub> H(h_grp5) {
    BEGIN;
    u32 a = 0;
    const u32 tmp = rm16_read(c, ip, a);
    switch (Sub) {
      case 0: {
        const u32 t1 = tmp + 1;
        c.over_ = tmp == 0x7FFF;
        set_af(c, t1, tmp, 1);
        szp16(c, t1);
        rm16_write(c, ip, a, t1);
        NEXT;
      }
      case 1: {
        const u32 t1 = tmp - 1;
        c.over_ = tmp == 0x8000;
        set_af(c, t1, tmp, 1);
        szp16(c, t1);
        rm16_write(c, ip, a, t1);
        NEXT;
      }
      case 2: c.push16(ip_next(c, ip)); JUMP_TO(linear(c, u16(tmp)));  // CALL
      case 3: {  // CALL FAR
        const u16 ret = ip_next(c, ip);  // before PS changes
        const u16 ps = W(c, kPS);
        W(c, kPS) = next_word(c, a);
        c.push16(ps);
        c.push16(ret);
        JUMP_TO(linear(c, u16(tmp)));
      }
      case 4: JUMP_TO(linear(c, u16(tmp)));  // JMP
      case 5: W(c, kPS) = next_word(c, a); JUMP_TO(linear(c, u16(tmp)));  // JMP FAR
      case 6: c.push16(u16(tmp)); NEXT;
      default: NEXT;
    }
  }

  // --- string operations ------------------------------------------------------------------------
  static u16 step_b(const Cpu& c) { return u16(c.df_ ? -1 : 1); }
  static u16 step_w(const Cpu& c) { return u16(c.df_ ? -2 : 2); }
  enum class Str : u8 { MovsB, MovsW, CmpsB, CmpsW, StosB, StosW, LodsB, LodsW, ScasB, ScasW, InsB, InsW, OutsB, OutsW };
  template <Str S> static void string_op(Cpu& c, const Cell* ip) {
    const u32 src_base = base(c, ip, kDS0), dst_base = base(c, ip, kDS1);
    switch (S) {
      case Str::MovsB: c.wr8(dst_base + W(c, kIY), c.rd8(src_base + W(c, kIX))); W(c, kIY) += step_b(c); W(c, kIX) += step_b(c); break;
      case Str::MovsW: c.wr16(dst_base + W(c, kIY), c.rd16(src_base + W(c, kIX))); W(c, kIY) += step_w(c); W(c, kIX) += step_w(c); break;
      case Str::CmpsB: { const u32 s = c.rd8(dst_base + W(c, kIY)), d = c.rd8(src_base + W(c, kIX)); sub<false>(c, d, s, false); W(c, kIY) += step_b(c); W(c, kIX) += step_b(c); break; }
      case Str::CmpsW: { const u32 s = c.rd16(dst_base + W(c, kIY)), d = c.rd16(src_base + W(c, kIX)); sub<true>(c, d, s, false); W(c, kIY) += step_w(c); W(c, kIX) += step_w(c); break; }
      case Str::StosB: c.wr8(dst_base + W(c, kIY), B(c, kAL)); W(c, kIY) += step_b(c); break;
      case Str::StosW: c.wr16(dst_base + W(c, kIY), W(c, kAW)); W(c, kIY) += step_w(c); break;
      case Str::LodsB: B(c, kAL) = c.rd8(src_base + W(c, kIX)); W(c, kIX) += step_b(c); break;
      case Str::LodsW: W(c, kAW) = c.rd16(src_base + W(c, kIX)); W(c, kIX) += step_w(c); break;
      case Str::ScasB: { const u32 s = c.rd8(dst_base + W(c, kIY)); sub<false>(c, B(c, kAL), s, false); W(c, kIY) += step_b(c); break; }
      case Str::ScasW: { const u32 s = c.rd16(dst_base + W(c, kIY)); sub<true>(c, W(c, kAW), s, false); W(c, kIY) += step_w(c); break; }
      case Str::InsB: c.wr8(dst_base + W(c, kIY), 0); W(c, kIY) += step_b(c); break;   // port space reads as zero
      case Str::InsW: c.wr16(dst_base + W(c, kIY), 0); W(c, kIY) += step_w(c); break;
      case Str::OutsB: (void)c.rd8(src_base + W(c, kIX)); W(c, kIX) += step_b(c); break;
      default: (void)c.rd16(src_base + W(c, kIX)); W(c, kIX) += step_w(c); break;
    }
  }
  static constexpr bool compares(Str s) { return s == Str::CmpsB || s == Str::CmpsW || s == Str::ScasB || s == Str::ScasW; }
  template <Str S> H(h_string) { BEGIN; string_op<S>(c, ip); NEXT; }
  // A repeated string operation runs to completion within the instruction.
  template <Str S, RepKind R> H(h_rep) {
    BEGIN;
    u16 n = W(c, kCW);
    if (n) {
      do {
        string_op<S>(c, ip);
        --n;
        if (n == 0) break;
        if constexpr (R == RepKind::RepNe) { if (compares(S) && ZF(c)) break; }
        else if constexpr (R == RepKind::RepE) { if (compares(S) && !ZF(c)) break; }
        else if constexpr (R == RepKind::RepNc) { if (CF(c)) break; }
        else { if (!CF(c)) break; }
      } while (true);
      W(c, kCW) = n;
    }
    NEXT;
  }

  // --- 0F group: bit operations, BCD strings, bank switching ---------------------------------------
  template <unsigned Sub, bool Word, bool ImmBit> H(h_bitop) {
    BEGIN;
    u32 a = 0;
    u32 tmp = rm_read<Word>(c, ip, a);
    const unsigned bit = (ImmBit ? u8(ip->imm) : B(c, kCL)) & (Word ? 0xF : 0x7);
    switch (Sub) {
      case 0: c.zero_ = (tmp & (1u << bit)) ? 1 : 0; c.carry_ = c.over_ = 0; break;  // TEST1
      case 1: tmp &= ~(1u << bit); rm_write<Word>(c, ip, a, tmp); break;                // CLR1
      case 2: tmp |= (1u << bit); rm_write<Word>(c, ip, a, tmp); break;                 // SET1
      default: tmp ^= (1u << bit); rm_write<Word>(c, ip, a, tmp); break;                // NOT1
    }
    NEXT;
  }
  template <int K> H(h_bcd_string) {  // 0 ADD4S, 1 SUB4S, 2 CMP4S
    BEGIN;
    const int count = (B(c, kCL) + 1) / 2;
    u16 di = W(c, kIY), si = W(c, kIX);
    const u32 sb = base(c, ip, kDS0), db = base(c, ip, kDS1);
    c.zero_ = c.carry_ = 0;
    for (int i = 0; i < count; ++i) {
      int result, v1;
      if constexpr (K == 0) {
        const u8 t = c.rd8(sb + si), t2 = c.rd8(db + di);
        const int a = (t >> 4) * 10 + (t & 0xF), b = (t2 >> 4) * 10 + (t2 & 0xF);
        result = a + b + int(c.carry_);
        c.carry_ = result > 99 ? 1 : 0;
        result %= 100;
        v1 = ((result / 10) << 4) | (result % 10);
        c.wr8(db + di, u8(v1));
      } else {
        const u8 t = c.rd8(db + di), t2 = c.rd8(sb + si);
        int a = (t >> 4) * 10 + (t & 0xF);
        const int b = (t2 >> 4) * 10 + (t2 & 0xF);
        if (a < b + int(c.carry_)) { a += 100; result = a - (b + int(c.carry_)); c.carry_ = 1; }
        else { result = a - (b + int(c.carry_)); c.carry_ = 0; }
        v1 = ((result / 10) << 4) | (result % 10);
        if constexpr (K == 1) c.wr8(db + di, u8(v1));
      }
      if (v1) c.zero_ = 1;
      ++si;
      ++di;
    }
    NEXT;
  }
  H(h_rol4) {
    BEGIN;
    u32 a = 0;
    u32 tmp = rm8_read(c, ip, a);
    tmp <<= 4;
    tmp |= B(c, kAL) & 0x0F;
    B(c, kAL) = u8((B(c, kAL) & 0xF0) | ((tmp >> 8) & 0x0F));
    rm8_write(c, ip, a, tmp & 0xFF);
    NEXT;
  }
  H(h_ror4) {
    BEGIN;
    u32 a = 0;
    u32 tmp = rm8_read(c, ip, a);
    const u32 tmp2 = (B(c, kAL) & 0x0F) << 4;
    B(c, kAL) = u8((B(c, kAL) & 0xF0) | (tmp & 0x0F));
    rm8_write(c, ip, a, tmp2 | (tmp >> 4));
    NEXT;
  }
  // Register-bank operand: a register form names the bank in its low bits.
  static u8 bank_operand(const Cpu& c, const Cell* ip) {
    if (!is_reg(ip)) return 0;
    return u8(c.wreg(kRegW[ip->modrm & 7]) & (c.variant_ == Variant::V25 ? 0x7 : 0xF));
  }
  static u16 bank_mask(const Cpu& c) { return c.variant_ == Variant::V25 ? 0x7000 : 0xF000; }
  H(h_brkcs) {
    BEGIN;
    c.ip_ = ip_next(c, ip);
    c.bank_switch(bank_operand(c, ip));
    c.reeval_irq();
    JUMP_TO(c.pc());
  }
  H(h_retrbi) {
    BEGIN;
    const u8 bank = u8((W(c, kPswSave) & bank_mask(c)) >> 12);
    const u16 target = W(c, kPcSave);
    c.set_psw(W(c, kPswSave));
    c.set_rb(bank);
    c.reeval_irq();
    JUMP_TO(linear(c, target));
  }
  H(h_fint) {
    BEGIN;
    if (c.sfr_) c.sfr_->fint();
    c.hold_off();
    c.reeval_irq();
    NEXT;
  }
  H(h_tsksw) {
    BEGIN;
    const u8 bank = bank_operand(c, ip);
    W(c, kPswSave) = c.psw();
    W(c, kPcSave) = ip_next(c, ip);
    c.set_rb(bank);
    const u16 target = W(c, kPcSave);
    c.set_psw(W(c, kPswSave));
    c.reeval_irq();
    JUMP_TO(linear(c, target));
  }
  H(h_movspa) {
    BEGIN;
    const unsigned bank = (W(c, kPswSave) & bank_mask(c)) >> 8;
    W(c, kSS) = c.iram_.w[(bank + kSS) & 0xFF];
    W(c, kSP) = c.iram_.w[(bank + kSP) & 0xFF];
    NEXT;
  }
  H(h_movspb) {
    BEGIN;
    const unsigned bank = unsigned(bank_operand(c, ip)) << 4;
    c.iram_.w[(bank + kSS) & 0xFF] = W(c, kSS);
    c.iram_.w[(bank + kSP) & 0xFF] = W(c, kSP);
    NEXT;
  }
  H(h_setalc) { BEGIN; B(c, kAL) = CF(c) ? 0xFF : 0x00; NEXT; }  // V25 D6
  H(h_brk_imm) { BEGIN; EMU_END(c, trap(c, ip, u8(ip->imm)), kStatesPerInstruction); }  // V25 BRKN / BRKS

  // ---------------------------------------------------------------------------
  // Handler selection

  template <Alu K> static Handler alu_form(u8 form) {
    switch (form) {
      case 0: return &h_alu_br8<K>;
      case 1: return &h_alu_wr16<K>;
      case 2: return &h_alu_r8b<K>;
      case 3: return &h_alu_r16w<K>;
      case 4: return &h_alu_ald8<K>;
      default: return &h_alu_axd16<K>;
    }
  }
  static Handler alu_kind(u8 kind, u8 form) {
    switch (kind) {
      case 0: return alu_form<Alu::Add>(form);
      case 1: return alu_form<Alu::Or>(form);
      case 2: return alu_form<Alu::Adc>(form);
      case 3: return alu_form<Alu::Sbb>(form);
      case 4: return alu_form<Alu::And>(form);
      case 5: return alu_form<Alu::Sub>(form);
      case 6: return alu_form<Alu::Xor>(form);
      default: return alu_form<Alu::Cmp>(form);
    }
  }
  template <bool Word, bool SignExt> static Handler grp_alu(u8 kind) {
    if constexpr (!Word) {
      switch (kind) {
        case 0: return &h_grp8<Alu::Add>; case 1: return &h_grp8<Alu::Or>; case 2: return &h_grp8<Alu::Adc>;
        case 3: return &h_grp8<Alu::Sbb>; case 4: return &h_grp8<Alu::And>; case 5: return &h_grp8<Alu::Sub>;
        case 6: return &h_grp8<Alu::Xor>; default: return &h_grp8<Alu::Cmp>;
      }
    } else {
      switch (kind) {
        case 0: return &h_grp16<Alu::Add, SignExt>; case 1: return &h_grp16<Alu::Or, SignExt>; case 2: return &h_grp16<Alu::Adc, SignExt>;
        case 3: return &h_grp16<Alu::Sbb, SignExt>; case 4: return &h_grp16<Alu::And, SignExt>; case 5: return &h_grp16<Alu::Sub, SignExt>;
        case 6: return &h_grp16<Alu::Xor, SignExt>; default: return &h_grp16<Alu::Cmp, SignExt>;
      }
    }
  }
  template <bool Word, bool Cl> static Handler shift_n(u8 sub) {
    switch (sub) {
      case 0: return &h_shift_n<0, Word, Cl>; case 1: return &h_shift_n<1, Word, Cl>; case 2: return &h_shift_n<2, Word, Cl>;
      case 3: return &h_shift_n<3, Word, Cl>; case 4: return &h_shift_n<4, Word, Cl>; case 5: return &h_shift_n<5, Word, Cl>;
      case 6: return &h_shift_n<6, Word, Cl>; default: return &h_shift_n<7, Word, Cl>;
    }
  }
  template <bool Word> static Handler shift_1(u8 sub) {
    switch (sub) {
      case 0: return &h_shift_1<0, Word>; case 1: return &h_shift_1<1, Word>; case 2: return &h_shift_1<2, Word>;
      case 3: return &h_shift_1<3, Word>; case 4: return &h_shift_1<4, Word>; case 5: return &h_shift_1<5, Word>;
      case 6: return &h_shift_1<6, Word>; default: return &h_shift_1<7, Word>;
    }
  }
  template <bool Word> static Handler grp3(u8 sub) {
    if constexpr (!Word) {
      switch (sub) {
        case 0: return &h_grp3_b<0>; case 1: return &h_grp3_b<1>; case 2: return &h_grp3_b<2>; case 3: return &h_grp3_b<3>;
        case 4: return &h_grp3_b<4>; case 5: return &h_grp3_b<5>; case 6: return &h_grp3_b<6>; default: return &h_grp3_b<7>;
      }
    } else {
      switch (sub) {
        case 0: return &h_grp3_w<0>; case 1: return &h_grp3_w<1>; case 2: return &h_grp3_w<2>; case 3: return &h_grp3_w<3>;
        case 4: return &h_grp3_w<4>; case 5: return &h_grp3_w<5>; case 6: return &h_grp3_w<6>; default: return &h_grp3_w<7>;
      }
    }
  }
  template <Str S> static Handler string_rep(RepKind r) {
    switch (r) {
      case RepKind::RepNe: return &h_rep<S, RepKind::RepNe>;
      case RepKind::RepE: return &h_rep<S, RepKind::RepE>;
      case RepKind::RepNc: return &h_rep<S, RepKind::RepNc>;
      case RepKind::RepC: return &h_rep<S, RepKind::RepC>;
      default: return &h_string<S>;
    }
  }
  static Handler string(u8 op, RepKind r) {
    switch (op) {
      case 0x6C: return string_rep<Str::InsB>(r);
      case 0x6D: return string_rep<Str::InsW>(r);
      case 0x6E: return string_rep<Str::OutsB>(r);
      case 0x6F: return string_rep<Str::OutsW>(r);
      case 0xA4: return string_rep<Str::MovsB>(r);
      case 0xA5: return string_rep<Str::MovsW>(r);
      case 0xA6: return string_rep<Str::CmpsB>(r);
      case 0xA7: return string_rep<Str::CmpsW>(r);
      case 0xAA: return string_rep<Str::StosB>(r);
      case 0xAB: return string_rep<Str::StosW>(r);
      case 0xAC: return string_rep<Str::LodsB>(r);
      case 0xAD: return string_rep<Str::LodsW>(r);
      case 0xAE: return string_rep<Str::ScasB>(r);
      default: return string_rep<Str::ScasW>(r);
    }
  }
  template <bool Word, bool Imm> static Handler bitop(u8 sub) {
    switch (sub) {
      case 0: return &h_bitop<0, Word, Imm>; case 1: return &h_bitop<1, Word, Imm>; case 2: return &h_bitop<2, Word, Imm>;
      default: return &h_bitop<3, Word, Imm>;
    }
  }
  static Handler secondary(const DecodedInsn& d) {
    const u8 s = d.sub;
    if (s >= 0x10 && s <= 0x17) return (s & 1) ? bitop<true, false>(u8((s - 0x10) >> 1)) : bitop<false, false>(u8((s - 0x10) >> 1));
    if (s >= 0x18 && s <= 0x1F) return (s & 1) ? bitop<true, true>(u8((s - 0x18) >> 1)) : bitop<false, true>(u8((s - 0x18) >> 1));
    switch (s) {
      case 0x20: return &h_bcd_string<0>;
      case 0x22: return &h_bcd_string<1>;
      case 0x26: return &h_bcd_string<2>;
      case 0x25: return &h_movspa;
      case 0x28: return &h_rol4;
      case 0x2A: return &h_ror4;
      case 0x2D: return &h_brkcs;
      case 0x91: return &h_retrbi;
      case 0x92: return &h_fint;
      case 0x94: return &h_tsksw;
      case 0x95: return &h_movspb;
      default: return &h_invalid;  // bitfield INS / EXT, DS2 / DS3 forms, queue and STOP: unimplemented
    }
  }
  template <u8 R> static Handler reg_op(u8 group) {
    switch (group) {
      case 0: return &h_inc_w<R>;
      case 1: return &h_dec_w<R>;
      case 2: return &h_push_w<R>;
      case 3: return &h_pop_w<R>;
      case 4: return &h_xchg_aw<R>;
      default: return &h_mov_w_imm<R>;
    }
  }
  static Handler reg_op(u8 group, u8 r) {
    switch (r) {
      case 0: return reg_op<kAW>(group); case 1: return reg_op<kCW>(group); case 2: return reg_op<kDW>(group); case 3: return reg_op<kBW>(group);
      case 4: return reg_op<kSP>(group); case 5: return reg_op<kBP>(group); case 6: return reg_op<kIX>(group); default: return reg_op<kIY>(group);
    }
  }
  static Handler mov_b_imm(u8 r) {
    switch (r) {
      case 0: return &h_mov_b_imm<kAL>; case 1: return &h_mov_b_imm<kCL>; case 2: return &h_mov_b_imm<kDL>; case 3: return &h_mov_b_imm<kBL>;
      case 4: return &h_mov_b_imm<kAH>; case 5: return &h_mov_b_imm<kCH>; case 6: return &h_mov_b_imm<kDH>; default: return &h_mov_b_imm<kBH>;
    }
  }
  static Handler jcc(u8 k) {
    switch (k) {
      case 0: return &h_jcc<Cond::O>; case 1: return &h_jcc<Cond::NO>; case 2: return &h_jcc<Cond::C>; case 3: return &h_jcc<Cond::NC>;
      case 4: return &h_jcc<Cond::Z>; case 5: return &h_jcc<Cond::NZ>; case 6: return &h_jcc<Cond::CE>; case 7: return &h_jcc<Cond::NCE>;
      case 8: return &h_jcc<Cond::S>; case 9: return &h_jcc<Cond::NS>; case 10: return &h_jcc<Cond::P>; case 11: return &h_jcc<Cond::NP>;
      case 12: return &h_jcc<Cond::L>; case 13: return &h_jcc<Cond::NL>; case 14: return &h_jcc<Cond::LE>; default: return &h_jcc<Cond::NLE>;
    }
  }

  static Handler select(const DecodedInsn& d, Variant v) {
    const u8 op = d.opcode;
    const u8 sub = u8((d.modrm >> 3) & 7);
    const RepKind rep = RepKind((d.x & kCellRepMask) >> kCellRepShift);
    if (op < 0x40) {
      const u8 form = op & 7;
      if (form < 6) return alu_kind(u8(op >> 3), form);
      switch (op) {
        case 0x06: return &h_push_w<kDS1>; case 0x07: return &h_pop_w<kDS1>;
        case 0x0E: return &h_push_w<kPS>; case 0x0F: return secondary(d);
        case 0x16: return &h_push_w<kSS>; case 0x17: return &h_pop_ss;
        case 0x1E: return &h_push_w<kDS0>; case 0x1F: return &h_pop_w<kDS0>;
        case 0x27: return &h_daa; case 0x2F: return &h_das; case 0x37: return &h_aaa; case 0x3F: return &h_aas;
        default: return &h_invalid;  // a bare prefix byte
      }
    }
    if (op < 0x60) return reg_op(u8((op - 0x40) >> 3), u8(op & 7));
    if (op >= 0x70 && op < 0x80) return jcc(u8(op & 0x0F));
    if (op >= 0xB0 && op < 0xB8) return mov_b_imm(u8(op & 7));
    if (op >= 0xB8 && op < 0xC0) return reg_op(5, u8(op & 7));
    switch (op) {
      case 0x60: return &h_pusha;
      case 0x61: return &h_popa;
      case 0x62: return &h_chkind;
      case 0x63: return v == Variant::V25 ? &h_brk_imm : &h_invalid;
      case 0x68: return &h_push_imm;
      case 0x69: return &h_imul<false>;
      case 0x6A: return &h_push_imm8;
      case 0x6B: return &h_imul<true>;
      case 0x6C: case 0x6D: case 0x6E: case 0x6F: return string(op, rep);
      case 0x80: case 0x82: return grp_alu<false, false>(sub);
      case 0x81: return grp_alu<true, false>(sub);
      case 0x83: return grp_alu<true, true>(sub);
      case 0x84: return &h_test_br8;
      case 0x85: return &h_test_wr16;
      case 0x86: return &h_xchg_br8;
      case 0x87: return &h_xchg_wr16;
      case 0x88: return &h_mov_br8;
      case 0x89: return &h_mov_wr16;
      case 0x8A: return &h_mov_r8b;
      case 0x8B: return &h_mov_r16w;
      case 0x8C: return &h_mov_wsreg;
      case 0x8D: return &h_lea;
      case 0x8E: return &h_mov_sregw;
      case 0x8F: return &h_pop_rm;
      case 0x90: return &h_nop;
      case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: return reg_op(4, u8(op & 7));
      case 0x98: return &h_cbw;
      case 0x99: return &h_cwd;
      case 0x9A: return &h_call_far;
      case 0x9B: return &h_wait;
      case 0x9C: return &h_pushf;
      case 0x9D: return &h_popf;
      case 0x9E: return &h_sahf;
      case 0x9F: return &h_lahf;
      case 0xA0: return &h_mov_aldisp;
      case 0xA1: return &h_mov_axdisp;
      case 0xA2: return &h_mov_dispal;
      case 0xA3: return &h_mov_dispax;
      case 0xA4: case 0xA5: case 0xA6: case 0xA7: return string(op, rep);
      case 0xA8: return &h_test_ald8;
      case 0xA9: return &h_test_axd16;
      case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: return string(op, rep);
      case 0xC0: return shift_n<false, false>(sub);
      case 0xC1: return shift_n<true, false>(sub);
      case 0xC2: return &h_ret_d16;
      case 0xC3: return &h_ret;
      case 0xC4: return &h_lxs<kDS1>;
      case 0xC5: return &h_lxs<kDS0>;
      case 0xC6: return &h_mov_bd8;
      case 0xC7: return &h_mov_wd16;
      case 0xC8: return &h_enter;
      case 0xC9: return &h_leave;
      case 0xCA: return &h_retf_d16;
      case 0xCB: return &h_retf;
      case 0xCC: return &h_int3;
      case 0xCD: return &h_int;
      case 0xCE: return &h_into;
      case 0xCF: return &h_iret;
      case 0xD0: return shift_1<false>(sub);
      case 0xD1: return shift_1<true>(sub);
      case 0xD2: return shift_n<false, true>(sub);
      case 0xD3: return shift_n<true, true>(sub);
      case 0xD4: return &h_aam;
      case 0xD5: return &h_aad;
      case 0xD6: return v == Variant::V25 ? &h_setalc : &h_invalid;
      case 0xD7: return &h_xlat;
      case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: return &h_fpo;
      case 0xE0: return &h_loop<0>;
      case 0xE1: return &h_loop<1>;
      case 0xE2: return &h_loop<2>;
      case 0xE3: return &h_loop<3>;
      case 0xE4: case 0xEC: return &h_in_al;
      case 0xE5: case 0xED: return &h_in_aw;
      case 0xE6: case 0xE7: case 0xEE: case 0xEF: return &h_out;
      case 0xE8: return &h_call_d16;
      case 0xE9: return &h_jmp_d16;
      case 0xEA: return &h_jmp_far;
      case 0xEB: return &h_jmp_d8;
      case 0xF0: return &h_lock;
      case 0xF1: return v == Variant::V25 ? &h_brk_imm : &h_invalid;
      case 0xF4: return &h_hlt;
      case 0xF5: return &h_cmc;
      case 0xF6: return grp3<false>(sub);
      case 0xF7: return grp3<true>(sub);
      case 0xF8: return &h_clc;
      case 0xF9: return &h_stc;
      case 0xFA: return &h_di;
      case 0xFB: return &h_ei;
      case 0xFC: return &h_cld;
      case 0xFD: return &h_std;
      case 0xFE: return sub == 0 ? &h_grp4<0> : sub == 1 ? &h_grp4<1> : &h_grp4<2>;
      case 0xFF:
        switch (sub) {
          case 0: return &h_grp5<0>; case 1: return &h_grp5<1>; case 2: return &h_grp5<2>; case 3: return &h_grp5<3>;
          case 4: return &h_grp5<4>; case 5: return &h_grp5<5>; case 6: return &h_grp5<6>; default: return &h_grp5<7>;
        }
      default: return &h_invalid;
    }
  }

  // Guard cell past a page end: continue in the page that holds the address.
  static const Cell* cross(Cpu& c, const Cell* ip) {
    const Cell* next = c.cells_for(c.pc_of(ip));
    EMU_GOTO(c, next);
  }

  static const Cell* fill(Cpu& c, const Cell* ip) {
    const u32 pc = c.pc_of(ip);
    const DecodedInsn d = c.decode_at(pc);
    Cell cell{};
    cell.fn = select(d, c.variant_);
    cell.imm = d.imm;
    cell.disp = d.disp;
    cell.modrm = d.modrm;
    cell.len = d.len;
    cell.seg = d.seg;
    cell.x = d.x;
    // RAM lines holding code become write-slow so writes can invalidate.
    c.bus_.mark_code(pc);
    c.bus_.mark_code((pc + d.len - 1) & kAddrMask);
    *const_cast<Cell*>(ip) = cell;
    EMU_GOTO(c, ip);
  }
#undef BEGIN
#undef NEXT
#undef JUMP_TO
#undef H
};

namespace detail {
const Cell* cell_fill(Cpu& cpu, const Cell* ip) { EMU_TAILCALL(ExecImpl::fill(cpu, ip)); }
const Cell* cell_cross(Cpu& cpu, const Cell* ip) { EMU_TAILCALL(ExecImpl::cross(cpu, ip)); }
}  // namespace detail

}  // namespace v55
