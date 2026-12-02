// Machine: bus + CPU + scheduler + on-chip peripherals for one V55-PI or
// V25.  The board maps its RAM, ROM and I/O on the bus (RAM and ROM into the
// flat memory, peripherals as devices) and drives the pins of the peripheral
// block; run() advances time in slices bounded by the next scheduled event.
//
// Call reset() after mapping: it (re)installs the on-chip SFR window over
// whatever the board put at FFE00h-FFFFFh, so the reset vector at FFFF0h
// keeps reading from the ROM underneath.
#pragma once
#include <algorithm>

#include "common/sched.hpp"
#include "cpu/v55/bus.hpp"
#include "cpu/v55/cpu.hpp"
#include "cpu/v55/periph.hpp"

namespace v55 {

class Machine final {
 public:
  explicit Machine(Variant variant) : cpu_(bus_, variant), periph_(sched_, cpu_, bus_) {
    sched_.set_earlier_hook([](void* c, u64 when) { static_cast<Cpu*>(c)->cut_slice(when); }, &cpu_);
  }

  Bus& bus() { return bus_; }
  const Bus& bus() const { return bus_; }
  Cpu& cpu() { return cpu_; }
  const Cpu& cpu() const { return cpu_; }
  emu::Scheduler& sched() { return sched_; }
  Peripherals& periph() { return periph_; }
  const Peripherals& periph() const { return periph_; }
  Variant variant() const { return cpu_.variant(); }

  // Current time in states.
  u64 now() const { return cpu_.total_states(); }

  // External reset: CPU and SFRs to their reset image, SFR window installed.
  void reset() {
    periph_.install();
    cpu_.reset();
  }

  // Advance the machine by at least `states`, honouring every scheduled
  // event.  Returns the number of states actually elapsed.
  u64 run(u64 states) {
    const u64 start = now();
    const u64 end = start + states;
    while (now() < end) {
      sched_.run_due(now());
      cpu_.poll();
      const u64 next = std::min(sched_.next_time(), end);
      const u64 want = next > now() ? next - now() : 1;
      cpu_.run(want);
    }
    sched_.run_due(now());
    cpu_.poll();
    return now() - start;
  }
  // Exactly `count` instructions (interrupt entries included in the one
  // they precede), for harnesses that step the old way.
  u64 run_instructions(u64 count) { return run(count * kStatesPerInstruction); }

 private:
  Bus bus_;
  Cpu cpu_;
  emu::Scheduler sched_;
  Peripherals periph_;
};

}  // namespace v55
