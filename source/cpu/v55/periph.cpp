#include "cpu/v55/periph.hpp"

#include <algorithm>
#include <cstdio>

namespace v55 {

namespace {

// V55 SFR addresses (linear; manual chapter 3).
enum : u32 {
  kAdcr0 = 0xFFE00, kAdcr1 = 0xFFE02, kAdcr2 = 0xFFE04, kAdcr3 = 0xFFE06, kAdm = 0xFFE20,
  kMk0 = 0xFFEC0, kMk1 = 0xFFEC2, kIspr = 0xFFEC4, kImc = 0xFFEC5,
  kIc09 = 0xFFEC9, kIc37 = 0xFFEE5,
  kP0 = 0xFFF00, kP1 = 0xFFF01, kP2 = 0xFFF02, kP3 = 0xFFF03, kP4 = 0xFFF04, kP5 = 0xFFF05, kP6 = 0xFFF06, kP7 = 0xFFF07, kP8 = 0xFFF08,
  kPm0 = 0xFFF10, kPm2 = 0xFFF12, kPm4 = 0xFFF14, kPm8 = 0xFFF18, kPmc2 = 0xFFF22, kPmc4 = 0xFFF24, kPmc8 = 0xFFF28,
  kTmc0 = 0xFFF30, kTmc1 = 0xFFF31, kToc0 = 0xFFF32, kIntm0 = 0xFFF34,
  kTm0 = 0xFFF40, kTm1 = 0xFFF42, kTm2 = 0xFFF44, kTm3 = 0xFFF46,
  kCt00 = 0xFFF48, kCt01 = 0xFFF4A, kCm00 = 0xFFF4C, kCm01 = 0xFFF4E, kCt10 = 0xFFF50, kCm10 = 0xFFF52, kCm11 = 0xFFF54,
  kCm20 = 0xFFF58, kCm21 = 0xFFF5A, kCm22 = 0xFFF5C, kCm23 = 0xFFF5E, kCm30 = 0xFFF64, kCm31 = 0xFFF66, kPwm = 0xFFF6C,
  kTxBrg0 = 0xFFF70, kRxBrg0 = 0xFFF71, kPrs0 = 0xFFF72, kUartM0 = 0xFFF73, kUartS0 = 0xFFF74, kTxB0 = 0xFFF75, kRxB0 = 0xFFF76,
  kTxBrg1 = 0xFFF78, kRxBrg1 = 0xFFF79, kPrs1 = 0xFFF7A, kUartM1 = 0xFFF7B, kUartS1 = 0xFFF7C, kTxB1 = 0xFFF7D, kRxB1 = 0xFFF7E,
  kTc0L = 0xFFF80, kTc0H = 0xFFF82, kUdc0L = 0xFFF88, kUdc0H = 0xFFF8A, kDcm0L = 0xFFF8C, kDcm0H = 0xFFF8E,
  kMar0L = 0xFFF90, kMar0H = 0xFFF92, kDptc0L = 0xFFF94, kDptc0H = 0xFFF96, kDmam0 = 0xFFF9C, kDmac0 = 0xFFF9D, kDmas = 0xFFF9E,
  kStc = 0xFFFE0, kStmc = 0xFFFE2, kPwc0 = 0xFFFE8, kMbc = 0xFFFEA, kRfm = 0xFFFEC, kStbc = 0xFFFEE,
  kSfrEnd = 0xFFFEF,
};

// IC register bits.
constexpr u8 kIcPriorityMask = 0x03, kIcModeShift = 4, kIcModeMask = 0x03, kIcMk = 0x40, kIcIf = 0x80;
// TMC bits.
constexpr u8 kTmcBCe = 0x80, kTmcBCclr = 0x40, kTmcBPrm = 0x10, kTmcACe = 0x08, kTmcAPrm = 0x01;
// UART bits.
constexpr u8 kUartmTxE = 0x80, kUartmRxE = 0x40;
constexpr u8 kUartsAs = 0x80, kUartsTxBE = 0x20, kUartsRxBF = 0x10, kUartsErrMask = 0x07;

// Maskable V55 sources in default-priority order (manual table 5-1).
struct IrqEntry { u32 mask; u8 vector; };
constexpr IrqEntry kIrqEntries[] = {
    {kIrqCm00, kVecCm00}, {kIrqCm01, kVecCm01}, {kIrqCm10, kVecCm10}, {kIrqCm11, kVecCm11}, {kIrqCm21, kVecCm21},
    {kIrqCm31, kVecCm31}, {kIrqIntP0, kVecIntP0}, {kIrqIntP1, kVecIntP1}, {kIrqIntP2, kVecIntP2},
    {kIrqSr0, kVecSr0}, {kIrqSt0, kVecSt0}, {kIrqSer0, kVecSer0}, {kIrqSr1, kVecSr1}, {kIrqSt1, kVecSt1}, {kIrqSer1, kVecSer1},
};
u32 mask_for_vector(unsigned vector) {
  for (const auto& e : kIrqEntries) if (e.vector == vector) return e.mask;
  return 0;
}

}  // namespace

Peripherals::Peripherals(emu::Scheduler& sched, Cpu& cpu, Bus& bus) : sched_(sched), cpu_(cpu), bus_(bus) {
  cpu_.set_sfr_block(this);
}

Peripherals::~Peripherals() {
  uninstall();
  cpu_.set_sfr_block(nullptr);
  for (auto& t : timer_) cancel(t.event);
  for (auto& u : uart_) { cancel(u.tx_event); cancel(u.rx_event); }
  for (auto* c : {&v25_tm_[0], &v25_tm_[1], &v25_md0_}) cancel(c->event);
  cancel(time_base_event_);
}

// ---------------------------------------------------------------------------
// Window mapping

void Peripherals::install() {
  uninstall();
  map_window(v25() ? idb_ : 0xFFE00);
}

void Peripherals::map_window(u32 base) {
  window_base_ = base & 0xFFE00;
  for (unsigned i = 0; i < 4; ++i) saved_lines_[i] = bus_.save_line(window_base_ + i * Bus::kLineSize);
  bus_.map_device(window_base_, 0x200, &window_);
  // The V25's IDB register sits at FFFFFh whatever the block's location.
  if (v25() && window_base_ != 0xFFE00) {
    saved_tail_ = bus_.save_line(0xFFF80);
    bus_.map_device(0xFFF80, Bus::kLineSize, &window_);
    tail_mapped_ = true;
  }
  installed_ = true;
}

void Peripherals::unmap_window() {
  if (!installed_) return;
  for (unsigned i = 0; i < 4; ++i) bus_.restore_line(window_base_ + i * Bus::kLineSize, saved_lines_[i]);
  if (tail_mapped_) {
    bus_.restore_line(0xFFF80, saved_tail_);
    tail_mapped_ = false;
  }
  installed_ = false;
}

void Peripherals::uninstall() { unmap_window(); }

// A byte under the window that is not a register: the memory the board
// mapped there (ROM above the V55 SFRs holds the reset vector).
u8 Peripherals::forward_read8(u32 a) {
  const Bus::LineState* saved = nullptr;
  if (a >= window_base_ && a < window_base_ + 0x200) saved = &saved_lines_[(a - window_base_) >> Bus::kLineShift];
  else if (tail_mapped_ && a >= 0xFFF80) saved = &saved_tail_;
  if (!saved) return 0xFF;
  switch (saved->kind) {
    case Bus::Line::Ram: case Bus::Line::Rom: return bus_.mem()[a];
    case Bus::Line::Dev: case Bus::Line::RomDev: return saved->dev ? saved->dev->read8(a) : u8(0xFF);
    default: return 0xFF;
  }
}

void Peripherals::forward_write8(u32 a, u8 v) {
  const Bus::LineState* saved = nullptr;
  if (a >= window_base_ && a < window_base_ + 0x200) saved = &saved_lines_[(a - window_base_) >> Bus::kLineShift];
  else if (tail_mapped_ && a >= 0xFFF80) saved = &saved_tail_;
  if (!saved) return;
  switch (saved->kind) {
    case Bus::Line::Ram: bus_.mem()[a] = v; cpu_.code_written(a); break;
    case Bus::Line::Dev: if (saved->dev) saved->dev->write8(a, v); break;
    default: break;  // ROM, unmapped
  }
}

bool Peripherals::in_block(u32 a) const {
  if ((a & 0xFFE00) != idb_) return false;
  return ram_enabled_ || (a & 0x100);
}

u8 Peripherals::window_read8(u32 a) {
  a &= kAddrMask;
  if (v25()) {
    if (in_block(a) || a == 0xFFFFF) {
      const u16 offset = a & 0x1FF;
      return offset < 0x100 ? cpu_.iram_byte(offset) : v25_read8(offset);
    }
    return forward_read8(a);
  }
  if (a <= kSfrEnd) return sfr_read8(a);
  return forward_read8(a);
}

void Peripherals::window_write8(u32 a, u8 v) {
  a &= kAddrMask;
  if (v25()) {
    if (in_block(a) || a == 0xFFFFF) {
      const u16 offset = a & 0x1FF;
      if (offset < 0x100) cpu_.set_iram_byte(offset, v);
      else v25_write8(offset, v);
      return;
    }
    forward_write8(a, v);
    return;
  }
  if (a <= kSfrEnd) sfr_write8(a, v);
  else forward_write8(a, v);
}

u16 Peripherals::window_read16(u32 a) {
  a &= kAddrMask;
  if (v25()) {
    if (a & 1) return u16(window_read8(a) | (window_read8(a + 1) << 8));
    if (a == 0xFFFFE) return u16(forward_read8(a) | (v25_read8(0x1FF) << 8));
    if (in_block(a)) {
      const u16 offset = a & 0x1FF;
      return offset < 0x100 ? cpu_.iram_word(u8(offset >> 1)) : v25_read16(offset);
    }
    return u16(forward_read8(a) | (forward_read8(a + 1) << 8));
  }
  if (a & 1) return u16(window_read8(a) | (window_read8(a + 1) << 8));
  if (a <= kSfrEnd) return sfr_read16(a);
  return u16(forward_read8(a) | (forward_read8(a + 1) << 8));
}

void Peripherals::window_write16(u32 a, u16 v) {
  a &= kAddrMask;
  if (v25()) {
    if (a & 1) { window_write8(a, u8(v)); window_write8(a + 1, u8(v >> 8)); return; }
    if (a == 0xFFFFE) { forward_write8(a, u8(v)); v25_write8(0x1FF, u8(v >> 8)); return; }
    if (in_block(a)) {
      const u16 offset = a & 0x1FF;
      if (offset < 0x100) cpu_.set_iram_word(u8(offset >> 1), v);
      else v25_write16(offset, v);
      return;
    }
    forward_write8(a, u8(v));
    forward_write8(a + 1, u8(v >> 8));
    return;
  }
  if (a & 1) { window_write8(a, u8(v)); window_write8(a + 1, u8(v >> 8)); return; }
  if (a <= kSfrEnd) sfr_write16(a, v);
  else { forward_write8(a, u8(v)); forward_write8(a + 1, u8(v >> 8)); }
}

// ---------------------------------------------------------------------------
// Reset

void Peripherals::reset_sfrs() {
  for (auto& t : timer_) { cancel(t.event); t = Timer{}; }
  for (auto& u : uart_) {
    cancel(u.tx_event);
    cancel(u.rx_event);
    u.mode = 0;
    u.status = kUartsTxBE;
    u.txb = u.rxb = u.tx_shift = 0;
    u.tx_pending = u.tx_busy = u.rx_busy = false;
    // The receive queue is board state (bytes on the wire) and survives a reset.
  }
  for (auto* c : {&v25_tm_[0], &v25_tm_[1], &v25_md0_}) {
    cancel(c->event);
    c->event = 0;
    c->running = false;
  }
  cancel(time_base_event_);

  pending_ = 0;
  ic_.fill(0x43);  // MK = 1, vectored, priority level 3
  imc_ = 0x80;
  cpu_.set_vector_base(0);
  ispr_ = 0;
  irqs_ = 0;
  intm0_ = 0;
  intm_ = 0;

  tmc0_ = tmc1_ = 0;
  cm00_ = cm01_ = cm10_ = cm11_ = cm21_ = cm31_ = 0;

  dmam0_ = 0xE0;
  dmac0_ = 0;
  dmas_ = 0;
  dma_active_ = dma_last_byte_ = false;

  const u32 old_idb = idb_;
  idb_ = 0xFFE00;
  ram_enabled_ = true;
  v25_sfr_.fill(0);
  v25_sfr_[0xE1] = 0xFC;
  v25_sfr_[0xE8] = 0xFF;
  v25_sfr_[0xE9] = 0xFF;
  v25_sfr_[0xEB] = 0x4A;  // RAM enabled, 2^16 time base, /8 peripheral clock
  md0_ = md1_ = 0;
  unmasked_ = kIrqNmi;
  bank_switch_ = 0;
  macro_ = 0;
  prio_tu_ = prio_p_ = prio_dma_ = 7;
  v25_dmac_.fill(0);
  v25_dmam_.fill(0);
  if (v25()) write_prc(0x4A);
  prio_serial_.fill(7);
  if (installed_ && (old_idb != idb_ || !v25())) install();
  else if (!installed_) install();
  update_irq();
}

// ---------------------------------------------------------------------------
// Interrupt controller

void Peripherals::request(u32 mask, u8 vector) {
  if ((macro_ & unmasked_ & mask) && macro_service(mask)) return;
  pending_ |= mask;
  ic_[vector & 63] |= kIcIf;
  update_irq();
}

void Peripherals::request_intp(unsigned index) {
  if (index > 5) return;
  if (v25()) {
    // The V25's INTP0-2 are its own sources (vectors 24-26).
    static constexpr u32 masks[3] = {kIrqV25P0, kIrqV25P1, kIrqV25P2};
    if (index < 3) request(masks[index], u8(24 + index));
    return;
  }
  static constexpr u32 masks[6] = {kIrqIntP0, kIrqIntP1, kIrqIntP2, kIrqIntP3, kIrqIntP4, kIrqIntP5};
  request(masks[index], u8(kVecIntP0 + index));
}

void Peripherals::request_nmi() {
  pending_ |= kIrqNmi;
  update_irq();
}

bool Peripherals::arbitrate(Interrupt& out, bool ie) const {
  if (pending_ & kIrqNmi) {
    out = Interrupt{};
    out.nmi = true;
    out.source = kIrqNmi;
    return true;
  }
  if (!ie) return false;
  if (v25()) {
    struct Entry { u32 mask; u8 vector; u8 priority; };
    const Entry entries[] = {
        {kIrqSer0, 12, prio_serial_[0]}, {kIrqSr0, 13, prio_serial_[1]}, {kIrqSt0, 14, prio_serial_[2]},
        {kIrqSer1, 15, prio_serial_[3]}, {kIrqSr1, 16, prio_serial_[4]}, {kIrqSt1, 17, prio_serial_[5]},
        {kIrqV25Tm0, 28, prio_tu_}, {kIrqV25Tm1, 29, prio_tu_}, {kIrqV25Tm2, 30, prio_tu_},
        {kIrqV25P0, 24, prio_p_}, {kIrqV25P1, 25, prio_p_}, {kIrqV25P2, 26, prio_p_},
        {kIrqV25D0, 20, prio_dma_}, {kIrqV25D1, 21, prio_dma_},
        // The time base has the lowest fixed priority and no bank switching.
        {kIrqV25Tb, 31, 7},
    };
    u8 in_service = 8;
    for (u8 p = 0; p < 8; ++p) if (ispr_ & (1u << p)) { in_service = p; break; }
    const Entry* best = nullptr;
    u8 best_prio = in_service;
    for (const auto& e : entries) {
      if (!(pending_ & unmasked_ & e.mask)) continue;
      if (e.priority >= best_prio) continue;
      best_prio = e.priority;
      best = &e;
    }
    if (!best) return false;
    out = Interrupt{};
    out.vector = best->vector;
    out.source = best->mask;
    out.priority = best_prio;
    if (bank_switch_ & best->mask) { out.mode = Interrupt::Mode::Bank; out.bank = best_prio; }
    return true;
  }
  // In-service priority: a request preempts only with a strictly higher
  // (lower-numbered) level; ties among candidates go by table order.
  int in_service = 4;
  for (int i = 0; i < 4; ++i) if (ispr_ & (1 << i)) { in_service = i; break; }
  const IrqEntry* best = nullptr;
  u8 best_prio = u8(in_service);
  for (const auto& e : kIrqEntries) {
    if (!(pending_ & e.mask)) continue;
    if (ic_[e.vector] & kIcMk) continue;
    const u8 prio = ic_[e.vector] & kIcPriorityMask;
    if (prio < best_prio) {
      best_prio = prio;
      best = &e;
      if (prio == 0) break;
    }
  }
  if (!best) return false;
  out = Interrupt{};
  out.vector = best->vector;
  out.source = best->mask;
  out.priority = best_prio;
  switch ((ic_[best->vector] >> kIcModeShift) & kIcModeMask) {
    case 0: out.mode = Interrupt::Mode::Vectored; break;
    case 1: out.mode = Interrupt::Mode::BankFromVector; break;
    default: out.mode = Interrupt::Mode::Drop; break;  // macro service: not supported
  }
  return true;
}

void Peripherals::acknowledge(const Interrupt& irq) {
  if (irq.nmi) {
    pending_ &= ~kIrqNmi;
    return;
  }
  ispr_ |= u8(1u << irq.priority);
  pending_ &= ~irq.source;
  ic_[irq.vector & 63] &= u8(~kIcIf);
  if (v25()) irqs_ = irq.vector;
}

void Peripherals::fint() {
  for (unsigned bit = 1; bit < 0x100; bit <<= 1) {
    if (ispr_ & bit) {
      ispr_ = u8(ispr_ & ~bit);
      break;
    }
  }
  update_irq();
}

// ---------------------------------------------------------------------------
// Ports

u8 Peripherals::port_read(unsigned port) {
  if (port_read_) return port_read_(port);
  return port < 9 ? port_input_[port] : u8(0xFF);
}

void Peripherals::port_write(unsigned port, u8 v) {
  if (port < 9) port_output_[port] = v;
  if (port_write_) port_write_(port, v);
}

// ---------------------------------------------------------------------------
// Timers (manual chapter 9).  TM0 / TM1: free-running or interval (CCLR)
// counters with two compare registers; TM2 / TM3: interval counters that
// clear on the match with their single compare.  Count clock = states / 8 or
// / 32 (PRM); the count runs from the instruction that started it.

unsigned Peripherals::timer_divider(unsigned n) const {
  switch (n) {
    case 0: return (tmc0_ & kTmcAPrm) ? 32 : 8;
    case 1: return (tmc0_ & kTmcBPrm) ? 32 : 8;
    case 2: return (tmc1_ & kTmcAPrm) ? 32 : 8;
    default: return (tmc1_ & kTmcBPrm) ? 32 : 8;
  }
}

u16 Peripherals::compare(unsigned n) const {
  switch (n) {
    case 0: return cm00_; case 1: return cm01_; case 2: return cm10_; case 3: return cm11_; case 4: return cm21_; default: return cm31_;
  }
}

// Count clocks until the next match of timer n, given its current count.
// TM0 / TM1 increment then compare (a match at the current value is a full
// period away); TM2 / TM3 compare then increment (one clock if equal).
static u32 clocks_to_match(unsigned n, u16 count, u16 cm) {
  if (n < 2) {
    const u32 d = (u32(cm) - count) & 0xFFFF;
    return d == 0 ? 0x10000 : d;
  }
  return ((u32(cm) - count) & 0xFFFF) + 1;
}

// One match: request the interrupt, clear the counter where the mode says so.
void Peripherals::timer_match(unsigned n, unsigned which) {
  switch (n) {
    case 0:
      if (which == 0) request(kIrqCm00, kVecCm00);
      else request(kIrqCm01, kVecCm01);
      break;
    case 1:
      if (which == 0) {
        request(kIrqCm10, kVecCm10);
        if (tmc0_ & kTmcBCclr) timer_[1].count = 0;
      } else request(kIrqCm11, kVecCm11);
      break;
    case 2: request(kIrqCm21, kVecCm21); timer_[2].count = 0; break;
    default: request(kIrqCm31, kVecCm31); timer_[3].count = 0; break;
  }
}

// Bring timer n's count to time t, taking every match on the way.
void Peripherals::sync_timer(unsigned n, u64 t) {
  Timer& tm = timer_[n];
  if (!tm.running || t <= tm.synced) return;
  const unsigned div = timer_divider(n);
  u64 total = tm.presc + (t - tm.synced);
  u32 clocks = u32(total / div);
  tm.presc = u8(total % div);
  tm.synced = t;
  while (clocks) {
    if (n < 2) {
      const u16 cmA = n == 0 ? cm00_ : cm10_, cmB = n == 0 ? cm01_ : cm11_;
      const u32 dA = clocks_to_match(n, tm.count, cmA), dB = clocks_to_match(n, tm.count, cmB);
      const u32 d = std::min(dA, dB);
      if (d > clocks) { tm.count = u16(tm.count + clocks); break; }
      tm.count = u16(tm.count + d);
      clocks -= d;
      // Both compares are checked after every increment: B first, then A (which may clear).
      if (d == dB) timer_match(n, 1);
      if (d == dA) timer_match(n, 0);
    } else {
      const u16 cm = n == 2 ? cm21_ : cm31_;
      const u32 d = clocks_to_match(n, tm.count, cm);
      if (d > clocks) { tm.count = u16(tm.count + clocks); break; }
      clocks -= d;
      timer_match(n, 0);  // clears the count
    }
  }
}

void Peripherals::reschedule_timer(unsigned n) {
  Timer& tm = timer_[n];
  cancel(tm.event);
  if (!tm.running) return;
  const unsigned div = timer_divider(n);
  u32 d;
  if (n < 2) {
    const u16 cmA = n == 0 ? cm00_ : cm10_, cmB = n == 0 ? cm01_ : cm11_;
    d = std::min(clocks_to_match(n, tm.count, cmA), clocks_to_match(n, tm.count, cmB));
  } else {
    d = clocks_to_match(n, tm.count, n == 2 ? cm21_ : cm31_);
  }
  // The d-th count clock happens once presc + elapsed reaches d * div.
  const u64 when = tm.synced + (u64(d) * div - tm.presc);
  static constexpr emu::Scheduler::Fn fns[4] = {&on_timer0, &on_timer1, &on_timer2, &on_timer3};
  tm.event = sched_.schedule(when, fns[n], this);
}

void Peripherals::start_timer(unsigned n, u64 t) {
  Timer& tm = timer_[n];
  if (tm.running) return;
  tm.running = true;
  tm.synced = t;
  reschedule_timer(n);
}

// CE = 0 stops the count; whether the counter is cleared depends on the
// access (a byte write to TMCn clears it, a word write does not).
void Peripherals::stop_timer(unsigned n) {
  Timer& tm = timer_[n];
  cancel(tm.event);
  tm.running = false;
}

void Peripherals::on_timer(unsigned n) {
  timer_[n].event = 0;
  sync_timer(n, cpu_.now());
  reschedule_timer(n);
}
void Peripherals::on_timer0(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_timer(0); }
void Peripherals::on_timer1(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_timer(1); }
void Peripherals::on_timer2(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_timer(2); }
void Peripherals::on_timer3(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_timer(3); }

u16 Peripherals::timer_count(unsigned n) {
  if (n > 3) return 0;
  sync_timer(n, cpu_.now());
  return timer_[n].count;
}

// V25 timer unit (hardware manual chapter 9). Interval mode: TS loads MD into
// TM, which counts down at fCLK/6 or fCLK/128 and reloads on reaching 0, a
// period of MD + 1 count clocks, raising INTTU0 (TM0) or INTTU2 (TM1); setting
// TS again restarts it. One-shot mode (TMC0 MOD0 = 1): TM0 and MD0 count down
// on their own at fCLK/12 or fCLK/128 (TCLK0 for TM0, MCLK0 for MD0) from the
// value they hold when TS0 or MS0 is set, stop at 0 with the start bit cleared
// and raise INTTU0 or INTTU1; a start bit written 1 while counting changes
// nothing, written 0 it stops the count with the register holding the rest.
// Both registers read back their current count. States are crystal clocks,
// so a count clock is pck * divider states.
u64 Peripherals::v25_unit(unsigned n, bool md) const {
  const u8 tmc = n ? tmc1_ : tmc0_;
  const bool slow = md ? (tmc & 0x10) != 0 : (tmc & 0x40) != 0;
  const unsigned fast = (n == 0 && v25_oneshot_mode()) ? 12u : 6u;
  return u64(pck_) * (slow ? 128u : fast);
}

u16 Peripherals::v25_live(const V25Count& c, u16 reg, u16 reload) const {
  if (!c.running) return reg;
  const u64 elapsed = (cpu_.now() - c.start) / c.unit;
  if (reload)  // interval: from, from-1 .. 0, then from again
    return u16(c.from - elapsed % (u64(c.from) + 1));
  return elapsed >= c.from ? u16(0) : u16(c.from - elapsed);
}

void Peripherals::v25_stop(V25Count& c, u16& reg) {
  if (!c.running) return;
  reg = v25_live(c, reg, 0);
  cancel(c.event);
  c.event = 0;
  c.running = false;
}

void Peripherals::v25_start_interval(unsigned n) {
  V25Count& c = v25_tm_[n];
  cancel(c.event);
  const u16 md = n ? md1_ : md0_;
  timer_[n].count = md;
  c.running = true;
  c.start = cpu_.now();
  c.unit = v25_unit(n, false);
  c.from = md;
  c.event = sched_.schedule(c.start + c.unit * (u64(md) + 1), n ? &on_v25_timer1 : &on_v25_timer0, this);
}

void Peripherals::v25_start_oneshot(V25Count& c, u16 from, bool md) {
  cancel(c.event);
  c.event = 0;
  c.running = from != 0;
  c.start = cpu_.now();
  c.unit = v25_unit(0, md);
  c.from = from;
  if (c.running) c.event = sched_.schedule(c.start + c.unit * from, md ? &on_v25_oneshot_md0 : &on_v25_oneshot_tm0, this);
}

// After a PRC write: the count clocks changed, the counts go on from where they are.
void Peripherals::reschedule_v25_timer(unsigned n) {
  V25Count& c = v25_tm_[n];
  if (c.running) {
    const u16 live = v25_live(c, timer_[n].count, (n == 0 && v25_oneshot_mode()) ? 0 : 1);
    if (n == 0 && v25_oneshot_mode()) {
      v25_start_oneshot(c, live, false);
    } else {
      timer_[n].count = live;
      cancel(c.event);
      c.start = cpu_.now();
      c.unit = v25_unit(n, false);
      c.from = live;
      c.event = sched_.schedule(c.start + c.unit * (u64(live) + 1), n ? &on_v25_timer1 : &on_v25_timer0, this);
    }
  }
  if (n == 0 && v25_md0_.running) v25_start_oneshot(v25_md0_, v25_live(v25_md0_, md0_, 0), true);
}

void Peripherals::on_v25_timer(unsigned n) {
  V25Count& c = v25_tm_[n];
  c.event = 0;
  const u16 md = n ? md1_ : md0_;
  timer_[n].count = md;
  c.start += c.unit * (u64(c.from) + 1);
  c.from = md;
  c.event = sched_.schedule(c.start + c.unit * (u64(md) + 1), n ? &on_v25_timer1 : &on_v25_timer0, this);
  if (n == 0) request(kIrqV25Tm0, 28);
  else request(kIrqV25Tm2, 30);
}

void Peripherals::on_v25_oneshot_tm0(void* self, u64, u64) {
  auto* p = static_cast<Peripherals*>(self);
  p->v25_tm_[0].event = 0;
  p->v25_tm_[0].running = false;
  p->timer_[0].count = 0;
  p->tmc0_ &= u8(~0x80);
  p->request(kIrqV25Tm0, 28);
}
void Peripherals::on_v25_oneshot_md0(void* self, u64, u64) {
  auto* p = static_cast<Peripherals*>(self);
  p->v25_md0_.event = 0;
  p->v25_md0_.running = false;
  p->md0_ = 0;
  p->tmc0_ &= u8(~0x20);
  p->request(kIrqV25Tm1, 29);
}

void Peripherals::on_v25_timer0(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_v25_timer(0); }
void Peripherals::on_v25_timer1(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_v25_timer(1); }

// PRC: bits 3-2 pick a time base interval of 2^10/13/16/20 peripheral
// clocks, bits 1-0 the peripheral clock divider (2, 4, 8), which also
// scales the timer unit.
void Peripherals::write_prc(u8 v) {
  static constexpr u32 kTimeBase[4] = {10, 13, 16, 20};
  static constexpr u32 kPck[4] = {2, 4, 8, 8};
  ram_enabled_ = (v & 0x40) != 0;
  pck_ = kPck[v & 3];
  time_base_ = pck_ << kTimeBase[(v >> 2) & 3];
  time_base_start_ = now();
  reschedule_time_base();
  reschedule_v25_timer(0);
  reschedule_v25_timer(1);
}

void Peripherals::reschedule_time_base() {
  cancel(time_base_event_);
  time_base_event_ = sched_.schedule(time_base_start_ + time_base_, &on_time_base, this);
}

void Peripherals::on_time_base(void* self, u64, u64) {
  auto* p = static_cast<Peripherals*>(self);
  p->time_base_event_ = 0;
  p->time_base_start_ += p->time_base_;
  p->request(kIrqV25Tb, 31);
  p->reschedule_time_base();
}

// V25 macro service: a request from a source with MS set moves one byte
// between memory and an SFR instead of interrupting. The source's macro
// service register picks the channel (bits 2-0) and direction (bit 4, 1 =
// SFR to memory); the channel is 8 bytes of internal RAM at 8n: MSC count,
// SFR pointer (offset into 100h-1FFh), two reserved bytes, then the memory
// pointer as offset and segment. When MSC runs out the source drops back to
// a vectored interrupt. Only the normal (non character search) mode.
bool Peripherals::macro_service(u32 mask) {
  u16 msr = 0;
  switch (mask) {
    case kIrqSr0: msr = 0x165; break;
    case kIrqSt0: msr = 0x166; break;
    case kIrqSr1: msr = 0x175; break;
    case kIrqSt1: msr = 0x176; break;
    case kIrqV25Tm0: msr = 0x194; break;
    case kIrqV25Tm1: msr = 0x195; break;
    case kIrqV25Tm2: msr = 0x196; break;
    case kIrqV25P0: msr = 0x144; break;
    case kIrqV25P1: msr = 0x145; break;
    case kIrqV25P2: msr = 0x146; break;
    default: return false;
  }
  const u8 ms = v25_sfr_[msr & 0xFF];
  const u8 base = u8((ms & 7) * 8);
  u8 count = cpu_.iram_byte(base);
  const u16 sfr = u16(0x100 | cpu_.iram_byte(u16(base + 1)));
  const u16 offset = cpu_.iram_word(u8(base / 2 + 2)), segment = cpu_.iram_word(u8(base / 2 + 3));
  const u32 address = ((u32(segment) << 4) + offset) & kAddrMask;
  if (ms & 0x10) bus_.write8(address, v25_read8(sfr));
  else v25_write8(sfr, bus_.read8(address));
  cpu_.set_iram_word(u8(base / 2 + 2), u16(offset + 1));
  cpu_.set_iram_byte(base, --count);
  if (count) return true;
  macro_ &= ~mask;
  return false;
}

// V25 DMA (manual chapter 9). The channel registers live in internal RAM:
// SAR at 8n, DAR at 8n+2, DARH at 8n+4, SARH at 8n+5, TC at 8n+6; the high
// bytes are address bits 19-12. Only the software-triggered memory to
// memory modes are modelled, as one block when TDMA is written.
void Peripherals::v25_dma(unsigned ch) {
  const u8 mode = u8(v25_dmam_[ch] >> 5);
  if ((v25_dmam_[ch] & 0x0C) != 0x0C || (mode != 0 && mode != 4)) return;
  const bool word = (v25_dmam_[ch] & 0x10) != 0;
  const u8 base = u8(ch * 8);
  u16 sar = cpu_.iram_word(u8(base / 2)), dar = cpu_.iram_word(u8(base / 2 + 1));
  const u32 darh = cpu_.iram_byte(u16(base + 4)), sarh = cpu_.iram_byte(u16(base + 5));
  u16 tc = cpu_.iram_word(u8(base / 2 + 3));
  const int step = word ? 2 : 1;
  do {
    const u32 s = ((sarh << 12) + sar) & kAddrMask, d = ((darh << 12) + dar) & kAddrMask;
    bus_.write8(d, bus_.read8(s));
    if (word) bus_.write8((d + 1) & kAddrMask, bus_.read8((s + 1) & kAddrMask));
    switch (v25_dmac_[ch] & 3) { case 1: sar = u16(sar + step); break; case 2: sar = u16(sar - step); break; default: break; }
    switch ((v25_dmac_[ch] >> 4) & 3) { case 1: dar = u16(dar + step); break; case 2: dar = u16(dar - step); break; default: break; }
  } while (--tc != 0);
  cpu_.set_iram_word(u8(base / 2), sar);
  cpu_.set_iram_word(u8(base / 2 + 1), dar);
  cpu_.set_iram_word(u8(base / 2 + 3), tc);
  v25_dmam_[ch] &= 0xF0;
  request(ch ? kIrqV25D1 : kIrqV25D0, u8(20 + ch));
}

// ---------------------------------------------------------------------------
// UARTs (manual chapter 7), UART mode, fixed frame time.  The transmitter is
// double-buffered: a byte written while a frame is on the wire waits in TxB.
// A received byte is shifted in over one frame once the receiver is free,
// then lands in RxB with RxBF and INTSRn.

void Peripherals::uart_write_txb(unsigned ch, u8 value, bool require_txe) {
  Uart& u = uart_[ch];
  u.txb = value;
  if (require_txe && !(u.mode & kUartmTxE)) return;
  u.status &= u8(~(kUartsTxBE | kUartsAs));
  if (u.tx_busy) {
    u.tx_pending = true;
  } else {
    u.tx_shift = value;
    u.tx_busy = true;
    u.tx_event = sched_.schedule(now() + kFrameStates, ch ? &on_uart_tx1 : &on_uart_tx0, this);
  }
}

void Peripherals::uart_write_mode(unsigned ch, u8 value) {
  Uart& u = uart_[ch];
  const bool txe_was_off = !(u.mode & kUartmTxE);
  u.mode = value;
  // Manual 7.4.2: enabling the transmitter with an empty buffer raises INTSTn.
  if (txe_was_off && (u.mode & kUartmTxE) && (u.status & kUartsTxBE) && !u.tx_busy)
    request(ch ? kIrqSt1 : kIrqSt0, ch ? kVecSt1 : kVecSt0);
  try_start_rx(ch, boundary());
}

void Peripherals::try_start_rx(unsigned ch, u64 at) {
  Uart& u = uart_[ch];
  if (u.rx_busy || (u.status & kUartsRxBF) || serial_paused_ || u.rx_queue.empty()) return;
  if (!(u.mode & kUartmRxE) && !v25()) return;
  u.rx_busy = true;
  u.rx_event = sched_.schedule(at + kFrameStates, ch ? &on_uart_rx1 : &on_uart_rx0, this);
}

void Peripherals::on_uart_tx(unsigned ch) {
  Uart& u = uart_[ch];
  u.tx_event = 0;
  const u8 sent = u.tx_shift;
  if (u.loopback) {
    u.rx_queue.push_back(sent);
  } else if (u.tx_hook) {
    u.tx_hook(sent);
  }
  if (u.tx_pending) {
    u.tx_shift = u.txb;
    u.tx_pending = false;
    u.status |= kUartsTxBE;
    u.tx_event = sched_.schedule(now() + kFrameStates, ch ? &on_uart_tx1 : &on_uart_tx0, this);
  } else {
    u.tx_busy = false;
    u.status |= kUartsTxBE | kUartsAs;
  }
  if ((u.mode & kUartmTxE) || v25()) request(ch ? kIrqSt1 : kIrqSt0, v25() ? u8(ch ? 17 : 14) : u8(ch ? kVecSt1 : kVecSt0));
  // A looped-back byte is picked up like any other arrival.
  if (u.loopback) try_start_rx(ch, now());
}

void Peripherals::on_uart_rx(unsigned ch) {
  Uart& u = uart_[ch];
  u.rx_event = 0;
  u.rx_busy = false;
  u.rxb = u.rx_queue.front();
  u.rx_queue.pop_front();
  u.status |= kUartsRxBF;
  request(ch ? kIrqSr1 : kIrqSr0, v25() ? u8(ch ? 16 : 13) : u8(ch ? kVecSr1 : kVecSr0));
}
void Peripherals::on_uart_tx0(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_uart_tx(0); }
void Peripherals::on_uart_tx1(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_uart_tx(1); }
void Peripherals::on_uart_rx0(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_uart_rx(0); }
void Peripherals::on_uart_rx1(void* self, u64, u64) { static_cast<Peripherals*>(self)->on_uart_rx(1); }

void Peripherals::receive_serial(unsigned channel, u8 value) {
  if (channel > 1) return;
  uart_[channel].rx_queue.push_back(value);
  try_start_rx(channel, boundary());
}

void Peripherals::set_serial_paused(bool paused) {
  serial_paused_ = paused;
  if (!paused) {
    try_start_rx(0, boundary());
    try_start_rx(1, boundary());
  }
}

// ---------------------------------------------------------------------------
// DMA channel 0: the firmware programs a memory-to-peripheral block and
// starts it with DMAM0 = CDh; the whole block moves at once.

void Peripherals::dma_transfer() {
  u32 src = dcm0_ - tc0_, dst = mar0_ - tc0_;
  const u32 src_end = dcm0_, dst_end = mar0_;
  dma_active_ = true;
  while (src <= src_end && dst <= dst_end) {
    dma_last_byte_ = src == src_end;
    const u8 byte = cpu_.rd8(src);
    bus_.write8(dst & kAddrMask, byte);
    ++src;
    ++dst;
  }
  dma_active_ = dma_last_byte_ = false;
}

// ---------------------------------------------------------------------------
// V55 SFR map

u8 Peripherals::sfr_read8(u32 a) {
  if (a >= kIc09 && a <= kIc37) return ic_[a - kIc09 + 9];
  switch (a) {
    case kAdcr0: return 0x00;
    case kAdcr3: return 0xA0;  // battery voltage
    case kAdm: return 0x00;
    case kIspr: return 0x00;
    case kImc: return imc_;
    case kP0: return port_read(0);
    case kP2: return port_read(2);
    case kP4: return port_read(4);
    case kP5: return port_read(5);
    case kP7: return port_read(7);
    case kP8: return port_read(8);
    case kPm0: case kPm2: case kPm4: case kPm8: case kPmc2: case kPmc4: case kPmc8: return 0x00;
    case kTmc0: return tmc0_;
    case kTmc1: return tmc1_;
    case kIntm0: return intm0_;
    case kTm3: return u8(timer_count(3));
    case kCm00: return u8(cm00_);
    case kCm10: return u8(cm10_);
    case kCm21: return u8(cm21_);
    case kCm31: return u8(cm31_);
    case kPwm: return 0x00;
    case kTxBrg0: case kRxBrg0: case kPrs0: return 0x00;
    case kUartM0: return uart_[0].mode;
    case kUartS0: return uart_[0].status;
    case kTxB0: return uart_[0].txb;
    case kRxB0:
      uart_[0].status &= u8(~kUartsRxBF);
      try_start_rx(0, boundary());
      return uart_[0].rxb;
    case kUartM1: return uart_[1].mode;
    case kUartS1: return uart_[1].status;
    case kTxB1: return uart_[1].txb;
    case kRxB1:
      uart_[1].status &= u8(~kUartsRxBF);
      try_start_rx(1, boundary());
      return uart_[1].rxb;
    case kTxBrg1: return uart_[1].brg_tx;
    case kRxBrg1: return uart_[1].brg_rx;
    case kPrs1: return uart_[1].prs;
    case kDmam0: return dmam0_;
    case kDmac0: return dmac0_;
    case kDmas: return dmas_;
    case kPwc0: case kMbc: case kRfm: case kStbc: return 0x00;
    default: return 0xFF;
  }
}

u16 Peripherals::sfr_read16(u32 a) {
  switch (a) {
    case kAdcr0: case kAdcr1: case kAdcr2: return 0x00;
    case kAdcr3: return 0xA0;
    case kMk0: case kMk1: return 0xFFFF;
    case kTmc0: return u16(tmc0_ | (tmc1_ << 8));
    case kToc0: return 0;
    case kIntm0: return intm0_;
    case kTm0: return timer_count(0);
    case kTm1: return timer_count(1);
    case kTm2: return timer_count(2);
    case kTm3: return timer_count(3);
    case kCt00: case kCt01: return 0;
    case kCm00: return cm00_;
    case kCm01: return cm01_;
    case kCt10: return 0;
    case kCm10: return cm10_;
    case kCm11: return cm11_;
    case kCm20: return 0;
    case kCm21: return cm21_;
    case kCm22: case kCm23: case kCm30: return 0;
    case kCm31: return cm31_;
    case kStc: case kStmc: return 0;
    case kTc0L: return u16(tc0_);
    case kTc0H: return u16(tc0_ >> 16);
    case kUdc0L: return u16(udc0_);
    case kUdc0H: return u16(udc0_ >> 16);
    case kDcm0L: return u16(dcm0_);
    case kDcm0H: return u16(dcm0_ >> 16);
    case kMar0L: return u16(mar0_);
    case kMar0H: return u16(mar0_ >> 16);
    case kDptc0L: return u16(dptc0_);
    case kDptc0H: return u16(dptc0_ >> 16);
    default: return u16(sfr_read8(a) | (sfr_read8(a + 1) << 8));
  }
}

void Peripherals::sfr_write8(u32 a, u8 v) {
  if (a >= kIc09 && a <= kIc37) {
    const unsigned vector = a - kIc09 + 9;
    ic_[vector] = v;
    // Bit 7 is the request flag itself: writing it arms or clears the request.
    if (const u32 mask = mask_for_vector(vector)) {
      if (v & kIcIf) pending_ |= mask;
      else pending_ &= ~mask;
    }
    update_irq();
    return;
  }
  switch (a) {
    case kImc:
      imc_ = v;
      cpu_.set_vector_base(u16(((v >> 4) & 3) * 0x100));
      return;
    case kP0: port_write(0, v); return;
    case kP2: port_write(2, v); return;
    case kP4: port_write(4, v); return;
    case kP5: port_write(5, v); return;
    case kP7: port_write(7, v); return;
    case kP8: port_write(8, v); return;
    case kTmc0: {
      // CE = 0 stops and clears the counter (manual 9.4.1); a change of the
      // prescaler takes effect from here.
      for (unsigned n = 0; n < 2; ++n) sync_timer(n, now());
      tmc0_ = v;
      if (v & kTmcACe) start_timer(0, now()); else { stop_timer(0); timer_[0].count = 0; timer_[0].presc = 0; }
      if (v & kTmcBCe) start_timer(1, now()); else { stop_timer(1); timer_[1].count = 0; timer_[1].presc = 0; }
      reschedule_timer(0);
      reschedule_timer(1);
      return;
    }
    case kTmc1: {
      for (unsigned n = 2; n < 4; ++n) sync_timer(n, now());
      tmc1_ = v;
      if (v & kTmcACe) start_timer(2, now()); else { stop_timer(2); timer_[2].count = 0; timer_[2].presc = 0; }
      if (v & kTmcBCe) start_timer(3, now()); else { stop_timer(3); timer_[3].count = 0; timer_[3].presc = 0; }
      reschedule_timer(2);
      reschedule_timer(3);
      return;
    }
    case kIntm0: intm0_ = v; return;
    case kTm3: sync_timer(3, now()); timer_[3].count = v; reschedule_timer(3); return;
    case kCm00: sync_timer(0, now()); cm00_ = v; reschedule_timer(0); return;
    case kCm01: sync_timer(0, now()); cm01_ = v; reschedule_timer(0); return;
    case kCm10: sync_timer(1, now()); cm10_ = v; reschedule_timer(1); return;
    case kCm11: sync_timer(1, now()); cm11_ = v; reschedule_timer(1); return;
    case kCm21: sync_timer(2, now()); cm21_ = v; reschedule_timer(2); return;
    case kCm31: sync_timer(3, now()); cm31_ = v; reschedule_timer(3); return;
    case kUartM0: uart_write_mode(0, v); return;
    case kUartS0: uart_[0].status = u8((uart_[0].status & ~kUartsErrMask) | (v & kUartsErrMask)); return;
    case kTxB0: uart_write_txb(0, v, true); return;
    case kTxBrg1: uart_[1].brg_tx = v; return;
    case kRxBrg1: uart_[1].brg_rx = v; return;
    case kPrs1: uart_[1].prs = v; return;
    case kUartM1: uart_write_mode(1, v); return;
    case kUartS1: uart_[1].status = u8((uart_[1].status & ~kUartsErrMask) | (v & kUartsErrMask)); return;
    case kTxB1: uart_write_txb(1, v, true); return;
    case kDmam0:
      dmam0_ = v;
      if (v == 0xCD) dma_transfer();
      return;
    case kDmac0: dmac0_ = v; return;
    case kDmas: dmas_ = v; return;
    default: return;
  }
}

void Peripherals::sfr_write16(u32 a, u16 v) {
  switch (a) {
    case kAdcr0: case kAdcr1: case kAdcr2: case kAdcr3: return;
    case kMk0: case kMk1: return;
    case kTmc0: {
      // Word access: TM0 / TM1 keep their counts when stopped, TM2 / TM3 clear.
      for (unsigned n = 0; n < 4; ++n) sync_timer(n, now());
      tmc0_ = u8(v);
      tmc1_ = u8(v >> 8);
      if (tmc0_ & kTmcACe) start_timer(0, now()); else stop_timer(0);
      if (tmc0_ & kTmcBCe) start_timer(1, now()); else stop_timer(1);
      if (tmc1_ & kTmcACe) start_timer(2, now()); else { stop_timer(2); timer_[2].count = 0; timer_[2].presc = 0; }
      if (tmc1_ & kTmcBCe) start_timer(3, now()); else { stop_timer(3); timer_[3].count = 0; timer_[3].presc = 0; }
      for (unsigned n = 0; n < 4; ++n) reschedule_timer(n);
      return;
    }
    case kToc0: return;
    case kIntm0: intm0_ = u8(v); return;
    case kTm0: case kTm1: return;
    case kTm2: sync_timer(2, now()); timer_[2].count = v; reschedule_timer(2); return;
    case kTm3: sync_timer(3, now()); timer_[3].count = v; reschedule_timer(3); return;
    case kCt00: case kCt01: return;
    case kCm00: sync_timer(0, now()); cm00_ = v; reschedule_timer(0); return;
    case kCm01: case kCt10: return;
    case kCm10: sync_timer(1, now()); cm10_ = v; reschedule_timer(1); return;
    case kCm11: case kCm20: return;
    case kCm21: sync_timer(2, now()); cm21_ = v; reschedule_timer(2); return;
    case kCm22: case kCm23: case kCm30: return;
    case kCm31: sync_timer(3, now()); cm31_ = v; reschedule_timer(3); return;
    case kStmc: return;
    case kTc0L: tc0_ = (tc0_ & 0xFFFF0000u) | v; return;
    case kTc0H: tc0_ = (tc0_ & 0x0000FFFFu) | (u32(v) << 16); return;
    case kUdc0L: udc0_ = (udc0_ & 0xFFFF0000u) | v; return;
    case kUdc0H: udc0_ = (udc0_ & 0x0000FFFFu) | (u32(v) << 16); return;
    case kDcm0L: dcm0_ = (dcm0_ & 0xFFFF0000u) | v; return;
    case kDcm0H: dcm0_ = (dcm0_ & 0x0000FFFFu) | (u32(v) << 16); return;
    case kMar0L: mar0_ = (mar0_ & 0xFFFF0000u) | v; return;
    case kMar0H: mar0_ = (mar0_ & 0x0000FFFFu) | (u32(v) << 16); return;
    case kDptc0L: dptc0_ = (dptc0_ & 0xFFFF0000u) | v; return;
    case kDptc0H: dptc0_ = (dptc0_ & 0x0000FFFFu) | (u32(v) << 16); return;
    default:
      sfr_write8(a, u8(v));
      sfr_write8(a + 1, u8(v >> 8));
      return;
  }
}

// ---------------------------------------------------------------------------
// V25 SFR map (offsets 100h-1FFh of the IDB block)

u8 Peripherals::v25_read8(u16 offset) {
  const auto irq_control = [this](u32 mask, u8 priority) {
    return u8(((pending_ & mask) ? 0x80 : 0) | ((unmasked_ & mask) ? 0 : 0x40) | ((macro_ & mask) ? 0x20 : 0) |
              ((bank_switch_ & mask) ? 0x10 : 0) | priority);
  };
  switch (offset) {
    case 0x100: return port_read(0);
    case 0x108: return u8((port_read(1) & 0xF0) | 0x0F);
    case 0x110: return port_read(2);
    case 0x138: return port_read(3);
    case 0x140: return intm_;
    case 0x160:
      uart_[0].status &= u8(~kUartsRxBF);
      try_start_rx(0, boundary());
      return uart_[0].rxb;
    case 0x162: return uart_[0].txb;
    case 0x169: return uart_[0].status;
    case 0x16A: return uart_[0].brg_tx;
    case 0x16C: return irq_control(kIrqSer0, prio_serial_[0]);
    case 0x16D: return irq_control(kIrqSr0, prio_serial_[1]);
    case 0x16E: return irq_control(kIrqSt0, prio_serial_[2]);
    case 0x170:
      uart_[1].status &= u8(~kUartsRxBF);
      try_start_rx(1, boundary());
      return uart_[1].rxb;
    case 0x172: return uart_[1].txb;
    case 0x179: return uart_[1].status;
    case 0x17A: return uart_[1].brg_tx;
    case 0x17C: return irq_control(kIrqSer1, prio_serial_[3]);
    case 0x17D: return irq_control(kIrqSr1, prio_serial_[4]);
    case 0x17E: return irq_control(kIrqSt1, prio_serial_[5]);
    case 0x14C: return irq_control(kIrqV25P0, prio_p_);
    case 0x14D: return irq_control(kIrqV25P1, 7);
    case 0x14E: return irq_control(kIrqV25P2, 7);
    case 0x180: return u8(v25_live(v25_tm_[0], timer_[0].count, v25_oneshot_mode() ? 0 : 1));
    case 0x181: return u8(v25_live(v25_tm_[0], timer_[0].count, v25_oneshot_mode() ? 0 : 1) >> 8);
    case 0x182: return u8(v25_live(v25_md0_, md0_, 0));
    case 0x183: return u8(v25_live(v25_md0_, md0_, 0) >> 8);
    case 0x188: return u8(v25_live(v25_tm_[1], timer_[1].count, 1));
    case 0x189: return u8(v25_live(v25_tm_[1], timer_[1].count, 1) >> 8);
    case 0x18A: return u8(md1_);
    case 0x18B: return u8(md1_ >> 8);
    case 0x190: return tmc0_;
    case 0x191: return tmc1_;
    case 0x1A0: return v25_dmac_[0];
    case 0x1A1: return v25_dmam_[0];
    case 0x1A2: return v25_dmac_[1];
    case 0x1A3: return v25_dmam_[1];
    case 0x1AC: return irq_control(kIrqV25D0, prio_dma_);
    case 0x1AD: return irq_control(kIrqV25D1, 7);
    case 0x1EC: return irq_control(kIrqV25Tb, 7);
    case 0x19C: return irq_control(kIrqV25Tm0, prio_tu_);
    case 0x19D: return irq_control(kIrqV25Tm1, 7);
    case 0x19E: return irq_control(kIrqV25Tm2, 7);
    case 0x1EF: return irqs_;
    case 0x1FC: return ispr_;
    case 0x1FF: return u8(idb_ >> 12);
    default: return v25_sfr_[offset & 0xFF];
  }
}

void Peripherals::v25_write8(u16 offset, u8 v) {
  const auto write_irq_control = [this, v](u32 mask, u8 vector) {
    if (v & 0x80) pending_ |= mask; else pending_ &= ~mask;
    if (v & 0x40) unmasked_ &= ~mask; else unmasked_ |= mask;
    if (v & 0x10) bank_switch_ |= mask; else bank_switch_ &= ~mask;
    if (v & 0x20) macro_ |= mask; else macro_ &= ~mask;
    ic_[vector] = v;
    update_irq();
  };
  v25_sfr_[offset & 0xFF] = v;
  switch (offset) {
    case 0x100: port_write(0, v); return;
    case 0x108: port_write(1, u8(v & 0xF0)); return;
    case 0x110: port_write(2, v); return;
    case 0x140: intm_ = u8(v & 0x55); return;
    case 0x162: uart_write_txb(0, v, false); return;
    case 0x168: uart_write_mode(0, v); return;
    case 0x169: uart_[0].status = u8((uart_[0].status & ~kUartsErrMask) | (v & kUartsErrMask)); return;
    case 0x16A: uart_[0].brg_tx = uart_[0].brg_rx = v; return;
    // As with the timer unit and INTP, a channel's priority (and so its
    // register bank) is the one in its first register, SEICn.
    case 0x16C: write_irq_control(kIrqSer0, 12); prio_serial_[0] = prio_serial_[1] = prio_serial_[2] = v & 7; return;
    case 0x16D: write_irq_control(kIrqSr0, 13); return;
    case 0x16E: write_irq_control(kIrqSt0, 14); return;
    case 0x172: uart_write_txb(1, v, false); return;
    case 0x178: uart_write_mode(1, v); return;
    case 0x179: uart_[1].status = u8((uart_[1].status & ~kUartsErrMask) | (v & kUartsErrMask)); return;
    case 0x17A: uart_[1].brg_tx = uart_[1].brg_rx = v; return;
    case 0x17C: write_irq_control(kIrqSer1, 15); prio_serial_[3] = prio_serial_[4] = prio_serial_[5] = v & 7; return;
    case 0x17D: write_irq_control(kIrqSr1, 16); return;
    case 0x17E: write_irq_control(kIrqSt1, 17); return;
    case 0x14C: write_irq_control(kIrqV25P0, 24); prio_p_ = v & 7; return;
    case 0x14D: write_irq_control(kIrqV25P1, 25); return;
    case 0x14E: write_irq_control(kIrqV25P2, 26); return;
    // a count register written while counting goes on from the new value
    case 0x180: timer_[0].count = u16((timer_[0].count & 0xFF00) | v); if (v25_tm_[0].running && v25_oneshot_mode()) v25_start_oneshot(v25_tm_[0], timer_[0].count, false); return;
    case 0x181: timer_[0].count = u16((timer_[0].count & 0x00FF) | (v << 8)); if (v25_tm_[0].running && v25_oneshot_mode()) v25_start_oneshot(v25_tm_[0], timer_[0].count, false); return;
    case 0x182: md0_ = u16((md0_ & 0xFF00) | v); if (v25_md0_.running) v25_start_oneshot(v25_md0_, md0_, true); return;
    case 0x183: md0_ = u16((md0_ & 0x00FF) | (v << 8)); if (v25_md0_.running) v25_start_oneshot(v25_md0_, md0_, true); return;
    case 0x188: timer_[1].count = u16((timer_[1].count & 0xFF00) | v); return;
    case 0x189: timer_[1].count = u16((timer_[1].count & 0x00FF) | (v << 8)); return;
    case 0x18A: md1_ = u16((md1_ & 0xFF00) | v); return;
    case 0x18B: md1_ = u16((md1_ & 0x00FF) | (v << 8)); return;
    case 0x190: {
      const bool wasOneshot = v25_oneshot_mode();
      const u8 before = tmc0_;
      tmc0_ = v;
      if (wasOneshot != v25_oneshot_mode()) {  // mode change: everything stops where it is
        v25_stop(v25_tm_[0], timer_[0].count);
        v25_stop(v25_md0_, md0_);
      }
      if (v25_oneshot_mode()) {
        if (!(v & 0x80)) v25_stop(v25_tm_[0], timer_[0].count);
        else if (!v25_tm_[0].running || !(before & 0x80)) v25_start_oneshot(v25_tm_[0], timer_[0].count, false);
        if (!(v & 0x20)) v25_stop(v25_md0_, md0_);
        else if (!v25_md0_.running || !(before & 0x20)) v25_start_oneshot(v25_md0_, md0_, true);
        if (!v25_tm_[0].running) tmc0_ &= u8(~0x80);
        if (!v25_md0_.running) tmc0_ &= u8(~0x20);
      } else {
        if (v & 0x80) v25_start_interval(0);
        else v25_stop(v25_tm_[0], timer_[0].count);
      }
      return;
    }
    case 0x191:
      tmc1_ = u8(v & 0xC0);
      if (v & 0x80) v25_start_interval(1);
      else v25_stop(v25_tm_[1], timer_[1].count);
      return;
    case 0x19C: write_irq_control(kIrqV25Tm0, 28); prio_tu_ = v & 7; return;
    case 0x19D: write_irq_control(kIrqV25Tm1, 29); return;
    case 0x19E: write_irq_control(kIrqV25Tm2, 30); return;
    case 0x1A0: v25_dmac_[0] = u8(v & 0x33); return;
    case 0x1A1: v25_dmam_[0] = v; v25_dma(0); return;
    case 0x1A2: v25_dmac_[1] = u8(v & 0x33); return;
    case 0x1A3: v25_dmam_[1] = v; v25_dma(1); return;
    case 0x1AC: write_irq_control(kIrqV25D0, 20); prio_dma_ = v & 7; return;
    case 0x1AD: write_irq_control(kIrqV25D1, 21); return;
    case 0x1EB: write_prc(v); return;
    case 0x1EC: {
      // No macro service, bank switching or priority on the time base.
      if (v & 0x80) pending_ |= kIrqV25Tb; else pending_ &= ~kIrqV25Tb;
      if (v & 0x40) unmasked_ &= ~kIrqV25Tb; else unmasked_ |= kIrqV25Tb;
      ic_[31] = u8(v & 0xC7);
      update_irq();
      return;
    }
    case 0x1FF: {
      const u32 idb = (u32(v) << 12) | 0xE00;
      if (idb != idb_) {
        unmap_window();
        idb_ = idb;
        map_window(idb_);
      }
      return;
    }
    default: return;
  }
}

u16 Peripherals::v25_read16(u16 offset) {
  switch (offset) {
    case 0x180: return v25_live(v25_tm_[0], timer_[0].count, v25_oneshot_mode() ? 0 : 1);
    case 0x182: return v25_live(v25_md0_, md0_, 0);
    case 0x188: return v25_live(v25_tm_[1], timer_[1].count, 1);
    case 0x18A: return md1_;
    default: return u16(v25_read8(offset) | (v25_read8(u16(offset + 1)) << 8));
  }
}

void Peripherals::v25_write16(u16 offset, u16 v) {
  switch (offset) {
    case 0x180: timer_[0].count = v; if (v25_tm_[0].running && v25_oneshot_mode()) v25_start_oneshot(v25_tm_[0], v, false); return;
    case 0x182: md0_ = v; if (v25_md0_.running) v25_start_oneshot(v25_md0_, v, true); return;
    case 0x188: timer_[1].count = v; return;
    case 0x18A: md1_ = v; return;
    default:
      v25_write8(offset, u8(v));
      v25_write8(u16(offset + 1), u8(v >> 8));
      return;
  }
}

}  // namespace v55
