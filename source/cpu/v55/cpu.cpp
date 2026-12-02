#include "cpu/v55/cpu.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace v55 {

static_assert(std::endian::native == std::endian::little, "the byte-register overlay assumes a little-endian host");

namespace {
Cell blank_cell() {
  Cell c{};
  c.fn = &detail::cell_fill;
  c.len = 1;
  return c;
}
Cell cross_cell() {
  Cell c{};
  c.fn = &detail::cell_cross;
  c.len = 1;
  return c;
}
}  // namespace

Cpu::Cpu(Bus& bus, Variant variant) : bus_(bus), variant_(variant), cells_(20, blank_cell(), kGuardCells, cross_cell()) {
  bus_.set_code_sink(this);
}

Cpu::~Cpu() { bus_.set_code_sink(nullptr); }

void Cpu::reset_architectural_state() {
  std::memset(&iram_, 0, sizeof iram_);
  ip_ = 0;
  ibrk_ = 1;
  tf_ = if_ = df_ = 0;
  sign_ = 0;
  aux_ = over_ = carry_ = 0;
  zero_ = 1;
  parity_ = 1;
  vector_base_ = 0;
  iram_prefix_ = false;
  holdoff_ = false;
  halted_ = false;
  set_rb(variant_ == Variant::V25 ? 7 : 15);
  set_sreg(kPS, 0xFFFF);
  set_sreg(kSS, 0);
  set_sreg(kDS0, 0);
  set_sreg(kDS1, 0);
  set_sreg(kDS2, 0);
  set_sreg(kDS3, 0);
}

void Cpu::reset() {
  reset_architectural_state();
  irq_taken_ = false;
  pending_ = 0;
  budget_ = 0;
  page_pc_ = kNoPage;
  if (sfr_) sfr_->reset_sfrs();
  reeval_irq();
}

u16 Cpu::psw() const {
  const bool cf = carry_ != 0, sf = sign_ < 0, zf = zero_ == 0, af = aux_ != 0, of = over_ != 0;
  const bool pf = parity_even(u8(parity_));
  return u16(cf | (ibrk_ << 1) | (pf << 2) | (af << 4) | (zf << 6) | (sf << 7) | (tf_ << 8) | (if_ << 9) |
             (df_ << 10) | (of << 11) | (rb() << 12));
}

void Cpu::set_psw(u16 f) {
  carry_ = f & kPswCy;
  ibrk_ = (f & kPswIbrk) != 0;
  parity_ = !(f & kPswP);
  aux_ = f & kPswAc;
  zero_ = !(f & kPswZ);
  sign_ = (f & kPswS) ? -1 : 0;
  tf_ = (f & kPswBrk) != 0;
  if_ = (f & kPswIe) != 0;
  df_ = (f & kPswDir) != 0;
  over_ = f & kPswV;
}

DecodedInsn Cpu::decode_at(u32 addr) const {
  // Instruction fetch reads the flat memory directly (ROM / RAM); code is
  // never executed out of a peripheral.
  const u8* mem = bus_.mem();
  return decode([mem, addr](unsigned i) { return mem[(addr + i) & kAddrMask]; }, variant_);
}

// ---------------------------------------------------------------------------
// Instruction cache

void Cpu::invalidate_all() {
  cells_.invalidate_all();
  page_pc_ = kNoPage;
}

void Cpu::invalidate_range(u32 addr, u32 len) {
  // An instruction starting up to 15 bytes before the range may extend into it.
  cells_.invalidate_range(addr & kAddrMask, len, 15);
}

void Cpu::select_code_bank(u32 base, u32 size, u32 key) {
  if (!cells_.select_bank(base, size, key)) return;
  if (in_slice_) raise(kPendRefetch);
  else page_pc_ = kNoPage;
}

void Cpu::code_line_written(u32 addr) {
  invalidate_range(addr & ~(Bus::kLineSize - 1), Bus::kLineSize);
  bus_.unmark_code(addr);
}

// ---------------------------------------------------------------------------
// Interrupts

void Cpu::enter_interrupt(u8 vector) {
  push16(psw());
  tf_ = if_ = 0;
  // The on-chip sources (vectors 8-31) of the V55 read their vector from the
  // table selected by IMC.
  const u32 table = (variant_ == Variant::V55 && vector >= kVecWdt && vector <= kVecSt1) ? vector_base_ : 0;
  const u16 off = rd16(table + vector * 4);
  const u16 seg = rd16(table + vector * 4 + 2);
  push16(sreg(kPS));
  push16(ip_);
  ip_ = off;
  set_sreg(kPS, seg);
  halted_ = false;
  clear_pending(kPendHalt);
}

void Cpu::bank_switch(u8 bank) {
  // Manual 5.4.2: the PSW is saved, the bank switched, IE / BRK cleared, PC
  // and PSW stored in the new bank's save areas and PC loaded from the new
  // bank's vector PC.
  const u16 saved = psw();
  tf_ = if_ = 0;
  set_rb(bank);
  set_wreg(kPswSave, saved);
  set_wreg(kPcSave, ip_);
  ip_ = wreg(kVectorPc);
  halted_ = false;
  clear_pending(kPendHalt);
}

void Cpu::reeval_irq() {
  SfrBlock::Interrupt irq;
  if (sfr_ && sfr_->arbitrate(irq, if_ != 0)) raise(kPendIrq);
  else clear_pending(kPendIrq);
}

bool Cpu::take_interrupt() {
  SfrBlock::Interrupt irq;
  if (!sfr_ || !sfr_->arbitrate(irq, if_ != 0)) return false;
  irq_taken_ = true;
  if (irq.nmi) {
    enter_interrupt(kVecNmi);
  } else {
    switch (irq.mode) {
      case SfrBlock::Interrupt::Mode::Vectored: enter_interrupt(irq.vector); break;
      case SfrBlock::Interrupt::Mode::BankFromVector:
        // The bank number is the low nibble of the vector's offset byte.
        bank_switch(u8(rd8(vector_base_ + irq.vector * 4) & 0x0F));
        break;
      case SfrBlock::Interrupt::Mode::Bank: bank_switch(irq.bank); break;
      case SfrBlock::Interrupt::Mode::Drop: break;  // macro service: not supported, request discarded
    }
  }
  sfr_->acknowledge(irq);
  reeval_irq();
  return true;
}

// ---------------------------------------------------------------------------
// Execution

u64 Cpu::run_slice(s32 slice) {
  if (EMU_UNLIKELY(pending_ & kPendRefetch)) {
    clear_pending(kPendRefetch);
    page_pc_ = kNoPage;
  }
  iram_prefix_ = false;  // the prefix ends with its instruction
  begin_slice(slice);
  if (EMU_UNLIKELY(halted_)) {
    // HLT: frozen until an interrupt is taken; time passes for the peripherals.
    if ((pending_ & kPendIrq) && !holdoff_) {
      take_interrupt();
    } else {
      // Time advances in instruction units in this model, so the idle period
      // ends at the instruction boundary at or after the requested time.
      holdoff_ = false;
      const u64 t = total_states_;
      const u64 end = (t + u64(std::max(slice, 1)) + kStatesPerInstruction - 1) / kStatesPerInstruction * kStatesPerInstruction;
      budget_ -= s32(end - t);
      return end_slice();
    }
  } else {
    // A request is taken at the boundary before an instruction (costing no
    // states in this timing model), unless the previous instruction holds
    // interrupts off for one more.  That instruction then runs on its own,
    // so the boundary after it is checked whatever the slice length.
    if (!holdoff_ && (pending_ & kPendIrq)) take_interrupt();
  }
  if (holdoff_) {
    holdoff_ = false;
    raise(kPendHoldoff);  // one instruction, then a boundary
  }
  const Cell* ip = cell_at(pc());
  do {
    ip = ip->fn(*this, ip);
  } while (budget_ > 0);
  ip_ = ip_of(ip);
  clear_pending(kPendHoldoff);
  return end_slice();
}

unsigned Cpu::step() {
  irq_taken_ = false;
  if (halted_) {
    if (!(pending_ & kPendIrq) || holdoff_) {
      holdoff_ = false;
      total_states_ += 1;
      return 1;
    }
  }
  return unsigned(run_slice(0));
}

u64 Cpu::poll() {
  if (holdoff_ || !(pending_ & kPendIrq)) return 0;
  iram_prefix_ = false;
  begin_slice(0);
  take_interrupt();
  return end_slice();
}

u64 Cpu::run(u64 states) {
  irq_taken_ = false;
  u64 used = 0;
  while (used < states) {
    const s32 slice = s32(std::min<u64>(states - used, u64(kMaxSlice)));
    used += run_slice(slice);
    if (take_cut()) break;
  }
  return used;
}

}  // namespace v55
