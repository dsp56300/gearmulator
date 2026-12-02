// On-chip peripheral block of the V55-PI and the V25: interrupt controller,
// timer unit, the two UARTs, the DMA channel used by the boards, the ports
// and the SFR window that exposes them.
//
// Modelled to the depth the firmware in this tree exercises: UART mode only (no
// clocked serial), a fixed frame time instead of the baud-rate generators,
// DMA as an immediate block copy (on the V25 the software-triggered memory to
// memory modes), the V25 time base and macro service in its normal mode, no
// A/D converter, no PWM, no watchdog.  Every timed
// unit keeps one scheduler event for its next observable transition; nothing
// is polled per instruction.
//
// Time base: the fixed-states-per-instruction model of the core (types.hpp).
// A unit started by an SFR write counts from the start of the writing
// instruction; a unit that the hardware polls (a receiver waiting for a
// byte) starts at the boundary after the instruction that enabled it.
#pragma once
#include <array>
#include <deque>
#include <functional>

#include "common/sched.hpp"
#include "cpu/v55/bus.hpp"
#include "cpu/v55/cpu.hpp"

namespace v55 {

class Peripherals final : public SfrBlock {
 public:
  using ByteHook = std::function<void(u8)>;
  using PortReadHook = std::function<u8(unsigned port)>;
  using PortWriteHook = std::function<void(unsigned port, u8 value)>;

  Peripherals(emu::Scheduler& sched, Cpu& cpu, Bus& bus);
  ~Peripherals() override;

  // (Re)install the SFR window on the bus: after the board mapped its ROM /
  // RAM, so the lines the window overlays can be handed back on relocation.
  void install();
  void uninstall();

  // --- SfrBlock ---------------------------------------------------------------
  void reset_sfrs() override;
  bool arbitrate(Interrupt& out, bool ie) const override;
  void acknowledge(const Interrupt& irq) override;
  void fint() override;

  // --- interrupt requests --------------------------------------------------------
  // External interrupt inputs INTP0..INTP5 (edge: one request per call).
  void request_intp(unsigned index);
  void request_nmi();
  u32 pending() const { return pending_; }
  u8 ic(unsigned vector) const { return ic_[vector & 63]; }
  u8 ispr() const { return ispr_; }

  // --- serial -------------------------------------------------------------------------
  // A byte arriving on channel 0 (MIDI) or 1; queued until the receiver is free.
  void receive_serial(unsigned channel, u8 value);
  void set_serial_tx_hook(unsigned channel, ByteHook h) { if (channel < 2) uart_[channel].tx_hook = std::move(h); }
  // Transmitted bytes re-enter the receiver (the service jig's loopback plug).
  void set_serial_loopback(unsigned channel, bool enabled) { if (channel < 2) uart_[channel].loopback = enabled; }
  // Hold incoming bytes in the queue (a fast-boot that must not see MIDI).
  void set_serial_paused(bool paused);
  bool serial_paused() const { return serial_paused_; }
  size_t serial_rx_queued(unsigned channel) const { return channel < 2 ? uart_[channel].rx_queue.size() : 0; }
  bool serial_tx_busy(unsigned channel) const { return channel < 2 && uart_[channel].tx_busy; }

  // --- ports ---------------------------------------------------------------------------
  // Port reads go to the hook when set, else to the input latch; writes go to
  // the hook and the output latch.
  void set_port_read_hook(PortReadHook h) { port_read_ = std::move(h); }
  void set_port_write_hook(PortWriteHook h) { port_write_ = std::move(h); }
  void set_port_input(unsigned port, u8 value) { if (port < 9) port_input_[port] = value; }
  u8 port_output(unsigned port) const { return port < 9 ? port_output_[port] : u8(0xFF); }

  // --- DMA -------------------------------------------------------------------------------
  // True while the DMA channel writes a block, except for its last byte (the
  // boards' peripherals distinguish the two).
  bool dma_writing() const { return dma_active_ && !dma_last_byte_; }
  bool dma_active() const { return dma_active_; }

  // --- timers (for the boards' diagnostics) ---------------------------------------------
  u8 timer_control(unsigned unit) const { return unit ? tmc1_ : tmc0_; }
  u16 timer_mode(unsigned unit) const { return unit ? md1_ : md0_; }  // V25 MD0 / MD1
  u16 timer_count(unsigned n);                                          // TM0..TM3, synchronised
  u16 compare(unsigned n) const;                                        // CM00, CM01, CM10, CM11, CM21, CM31

  // The V25's relocatable internal RAM / SFR block base (IDB).
  u32 idb() const { return idb_; }

 private:
  static constexpr u32 kFrameStates = 3200;  // one UART frame, in states
  struct Window final : emu::DeviceLE {
    explicit Window(Peripherals& p) : p(p) {}
    u8 read8(u32 a) override { return p.window_read8(a); }
    void write8(u32 a, u8 v) override { p.window_write8(a, v); }
    u16 read16(u32 a) override { return p.window_read16(a); }
    void write16(u32 a, u16 v) override { p.window_write16(a, v); }
    Peripherals& p;
  };

  bool v25() const { return cpu_.variant() == Variant::V25; }
  u64 now() const { return cpu_.now(); }
  // The boundary after the current instruction (or now, between instructions).
  u64 boundary() const { return cpu_.now() + (cpu_.in_slice() ? kStatesPerInstruction : 0); }
  void update_irq() { cpu_.reeval_irq(); }
  void request(u32 mask, u8 vector);

  // window
  void map_window(u32 base);
  void unmap_window();
  u8 window_read8(u32 a);
  void window_write8(u32 a, u8 v);
  u16 window_read16(u32 a);
  void window_write16(u32 a, u16 v);
  u8 forward_read8(u32 a);
  void forward_write8(u32 a, u8 v);
  bool in_block(u32 a) const;
  u8 sfr_read8(u32 a);
  void sfr_write8(u32 a, u8 v);
  u16 sfr_read16(u32 a);
  void sfr_write16(u32 a, u16 v);
  u8 v25_read8(u16 offset);
  void v25_write8(u16 offset, u8 v);
  u16 v25_read16(u16 offset);
  void v25_write16(u16 offset, u16 v);
  u8 port_read(unsigned port);
  void port_write(unsigned port, u8 v);

  // timers
  struct Timer {
    u16 count = 0;
    u8 presc = 0;         // clocks not yet turned into a count clock
    u64 synced = 0;       // state time of `count`
    bool running = false;
    emu::Scheduler::EventId event = 0;
  };
  void sync_timer(unsigned n, u64 t);
  void reschedule_timer(unsigned n);
  void start_timer(unsigned n, u64 t);
  void stop_timer(unsigned n);
  void timer_match(unsigned n, unsigned which);
  unsigned timer_divider(unsigned n) const;
  static void on_timer0(void* self, u64, u64);
  static void on_timer1(void* self, u64, u64);
  static void on_timer2(void* self, u64, u64);
  static void on_timer3(void* self, u64, u64);
  void on_timer(unsigned n);
  // V25 timer unit (hardware manual chapter 9)
  struct V25Count {    // one register counting down: TMn in interval mode, TM0 or MD0 in one-shot mode
    bool running = false;
    u64 start = 0;     // state time the count began
    u64 unit = 1;      // states per count clock
    u16 from = 0;      // the value it counts down from
    emu::Scheduler::EventId event = 0;
  };
  u64 v25_unit(unsigned n, bool md) const;
  bool v25_oneshot_mode() const { return (tmc0_ & 3) == 1; }
  void v25_start_interval(unsigned n);
  void v25_start_oneshot(V25Count& c, u16 from, bool md);
  void v25_stop(V25Count& c, u16& reg);
  u16 v25_live(const V25Count& c, u16 reg, u16 reload) const;
  void reschedule_v25_timer(unsigned n);
  void on_v25_timer(unsigned n);
  static void on_v25_timer0(void* self, u64, u64);
  static void on_v25_timer1(void* self, u64, u64);
  static void on_v25_oneshot_tm0(void* self, u64, u64);
  static void on_v25_oneshot_md0(void* self, u64, u64);
  // V25 time base and DMA
  void write_prc(u8 v);
  void reschedule_time_base();
  static void on_time_base(void* self, u64, u64);
  void v25_dma(unsigned ch);
  bool macro_service(u32 mask);

  // serial
  struct Uart {
    u8 mode = 0;
    u8 status = 0x20;
    u8 txb = 0, tx_shift = 0, rxb = 0;
    u8 brg_tx = 0, brg_rx = 0, prs = 0;
    bool tx_pending = false, tx_busy = false, rx_busy = false, loopback = false;
    std::deque<u8> rx_queue;
    emu::Scheduler::EventId tx_event = 0, rx_event = 0;
    ByteHook tx_hook;
  };
  void uart_write_txb(unsigned ch, u8 value, bool require_txe);
  void uart_write_mode(unsigned ch, u8 value);
  void try_start_rx(unsigned ch, u64 at);
  void on_uart_tx(unsigned ch);
  void on_uart_rx(unsigned ch);
  static void on_uart_tx0(void* self, u64, u64);
  static void on_uart_tx1(void* self, u64, u64);
  static void on_uart_rx0(void* self, u64, u64);
  static void on_uart_rx1(void* self, u64, u64);

  void dma_transfer();
  void cancel(emu::Scheduler::EventId& e) { if (e) { sched_.cancel(e); e = 0; } }

  emu::Scheduler& sched_;
  Cpu& cpu_;
  Bus& bus_;
  Window window_{*this};
  bool installed_ = false;
  u32 window_base_ = 0;
  std::array<Bus::LineState, 4> saved_lines_{};
  bool tail_mapped_ = false;                 // V25: the line holding FFFFFh when the block is elsewhere
  Bus::LineState saved_tail_{};

  // interrupt controller
  u32 pending_ = 0;
  std::array<u8, 64> ic_{};
  u8 imc_ = 0x80;
  u8 ispr_ = 0;
  u8 irqs_ = 0;      // V25: last acknowledged vector
  u8 intm0_ = 0;     // V55 INTM0
  u8 intm_ = 0;      // V25 INTM
  // V25
  u32 idb_ = 0xFFE00;
  bool ram_enabled_ = true;
  std::array<u8, 256> v25_sfr_{};
  u16 md0_ = 0, md1_ = 0;
  V25Count v25_tm_[2], v25_md0_;   // TM0 / TM1 (interval, or TM0 one-shot) and MD0 (one-shot)
  u32 unmasked_ = 0, bank_switch_ = 0, macro_ = 0;
  u8 prio_tu_ = 7, prio_p_ = 7, prio_dma_ = 7;
  std::array<u8, 6> prio_serial_{{7, 7, 7, 7, 7, 7}};
  // PRC: peripheral clock divider and time base interval, in states
  u32 pck_ = 8;
  u32 time_base_ = 1u << 20;
  u64 time_base_start_ = 0;
  emu::Scheduler::EventId time_base_event_ = 0;
  std::array<u8, 2> v25_dmac_{}, v25_dmam_{};

  // timers
  u8 tmc0_ = 0, tmc1_ = 0;
  std::array<Timer, 4> timer_{};
  u16 cm00_ = 0, cm01_ = 0, cm10_ = 0, cm11_ = 0, cm21_ = 0, cm31_ = 0;

  // serial
  std::array<Uart, 2> uart_{};
  bool serial_paused_ = false;

  // DMA
  u32 tc0_ = 0, udc0_ = 0, dcm0_ = 0, mar0_ = 0, dptc0_ = 0;
  u8 dmam0_ = 0xE0, dmac0_ = 0, dmas_ = 0;
  bool dma_active_ = false, dma_last_byte_ = false;

  // ports
  PortReadHook port_read_;
  PortWriteHook port_write_;
  std::array<u8, 9> port_input_{};
  std::array<u8, 9> port_output_{};
};

}  // namespace v55
