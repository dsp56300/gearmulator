#include "vfd_font.h"

// VFD 14-segment font.
// 96 entries mapping character indices 0-95 (ASCII 0x20-0x7F) to 16-bit segment patterns.
//
// Bit mapping (matching MAME led14seg convention):
//   0: A  (top horizontal)          8:  H (upper center vertical)
//   1: B  (upper right vertical)    9:  I (lower center vertical)
//   2: C  (lower right vertical)    10: J (lower left diagonal)
//   3: D  (bottom horizontal)       11: K (upper left diagonal)
//   4: E  (lower left vertical)     12: L (upper right diagonal)
//   5: F  (upper left vertical)     13: M (lower right diagonal)
//   6: G1 (middle left horizontal)  14: DP (decimal point)
//   7: G2 (middle right horizontal) 15: UL (underline, added by software)
//
//       ─── A ───
//      |\   |   /|
//      F  K H L  B
//      |   \|/   |
//       G1── ──G2
//      |   /|\   |
//      E  J I M  C
//      |/   |   \|
//       ─── D ───   · DP

const uint16_t vfd_font[96] = {
    0x0000, //  0 = ' '
    0x543f, //  1 = '!'
    0x0120, //  2 = '"'
    0x4300, //  3 = '#'
    0x03ed, //  4 = '$'
    0x40db, //  5 = '%'
    0x0000, //  6 = '&'
    0x0800, //  7 = '\''
    0x40cf, //  8 = '('
    0x40e6, //  9 = ')'
    0x3fc0, // 10 = '*'
    0x03c0, // 11 = '+'
    0x0000, // 12 = ','
    0x00c0, // 13 = '-'
    0x4000, // 14 = '.'
    0x1400, // 15 = '/'
    0x143f, // 16 = '0'
    0x0300, // 17 = '1'
    0x00db, // 18 = '2'
    0x00cf, // 19 = '3'
    0x00e6, // 20 = '4'
    0x00ed, // 21 = '5'
    0x00fd, // 22 = '6'
    0x0007, // 23 = '7'
    0x00ff, // 24 = '8'
    0x00ef, // 25 = '9'
    0x0000, // 26 = ':'
    0x40fd, // 27 = ';'
    0x3000, // 28 = '<'
    0x00c8, // 29 = '='
    0x0c00, // 30 = '>'
    0x0000, // 31 = '?'
    0x025f, // 32 = '@'
    0x00f7, // 33 = 'A'
    0x038f, // 34 = 'B'
    0x0039, // 35 = 'C'
    0x030f, // 36 = 'D'
    0x00f9, // 37 = 'E'
    0x00f1, // 38 = 'F'
    0x00bd, // 39 = 'G'
    0x00f6, // 40 = 'H'
    0x0309, // 41 = 'I'
    0x001e, // 42 = 'J'
    0x3070, // 43 = 'K'
    0x0038, // 44 = 'L'
    0x1836, // 45 = 'M'
    0x2836, // 46 = 'N'
    0x003f, // 47 = 'O'
    0x00f3, // 48 = 'P'
    0x203f, // 49 = 'Q'
    0x20f3, // 50 = 'R'
    0x00ed, // 51 = 'S'
    0x0301, // 52 = 'T'
    0x003e, // 53 = 'U'
    0x1430, // 54 = 'V'
    0x2436, // 55 = 'W'
    0x3c00, // 56 = 'X'
    0x1a00, // 57 = 'Y'
    0x1409, // 58 = 'Z'
    0x0039, // 59 = '['
    0x40ff, // 60 = '\\'
    0x000f, // 61 = ']'
    0x2400, // 62 = '^'
    0x0008, // 63 = '_'
    0x0800, // 64 = '`'
    0x00f7, // 65 = 'a'
    0x038f, // 66 = 'b'
    0x0039, // 67 = 'c'
    0x030f, // 68 = 'd'
    0x00f9, // 69 = 'e'
    0x00f1, // 70 = 'f'
    0x00bd, // 71 = 'g'
    0x00f6, // 72 = 'h'
    0x0309, // 73 = 'i'
    0x001e, // 74 = 'j'
    0x3070, // 75 = 'k'
    0x0038, // 76 = 'l'
    0x1836, // 77 = 'm'
    0x2836, // 78 = 'n'
    0x003f, // 79 = 'o'
    0x00f3, // 80 = 'p'
    0x203f, // 81 = 'q'
    0x20f3, // 82 = 'r'
    0x00ed, // 83 = 's'
    0x0301, // 84 = 't'
    0x003e, // 85 = 'u'
    0x1430, // 86 = 'v'
    0x2436, // 87 = 'w'
    0x3c00, // 88 = 'x'
    0x1a00, // 89 = 'y'
    0x1409, // 90 = 'z'
    0x0039, // 91 = '{'
    0x0300, // 92 = '|'
    0x000f, // 93 = '}'
    0x2400, // 94 = '~'
    0x0000, // 95 = DEL
};
