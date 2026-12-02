// Pre-decoded instruction cells: one 16-byte Cell per guest code byte,
// keyed by the linear (20-bit) address of the instruction's first byte,
// prefixes included.
#pragma once
#include "common/cells.hpp"
#include "cpu/v55/types.hpp"

namespace v55 {

class Cpu;
struct Cell;
using Handler = const Cell* (*)(Cpu&, const Cell*);

// x flags
constexpr u8 kCellIram = 0x01;      // F1 prefix: memory operands go to the register file
constexpr u8 kCellRepMask = 0x0E;   // REP kind (see RepKind)
constexpr u8 kCellRepShift = 1;
enum class RepKind : u8 { None = 0, RepNe = 1, RepE = 2, RepNc = 3, RepC = 4 };

struct Cell {
  Handler fn;  // execution handler (or the fill handler while unpopulated)
  u16 imm;     // immediate, relative displacement, port, interrupt number, far offset
  u16 disp;    // effective-address displacement, second immediate, far segment
  u8 modrm;    // mod-reg-r/m byte (or a sub-opcode / level for a few instructions)
  u8 len;      // instruction length in bytes, prefixes included
  u8 seg;      // segment override (WordReg) or kNoSeg
  u8 x;        // flags: kCellIram, REP kind
};
static_assert(sizeof(Cell) == 16, "Cell must stay 16 bytes: one per guest code byte");

// 4 KiB pages over the 1 MiB space; the guard covers the longest
// instruction (prefixes + opcode + modrm + disp16 + imm16).
using CellPages = emu::CellPages<Cell, 12, 0>;
constexpr unsigned kGuardCells = 16;

namespace detail {
const Cell* cell_fill(Cpu& cpu, const Cell* ip);
const Cell* cell_cross(Cpu& cpu, const Cell* ip);
}

}  // namespace v55
