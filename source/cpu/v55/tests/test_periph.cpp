// Peripheral tests: the interrupt controller (INTP requests, masks,
// priorities, in-service levels, bank switching), the UARTs, the timers and
// the DMA block copy.
#include <initializer_list>

#include "cpu/v55/machine.hpp"
#include "common/test_util.hpp"

using namespace v55;

namespace {

constexpr u32 kIc = 0xFFEC9 - 9;  // IC(n) address
constexpr u32 kImc = 0xFFEC5, kTmc1 = 0xFFF31, kCm21 = 0xFFF5A, kTm2 = 0xFFF44;
constexpr u32 kUartM0 = 0xFFF73, kUartS0 = 0xFFF74, kTxB0 = 0xFFF75, kRxB0 = 0xFFF76;

struct System {
  Machine m;
  System() : m(Variant::V55) {
    m.bus().map_ram(0x00000, 0x20000);
    m.bus().map_rom(0x80000, 0x80000);
    u8* rom = m.bus().mem();
    const u8 vec[] = {0xEA, 0x00, 0x00, 0x00, 0xC0};
    for (unsigned i = 0; i < 5; ++i) rom[0xFFFF0 + i] = vec[i];
    m.reset();
  }
  u8* mem() { return m.bus().mem(); }
  void code(std::initializer_list<u8> bytes, u32 at = 0xC0000) {
    u32 a = at;
    for (u8 b : bytes) mem()[a++] = b;
    m.cpu().invalidate_range(at, u32(bytes.size()));
  }
  void vector(unsigned n, u16 seg, u16 off) {
    mem()[n * 4] = u8(off); mem()[n * 4 + 1] = u8(off >> 8);
    mem()[n * 4 + 2] = u8(seg); mem()[n * 4 + 3] = u8(seg >> 8);
  }
  // Main program: enable interrupts and spin.
  void spin() {
    code({0xBC, 0x00, 0x02, 0xFB, 0x40, 0xEB, 0xFD});  // mov sp,200; ei; inc aw; jmp -3
    m.run_instructions(3);
  }
  u8 sfr(u32 a) { return m.bus().read8(a); }
  void sfr(u32 a, u8 v) { m.bus().write8(a, v); }
};

void test_intp_vectored() {
  System s;
  s.vector(kVecIntP1, 0xC100, 0x0000);
  s.vector(kVecIntP0, 0xC100, 0x0000);
  s.code({0x43, 0xCF}, 0xC1000);  // inc bw; iret
  s.spin();
  s.m.periph().request_intp(1);
  s.m.run_instructions(1);
  // Masked at reset: pending but not taken.
  CHECK_EQ(s.m.cpu().wreg(kBW), 0);
  CHECK(s.m.periph().pending() & kIrqIntP1);
  // Bit 7 of an IC register is the request flag: writing the register
  // without it drops the request, so keep it.
  s.sfr(kIc + kVecIntP1, 0x82);  // unmask, priority 2
  s.m.run_instructions(1);
  CHECK_EQ(s.m.cpu().pc(), 0xC1000u + 1);  // handler entered (0 states), inc bw done
  CHECK_EQ(s.m.cpu().wreg(kBW), 1);
  CHECK(!(s.m.periph().pending() & kIrqIntP1));
  CHECK_EQ(s.m.periph().ispr(), 1u << 2);
  s.m.run_instructions(1);  // iret
  CHECK(s.m.cpu().ie());
  // Without FINT the level stays in service: a second request of the same
  // priority is not taken.
  s.m.periph().request_intp(1);
  s.m.run_instructions(2);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1);
  s.code({0x0F, 0x92, 0x43, 0xCF}, 0xC1000);  // fint; inc bw; iret
  s.sfr(kIc + kVecIntP0, 0x00);  // priority 0 preempts
  s.m.periph().request_intp(0);
  s.m.run_instructions(1);
  CHECK_EQ(s.m.cpu().pc(), 0xC1000u + 2);
}

void test_bank_switching_interrupt() {
  System s;
  // IC = bank switching mode; the vector's offset byte names bank 5.
  s.vector(kVecIntP0, 0x0000, 0x0005);
  s.m.cpu().set_iram_word(u8(5 * 16 + kVectorPc), 0x0000);
  s.m.cpu().set_iram_word(u8(5 * 16 + kPS), 0xC300);
  s.code({0x41, 0x0F, 0x92, 0x0F, 0x91}, 0xC3000);  // inc cw; fint; retrbi
  s.spin();
  s.sfr(kIc + kVecIntP0, 0x10);
  s.m.periph().request_intp(0);
  s.m.run_instructions(1);
  CHECK_EQ(s.m.cpu().rb(), 5);
  CHECK_EQ(s.m.cpu().iram_word(u8(5 * 16 + kCW)), 1);
  s.m.run_instructions(2);
  CHECK_EQ(s.m.cpu().rb(), 15);
  CHECK(s.m.cpu().ie());
  CHECK_EQ(s.m.periph().ispr(), 0);
}

void test_uart() {
  System s;
  s.vector(kVecSt0, 0xC100, 0x0000);
  s.vector(kVecSr0, 0xC100, 0x0010);
  s.code({0x0F, 0x92, 0x43, 0xCF}, 0xC1000);          // INTST0: fint; inc bw; iret
  s.code({0x0F, 0x92, 0x8A, 0x16, 0x76, 0xFF, 0xCF}, 0xC1010);  // INTSR0: fint; mov dl, [FF76] (RxB0, DS0 = F000); iret
  s.spin();
  s.m.cpu().set_sreg(kDS0, 0xF000);
  std::vector<u8> sent;
  s.m.periph().set_serial_tx_hook(0, [&](u8 b) { sent.push_back(b); });
  s.sfr(kIc + kVecSt0, 0x01);
  s.sfr(kIc + kVecSr0, 0x01);
  s.sfr(kUartM0, 0xC0);  // TxE | RxE: enabling the transmitter with an empty buffer raises INTST0
  s.m.run_instructions(3);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1);
  s.sfr(kTxB0, 0x5A);
  CHECK(!(s.sfr(kUartS0) & 0x20));  // TxBE clear
  s.m.run_instructions(158);
  CHECK(sent.empty());
  s.m.run_instructions(4);
  CHECK_EQ(sent.size(), 1u);
  CHECK_EQ(sent[0], 0x5A);
  CHECK(s.sfr(kUartS0) & 0x20);
  CHECK_EQ(s.m.cpu().wreg(kBW), 2);
  // Receive: the byte lands after one frame and INTSR0 reads it.
  s.m.periph().receive_serial(0, 0xA5);
  s.m.run_instructions(163);
  CHECK_EQ(s.m.cpu().breg(kDL), 0xA5);
  CHECK(!(s.sfr(kUartS0) & 0x10));  // RxBF cleared by the read
}

void test_timer_interval() {
  System s;
  s.vector(kVecCm21, 0xC100, 0x0000);
  s.code({0x0F, 0x92, 0x43, 0xCF}, 0xC1000);  // fint; inc bw; iret
  s.spin();
  s.sfr(kIc + kVecCm21, 0x01);
  s.m.bus().write16(kCm21, 9);   // period (CM + 1) = 10 count clocks of 8 states = 80 states = 4 instructions
  s.sfr(kTmc1, 0x08);           // TM2 CE, PRM = /8
  s.m.run_instructions(3);
  CHECK_EQ(s.m.cpu().wreg(kBW), 0);
  s.m.run_instructions(3);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1);
  // Each period is 4 instructions; the handler takes 3 of them.
  s.m.run_instructions(40);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1 + 10);
  // The counter reads its live value.
  CHECK(s.m.bus().read16(kTm2) < 10);
  s.sfr(kTmc1, 0x00);  // CE = 0 stops and clears
  CHECK_EQ(s.m.bus().read16(kTm2), 0);
  s.m.run_instructions(40);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1 + 10);
}

void test_dma_copy() {
  System s;
  s.spin();
  for (unsigned i = 0; i < 8; ++i) s.mem()[0x1000 + i] = u8(0x10 + i);
  s.m.bus().write16(0xFFF80, 7);       // TC0 = 7 (bytes - 1)
  s.m.bus().write16(0xFFF82, 0);
  s.m.bus().write16(0xFFF8C, 0x1007);  // DCM0 = source end
  s.m.bus().write16(0xFFF8E, 0);
  s.m.bus().write16(0xFFF90, 0x2007);  // MAR0 = destination end
  s.m.bus().write16(0xFFF92, 0);
  s.sfr(0xFFF9C, 0xCD);                // start
  for (unsigned i = 0; i < 8; ++i) CHECK_EQ(s.mem()[0x2000 + i], 0x10 + i);
  CHECK(!s.m.periph().dma_active());
}

void test_vector_base() {
  System s;
  // IMC V1:V0 = 01 moves the on-chip vectors to 0100h.
  s.mem()[0x100 + kVecIntP2 * 4] = 0x00; s.mem()[0x101 + kVecIntP2 * 4] = 0x00;
  s.mem()[0x102 + kVecIntP2 * 4] = 0x00; s.mem()[0x103 + kVecIntP2 * 4] = 0xC1;
  s.code({0x43, 0xCF}, 0xC1000);
  s.spin();
  s.sfr(kImc, 0x90);
  s.sfr(kIc + kVecIntP2, 0x00);
  s.m.periph().request_intp(2);
  s.m.run_instructions(1);
  CHECK_EQ(s.m.cpu().wreg(kBW), 1);
}

void test_v25_timer0_oneshot() {
  // V25 timer 0 in one-shot mode (MOD0 = 1): TS0 starts TM0 and MS0 starts
  // MD0, each counting down from its own value at fCLK/12 (or /128), reading
  // back the count on the way, raising INTTU0 / INTTU1 at 0 and clearing its
  // start bit. A new TS0 write restarts TM0 (one firmware's panel tick works
  // this way); writing a start bit that is already set changes nothing.
  Machine m(Variant::V25);
  m.bus().map_ram(0x00000, 0x8000);
  m.bus().map_rom(0xC0000, 0x40000);
  u8* mem = m.bus().mem();
  const u8 vec[] = {0xEA, 0x00, 0x00, 0x00, 0xC0};
  for (unsigned i = 0; i < 5; ++i) mem[0xFFFF0 + i] = vec[i];
  mem[0xC0000] = 0xEB; mem[0xC0001] = 0xFE;  // br $
  m.reset();
  m.run_instructions(1);
  // SFRs at FFF00h after reset. TCLK0 = MCLK0 = 0: a count every 12 peripheral
  // clocks of 8 states, so TM0 = 10 runs out after 960 states and MD0 = 20
  // after 1920.
  constexpr u32 kTm0 = 0xFFF80, kMd0 = 0xFFF82, kTmc0 = 0xFFF90, kTmic0 = 0xFFF9C, kTmic1 = 0xFFF9D;
  m.bus().write16(kTm0, 10);
  m.bus().write16(kMd0, 20);
  m.bus().write8(kTmc0, 0x81);  // TS0 only: MD0 does not start
  u64 start = m.now();
  const auto run_until = [&](u32 mask) {
    while (!(m.periph().pending() & mask) && m.now() < start + 10000) m.run_instructions(1);
    return m.now() - start;
  };
  m.run_instructions(10);
  CHECK(m.bus().read16(kTm0) < 10);  // counting down, readable
  CHECK_EQ(m.bus().read16(kMd0), 20u);
  const u64 tm = run_until(kIrqV25Tm0);
  CHECK(tm >= 960 && tm < 960 + 2 * kStatesPerInstruction);
  CHECK_EQ(m.bus().read16(kTm0), 0u);
  CHECK_EQ(m.bus().read8(kTmc0) & 0x80, 0u);  // TS0 cleared at the end
  CHECK(!(m.periph().pending() & kIrqV25Tm1));
  // MS0 starts MD0; writing TS0 = 1 again while MD0 counts changes nothing.
  m.bus().write8(kTmic0, 0x47);
  m.bus().write8(kTmc0, 0x21);
  start = m.now();
  m.run_instructions(20);
  m.bus().write8(kTmc0, 0xA1);
  const u64 md = run_until(kIrqV25Tm1);
  CHECK(md >= 1920 && md < 1920 + 3 * kStatesPerInstruction);
  CHECK_EQ(m.bus().read8(kTmc0) & 0x20, 0u);
  // Both stopped: with the requests dropped, nothing comes back.
  m.bus().write8(kTmic0, 0x47);
  m.bus().write8(kTmic1, 0x47);
  start = m.now();
  CHECK_EQ(run_until(kIrqV25Tm0 | kIrqV25Tm1), 10000u);
  // TS0 again restarts TM0 from its new value; MS0 = 0 leaves MD0 alone.
  m.bus().write16(kTm0, 5);
  m.bus().write8(kTmc0, 0x81);
  start = m.now();
  const u64 again = run_until(kIrqV25Tm0);
  CHECK(again >= 480 && again < 480 + 2 * kStatesPerInstruction);
  CHECK(!(m.periph().pending() & kIrqV25Tm1));
}

}  // namespace

int main() {
  test_intp_vectored();
  test_bank_switching_interrupt();
  test_uart();
  test_timer_interval();
  test_v25_timer0_oneshot();
  test_dma_copy();
  test_vector_base();
  return test::finish("v55 periph");
}
