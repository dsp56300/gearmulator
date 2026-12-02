// V55-PI / V25 CPU core: register banks, flags, interrupt entry and the
// execution loop.
//
// Same execution model as the other cached threaded-code cores: every guest
// byte owns a pre-decoded Cell (keyed by its linear address, prefixes folded
// in), handlers are chained with tail calls, a signed state budget per slice
// is the only per-instruction check and the boundary conditions force it
// negative once.
//
// The architecture keeps its registers in 256 words of internal RAM: 16
// banks (8 on the V25) of 16 words holding the segment registers, the
// general registers and the save areas used by bank switching.  The RB bits
// of the PSW select the bank.
#pragma once
#include <functional>

#include "common/core.hpp"
#include "cpu/v55/bus.hpp"
#include "cpu/v55/decode.hpp"
#include "cpu/v55/icache.hpp"

namespace v55 {

using Scheduler = emu::Scheduler;
using Clock = emu::Clock;

// The on-chip block behind the SFR window and the interrupt controller,
// implemented by the chip's peripherals.
class SfrBlock {
 public:
  struct Interrupt {
    bool nmi = false;
    u8 vector = 0;          // vector number
    u32 source = 0;         // pending bit(s) to clear on acknowledge
    enum class Mode : u8 { Vectored, BankFromVector, Bank, Drop } mode = Mode::Vectored;  // Drop: acknowledged, nothing executed
    u8 bank = 0;            // Mode::Bank
    u8 priority = 0;        // in-service level to record
  };
  virtual ~SfrBlock() = default;
  virtual void reset_sfrs() = 0;
  // A request the core may take at the next boundary: NMI always; a
  // maskable one only with IE set and when it beats the in-service level.
  virtual bool arbitrate(Interrupt& out, bool ie) const = 0;
  virtual void acknowledge(const Interrupt& irq) = 0;
  // FINT: release the highest in-service level.
  virtual void fint() = 0;
};

class Cpu final : public emu::SliceCore {
 public:
  // Pending-condition bits.
  static constexpr u32 kPendIrq = 1u << 0;
  static constexpr u32 kPendHalt = 1u << 1;      // HLT executed
  static constexpr u32 kPendRefetch = 1u << 2;   // a code bank switched
  static constexpr u32 kPendHoldoff = 1u << 3;   // the held-off instruction runs alone (see run_slice)

  Cpu(Bus& bus, Variant variant);
  ~Cpu() override;

  Variant variant() const { return variant_; }

  // Hardware reset: PS = FFFFh, IP = 0, register bank 15 (V25: 7), IE = 0.
  void reset();

  unsigned step();
  u64 run(u64 states);
  u64 poll();

  void set_sfr_block(SfrBlock* b) { sfr_ = b; reeval_irq(); }
  // The controller's pending / mask / in-service state changed.
  void reeval_irq();
  bool irq_accepted() const { return irq_taken_; }

  // --- registers -------------------------------------------------------------
  u16 ip() const { return ip_; }
  void set_ip(u16 v) { ip_ = v; }
  // Linear address of the next instruction (PS:IP).
  u32 pc() const { return (u32(sreg(kPS)) << 4) + ip_; }
  // Linear address of the instruction being executed (pc() is only valid
  // between run() / step() calls).
  u32 current_pc() const { return in_slice_ && cur_ip_ ? pc_of(cur_ip_) : pc(); }
  u8 rb() const { return u8(rbw_ >> 4); }
  void set_rb(u8 bank) { rbw_ = u16(bank << 4); rbb_ = u16(bank << 5); }
  u16 wreg(unsigned r) const { return iram_.w[rbw_ + r]; }
  void set_wreg(unsigned r, u16 v) { iram_.w[rbw_ + r] = v; }
  u8 breg(unsigned r) const { return iram_.b[rbb_ + r]; }
  void set_breg(unsigned r, u8 v) { iram_.b[rbb_ + r] = v; }
  u16 sreg(unsigned r) const { return wreg(r); }
  void set_sreg(unsigned r, u16 v) { set_wreg(r, v); }
  // Packed PSW (the PUSHF image).
  u16 psw() const;
  void set_psw(u16 v);  // RB is not affected
  bool ie() const { return if_ != 0; }
  // The whole 512-byte internal RAM (all banks).
  u16 iram_word(u8 index) const { return iram_.w[index]; }
  void set_iram_word(u8 index, u16 v) { iram_.w[index] = v; }
  u8 iram_byte(u16 offset) const { return iram_.b[offset & 0x1FF]; }
  void set_iram_byte(u16 offset, u8 v) { iram_.b[offset & 0x1FF] = v; }
  bool halted() const { return halted_; }

  // --- instruction cache -------------------------------------------------------
  void invalidate_all();
  void invalidate_range(u32 addr, u32 len);
  void select_code_bank(u32 base, u32 size, u32 key);
  void code_written(u32 addr) {
    if (cells_.page_if_allocated(addr & kAddrMask)) invalidate_range(addr, 1);
  }
  void code_line_written(u32 addr) override;
  void code_timing_changed() override {}

  // Software interrupt / trap entry (vector number); also used by the
  // peripherals for the V55's "vector-table base" (IMC) relocation.
  void set_vector_base(u16 base) { vector_base_ = base; }
  u16 vector_base() const { return vector_base_; }

  DecodedInsn decode_at(u32 addr) const;

 private:
  friend struct ExecImpl;
  friend class Peripherals;

  // --- memory --------------------------------------------------------------------
  // Data access.  With the IRAM prefix every memory operand of the
  // instruction goes to the register file instead.
  u8 rd8(u32 a) {
    a &= kAddrMask;
    if (EMU_UNLIKELY(iram_prefix_)) return iram_.b[a & 0x1FF];
    return bus_.read8(a);
  }
  u16 rd16(u32 a) {
    a &= kAddrMask;
    if (EMU_UNLIKELY(iram_prefix_)) return iram_.w[(a >> 1) & 0xFF];
    return bus_.read16(a);
  }
  void wr8(u32 a, u8 v) {
    a &= kAddrMask;
    if (EMU_UNLIKELY(iram_prefix_)) { iram_.b[a & 0x1FF] = v; return; }
    bus_.write8(a, v);
  }
  void wr16(u32 a, u16 v) {
    a &= kAddrMask;
    if (EMU_UNLIKELY(iram_prefix_)) { iram_.w[(a >> 1) & 0xFF] = v; return; }
    bus_.write16(a, v);
  }
  void push16(u16 v) {
    const u16 s = u16(wreg(kSP) - 2);
    set_wreg(kSP, s);
    wr16((u32(sreg(kSS)) << 4) + s, v);
  }
  u16 pop16() {
    const u16 s = wreg(kSP);
    set_wreg(kSP, u16(s + 2));
    return rd16((u32(sreg(kSS)) << 4) + s);
  }

  // --- cells -----------------------------------------------------------------------
  const Cell* cell_at(u32 pc) {
    pc &= kAddrMask;
    if (EMU_UNLIKELY((pc ^ page_pc_) >> CellPages::kPageShift)) return cells_for(pc);
    return page_cells_ + (pc & (CellPages::kPageSize - 1));
  }
  const Cell* cells_for(u32 pc) {
    pc &= kAddrMask;
    page_cells_ = cells_.page(pc);
    page_pc_ = CellPages::page_base(pc);
    return page_cells_ + CellPages::index_in_page(pc);
  }
  u32 pc_of(const Cell* ip) const { return (page_pc_ + u32(ip - page_cells_)) & kAddrMask; }
  u16 ip_of(const Cell* ip) const { return u16(pc_of(ip) - (u32(sreg(kPS)) << 4)); }

  // --- interrupts ---------------------------------------------------------------------
  // Vectored entry: push PSW, PS, IP; clear BRK/IE; load the vector.
  void enter_interrupt(u8 vector);
  // Register bank switching entry / BRKCS.
  void bank_switch(u8 bank);
  bool take_interrupt();

  // Interrupts stay off for exactly one more instruction: that instruction
  // runs on its own slice so the boundary after it is checked.
  void hold_off() { holdoff_ = true; raise(kPendHoldoff); }

  u64 run_slice(s32 states);
  void reset_architectural_state();

  Bus& bus_;
  Variant variant_;
  SfrBlock* sfr_ = nullptr;

  union { u16 w[256]; u8 b[512]; } iram_{};
  u16 rbw_ = 0, rbb_ = 0;  // bank base, pre-shifted for word and byte access
  u16 ip_ = 0;
  // Lazy flags (MAME's representation): the value whose sign / zero-ness /
  // parity / non-zero-ness encodes the flag.
  s32 sign_ = 0;
  u32 aux_ = 0, over_ = 0, zero_ = 0, carry_ = 0, parity_ = 0;
  u8 ibrk_ = 0, tf_ = 0, if_ = 0, df_ = 0;
  u16 vector_base_ = 0;    // V55 IMC: base of the on-chip vector table
  bool iram_prefix_ = false;
  bool holdoff_ = false;   // the next boundary executes an instruction regardless of requests
  bool halted_ = false;
  bool irq_taken_ = false;

  static constexpr u32 kNoPage = 0xFFFFFFFFu;
  CellPages cells_;
  Cell* page_cells_ = nullptr;
  u32 page_pc_ = kNoPage;
  const Cell* cur_ip_ = nullptr;
};

}  // namespace v55
