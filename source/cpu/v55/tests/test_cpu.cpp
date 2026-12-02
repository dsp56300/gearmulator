// CPU execution tests: reset, arithmetic flags, addressing modes, segment
// overrides, jumps and calls, string operations with REP, register-bank
// switching, software interrupts, the IRAM prefix and the timing model.
#include <initializer_list>

#include "cpu/v55/machine.hpp"
#include "common/test_util.hpp"

using namespace v55;

namespace {

struct System {
  Machine m;
  explicit System(Variant v = Variant::V55) : m(v) {
    m.bus().map_ram(0x00000, 0x20000);
    m.bus().map_rom(0x80000, 0x80000);
    // Reset vector: far jump to C000:0000.
    u8* rom = m.bus().mem();
    const u8 vec[] = {0xEA, 0x00, 0x00, 0x00, 0xC0};
    for (unsigned i = 0; i < 5; ++i) rom[0xFFFF0 + i] = vec[i];
    m.reset();
  }
  Cpu& cpu() { return m.cpu(); }
  u8* mem() { return m.bus().mem(); }
  // Program bytes at C000:0000 (linear C0000h).
  void code(std::initializer_list<u8> bytes, u32 at = 0xC0000) {
    u32 a = at;
    for (u8 b : bytes) mem()[a++] = b;
    cpu().invalidate_range(at, u32(bytes.size()));
  }
  // Run the reset vector's far jump plus `n` instructions.
  void run(unsigned n) { m.run_instructions(n + 1); }
};

void test_reset() {
  System s;
  Cpu& c = s.cpu();
  CHECK_EQ(c.sreg(kPS), 0xFFFF);
  CHECK_EQ(c.ip(), 0);
  CHECK_EQ(c.pc(), 0xFFFF0u);
  CHECK_EQ(c.rb(), 15);
  CHECK(!c.ie());
  CHECK_EQ(c.psw() & 0x0FFF, 0x0002);  // IBRK set, everything else clear
  System v(Variant::V25);
  CHECK_EQ(v.cpu().rb(), 7);
  // The far jump costs one instruction.
  s.m.run_instructions(1);
  CHECK_EQ(s.cpu().pc(), 0xC0000u);
  CHECK_EQ(s.cpu().total_states(), kStatesPerInstruction);
}

void test_alu_flags() {
  System s;
  s.code({
      0xB8, 0xFF, 0x7F,        // mov aw, 7FFF
      0x05, 0x01, 0x00,        // add aw, 1     -> 8000, V S
      0xB0, 0x0F,              // mov al, 0F
      0x04, 0x01,              // add al, 1     -> 10, AC
      0x2C, 0x11,              // sub al, 11    -> FF, CY S
      0x24, 0x0F,              // and al, 0F    -> 0F, P
      0xF4,                    // hlt
  });
  s.run(2);
  CHECK_EQ(s.cpu().wreg(kAW), 0x8000);
  CHECK(s.cpu().psw() & kPswV);
  CHECK(s.cpu().psw() & kPswS);
  CHECK(!(s.cpu().psw() & kPswCy));
  s.m.run_instructions(2);
  CHECK_EQ(s.cpu().breg(kAL), 0x10);
  CHECK(s.cpu().psw() & kPswAc);
  s.m.run_instructions(1);
  CHECK_EQ(s.cpu().breg(kAL), 0xFF);
  CHECK(s.cpu().psw() & kPswCy);
  CHECK(s.cpu().psw() & kPswS);
  s.m.run_instructions(1);
  CHECK_EQ(s.cpu().breg(kAL), 0x0F);
  CHECK(s.cpu().psw() & kPswP);
  CHECK(!(s.cpu().psw() & kPswCy));
}

void test_memory_and_segments() {
  System s;
  s.code({
      0xB8, 0x00, 0x10,              // mov aw, 1000
      0x8E, 0xD8,                    // mov ds, aw           (DS0 = 1000 -> linear 10000)
      0xC7, 0x06, 0x34, 0x12, 0x78, 0x56,  // mov word [1234], 5678
      0xBB, 0x30, 0x12,              // mov bw, 1230
      0x8B, 0x47, 0x04,              // mov aw, [bw+4]       -> 5678
      0xB9, 0x00, 0x18,              // mov cw, 1800
      0x8E, 0xC1,                    // mov es, cw           (DS1 = 1800)
      0x26, 0x89, 0x06, 0x00, 0x00,  // mov es:[0000], aw    -> linear 18000
      0xBC, 0x00, 0x01,              // mov sp, 0100
      0x50,                          // push aw
      0x5A,                          // pop dw
      0xF4,
  });
  s.run(11);
  CHECK_EQ(s.mem()[0x11234], 0x78);
  CHECK_EQ(s.mem()[0x11235], 0x56);
  CHECK_EQ(s.cpu().wreg(kAW), 0x5678);
  CHECK_EQ(s.mem()[0x18000], 0x78);
  CHECK_EQ(s.cpu().wreg(kDW), 0x5678);
  CHECK_EQ(s.cpu().wreg(kSP), 0x0100);
  CHECK_EQ(s.mem()[0x00FE], 0x78);  // SS = 0
}

void test_jumps_calls_loops() {
  System s;
  s.code({
      0xB9, 0x03, 0x00,        // mov cw, 3
      0x31, 0xC0,              // xor aw, aw
      0x40,                    // inc aw          <- loop
      0xE2, 0xFD,              // loop -3
      0xE8, 0x02, 0x00,        // call +2
      0xEB, 0x03,              // jmp +3 (over the subroutine)
      0x42,                    // inc dw          <- subroutine
      0xC3,                    // ret
      0xF4,                    // (unreached)
      0x74, 0x01,              // jz +1 (not taken: aw != 0 -> Z clear after inc)
      0x43,                    // inc bw
      0xF4,
  });
  s.cpu().set_wreg(kSP, 0x200);
  s.run(2 + 6 + 1 + 2 + 1 + 1 + 1);
  CHECK_EQ(s.cpu().wreg(kAW), 3);
  CHECK_EQ(s.cpu().wreg(kCW), 0);
  CHECK_EQ(s.cpu().wreg(kDW), 1);
  CHECK_EQ(s.cpu().wreg(kBW), 1);
}

void test_string_rep() {
  System s;
  s.code({
      0xBE, 0x00, 0x00,        // mov ix, 0
      0xBF, 0x00, 0x10,        // mov iy, 1000
      0xB9, 0x04, 0x00,        // mov cw, 4
      0xFC,                    // cld
      0xF3, 0xA4,              // rep movsb      (DS0 = DS1 = 0)
      0xBF, 0x00, 0x10,        // mov iy, 1000
      0xB9, 0x10, 0x00,        // mov cw, 10
      0xB0, 0x03,              // mov al, 3
      0xF2, 0xAE,              // repne scasb    -> stops after the match at 1002
      0xF4,
  });
  for (unsigned i = 0; i < 4; ++i) s.mem()[i] = u8(1 + i);
  s.run(5);
  CHECK_EQ(s.mem()[0x1000], 1);
  CHECK_EQ(s.mem()[0x1003], 4);
  CHECK_EQ(s.cpu().wreg(kCW), 0);
  CHECK_EQ(s.cpu().wreg(kIX), 4);
  s.m.run_instructions(4);
  CHECK_EQ(s.cpu().wreg(kIY), 0x1003);
  CHECK_EQ(s.cpu().wreg(kCW), 0x10 - 3);
  CHECK(s.cpu().psw() & kPswZ);
  // The whole REP loop was one instruction's worth of states.
  CHECK_EQ(s.cpu().total_states(), (1 + 9) * kStatesPerInstruction);
}

void test_shift_mul_div() {
  System s;
  s.code({
      0xB0, 0x81,              // mov al, 81
      0xD0, 0xC0,              // rol al, 1      -> 03, CY
      0xB8, 0x34, 0x12,        // mov aw, 1234
      0xB1, 0x04,              // mov cl, 4
      0xD3, 0xE0,              // shl aw, cl     -> 2340, CY (bit 12 of 1234 = 1)
      0xB8, 0x10, 0x00,        // mov aw, 10
      0xBB, 0x03, 0x00,        // mov bw, 3
      0xF7, 0xE3,              // mulu bw        -> aw = 30, dw = 0
      0xB8, 0x07, 0x00,        // mov aw, 7
      0xB3, 0x02,              // mov bl, 2
      0xF6, 0xF3,              // divu bl        -> al = 3, ah = 1
      0x6B, 0xC0, 0xFE,        // imul aw, aw, -2 -> 0103 * -2 = FDFA
      0xF4,
  });
  s.run(2);
  CHECK_EQ(s.cpu().breg(kAL), 0x03);
  CHECK(s.cpu().psw() & kPswCy);
  s.m.run_instructions(3);
  CHECK_EQ(s.cpu().wreg(kAW), 0x2340);
  CHECK(s.cpu().psw() & kPswCy);
  s.m.run_instructions(3);
  CHECK_EQ(s.cpu().wreg(kAW), 0x30);
  CHECK_EQ(s.cpu().wreg(kDW), 0);
  s.m.run_instructions(3);
  CHECK_EQ(s.cpu().breg(kAL), 3);
  CHECK_EQ(s.cpu().breg(kAH), 1);
  s.m.run_instructions(1);
  CHECK_EQ(s.cpu().wreg(kAW), 0xFDFA);
}

void test_software_interrupt() {
  System s;
  // Vector 0x21 at 0084h -> C100:0000; the handler increments bw and IRETs.
  s.mem()[0x84] = 0x00; s.mem()[0x85] = 0x00; s.mem()[0x86] = 0x00; s.mem()[0x87] = 0xC1;
  s.code({0x43, 0xCF}, 0xC1000);  // inc bw; iret
  s.code({
      0xBC, 0x00, 0x02,        // mov sp, 200
      0xFB,                    // ei
      0xCD, 0x21,              // int 21
      0x40,                    // inc aw
      0xF4,
  });
  s.run(3);
  CHECK_EQ(s.cpu().pc(), 0xC1000u);
  CHECK(!s.cpu().ie());
  CHECK_EQ(s.cpu().wreg(kSP), 0x200 - 6);
  s.m.run_instructions(3);
  CHECK_EQ(s.cpu().wreg(kBW), 1);
  CHECK_EQ(s.cpu().wreg(kAW), 1);
  CHECK(s.cpu().ie());
  CHECK_EQ(s.cpu().wreg(kSP), 0x200);
}

void test_bank_switch() {
  System s;
  // BRKCS to bank 3 whose vector PC points at C200:0000 (PS of bank 3 = C200).
  s.cpu().set_iram_word(u8(3 * 16 + kVectorPc), 0x0000);
  s.cpu().set_iram_word(u8(3 * 16 + kPS), 0xC200);
  s.code({0x41, 0x0F, 0x91}, 0xC2000);  // inc cw; retrbi
  s.code({
      0xBB, 0x03, 0x00,        // mov bw, 3
      0x0F, 0x2D, 0xC3,        // brkcs bw
      0x40,                    // inc aw
      0xF4,
  });
  s.run(2);
  CHECK_EQ(s.cpu().rb(), 3);
  CHECK_EQ(s.cpu().pc(), 0xC2000u);
  CHECK_EQ(s.cpu().wreg(kPcSave), 6);
  CHECK_EQ(s.cpu().wreg(kPswSave) >> 12, 15);
  s.m.run_instructions(2);
  CHECK_EQ(s.cpu().rb(), 15);
  CHECK_EQ(s.cpu().pc(), 0xC0006u);
  s.m.run_instructions(1);
  CHECK_EQ(s.cpu().wreg(kAW), 1);
  CHECK_EQ(s.cpu().iram_word(u8(3 * 16 + kCW)), 1);
}

void test_iram_prefix() {
  System s;
  s.code({
      0xF1, 0xC7, 0x06, 0x1E, 0x00, 0x34, 0x12,  // iram: mov word [001E], 1234 -> register file word 0Fh (bank 0 AW)
      0xF4,
  });
  s.run(1);
  CHECK_EQ(s.cpu().iram_word(0x0F), 0x1234);
  CHECK_EQ(s.mem()[0x1E], 0);
}

void test_v25_idb_and_wrap() {
  // The old core's V25 test: a DS address crossing 1 MiB wraps, and IDB
  // relocates the SFR window where P2 stays accessible.
  Machine m(Variant::V25);
  m.bus().map_ram(0x00000, 0x8000);
  m.bus().map_rom(0xC0000, 0x40000);
  u8* mem = m.bus().mem();
  const u8 vec[] = {0xEA, 0x00, 0x00, 0x00, 0xC0};
  for (unsigned i = 0; i < 5; ++i) mem[0xFFFF0 + i] = vec[i];
  const u8 program[] = {
      0xB8, 0x00, 0xF8, 0x8E, 0xD8, 0xC7, 0x06, 0x06, 0x84, 0x55, 0x55,
      0xB8, 0xFF, 0xFF, 0x8E, 0xC0, 0x26, 0xC6, 0x06, 0x0F, 0x00, 0x40,
      0xB8, 0xF0, 0x40, 0x8E, 0xC0, 0x26, 0xC6, 0x06, 0x10, 0x00, 0x03, 0xF4,
  };
  for (unsigned i = 0; i < sizeof program; ++i) mem[0xC0000 + i] = program[i];
  int written_port = -1;
  u8 written_value = 0;
  m.periph().set_port_write_hook([&](unsigned port, u8 value) { written_port = int(port); written_value = value; });
  m.reset();
  m.run_instructions(12);
  CHECK_EQ(mem[0x0406], 0x55);
  CHECK_EQ(mem[0x0407], 0x55);
  CHECK_EQ(written_port, 2);
  CHECK_EQ(written_value, 3);
  CHECK_EQ(m.periph().idb(), 0x40E00u);
  CHECK(m.cpu().halted());
}

}  // namespace

int main() {
  test_reset();
  test_alu_flags();
  test_memory_and_segments();
  test_jumps_calls_loops();
  test_string_rep();
  test_shift_mul_div();
  test_software_interrupt();
  test_bank_switch();
  test_iram_prefix();
  test_v25_idb_and_wrap();
  return test::finish("v55 cpu");
}
