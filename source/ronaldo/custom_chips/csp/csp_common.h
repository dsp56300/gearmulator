#pragma once

#include <cstdint>
#include <stdio.h>

// Cycles from an ERAM transaction start to its data commit
static constexpr int64_t ERAM_COMMIT_STAGE = 10;



struct CSPVariantSDE
{
	static constexpr int64_t kEramSize     = 0x20000;
	static constexpr int64_t kEramDataMask = 0xffffff;
	static constexpr int64_t kEramMask     = kEramSize - 1;
	static constexpr bool    kBigEndian    = false;
	// Whether the parallel synth bus carries live input
	static constexpr bool    kHasSynthBus  = false;
	// ERAM read-result latch stage (cycles after the transaction start)
	static constexpr int64_t kEramReadCommitStage  = ERAM_COMMIT_STAGE;
	static constexpr int64_t kEramWriteCommitStage = ERAM_COMMIT_STAGE;
	// The two DRAM cycles move 12 bits each
	static constexpr bool    kEramHalfWords = true;
	// PRAM execution limit per sample — depends on the host's sync rate
	static constexpr int64_t kPramLimit    = 768;
	// The host reads the host register as it is after slot 765
	static constexpr int64_t kHostReadbackSlots = 766;
};
struct CSPVariantOl3s
{
	static constexpr int64_t kEramSize     = 0x10000;
	static constexpr int64_t kEramDataMask = 0xfffff0;
	static constexpr int64_t kEramMask     = kEramSize - 1;
	static constexpr bool    kBigEndian    = true;
	static constexpr bool    kHasSynthBus  = false;
	static constexpr int64_t kEramReadCommitStage  = ERAM_COMMIT_STAGE - 1;
	static constexpr int64_t kEramWriteCommitStage = ERAM_COMMIT_STAGE;
	static constexpr bool    kEramHalfWords = false;
	static constexpr int64_t kPramLimit    = 0x400;
	static constexpr int64_t kHostReadbackSlots = kPramLimit;
};
// JD-990: CSP2 has a 256K-word x 18-bit external DRAM, mapped to bits 23..6 of the 24-bit bus. CSP1 has
// none (eramConnected).
struct CSPVariantJade
{
	static constexpr int64_t kEramSize     = 0x40000;
	static constexpr int64_t kEramDataMask = 0xffffc0;
	static constexpr int64_t kEramMask     = kEramSize - 1;
	static constexpr bool    kBigEndian    = true;
	// CSP1's SynthBus is driven live by the TVF chip
	static constexpr bool    kHasSynthBus  = true;
	// The 18-bit DRAM read latches its result in one cycle, one cycle earlier than on the SDE.
	static constexpr int64_t kEramReadCommitStage  = ERAM_COMMIT_STAGE - 1;
	static constexpr int64_t kEramWriteCommitStage = ERAM_COMMIT_STAGE;
	static constexpr bool    kEramHalfWords = false;
	// The effects program ends at 0x2ff; 0x300+ is a service-diagnostic payload that would overwrite the outputs
	static constexpr int64_t kPramLimit    = 0x300;
	static constexpr int64_t kHostReadbackSlots = kPramLimit;
};
// JV-2080: one CSP carrying all three insert-effect units, host side as on the JD-990 (same aperture, big-endian)
// but behind an SH7034. It runs the whole PRAM: 0-123 system and mixer, then 300 slots each for units A-C. There
// is no synth bus, the effects take their input from the XP over the serial link (SIO 18-23). The external DRAM
// is the JD-990's 256K x 18-bit part.
struct CSPVariantJv2080
{
	static constexpr int64_t kEramSize     = 0x40000;
	static constexpr int64_t kEramDataMask = 0xffffc0;
	static constexpr int64_t kEramMask     = kEramSize - 1;
	static constexpr bool    kBigEndian    = true;
	static constexpr bool    kHasSynthBus  = false;
	static constexpr int64_t kEramReadCommitStage  = ERAM_COMMIT_STAGE - 1;
	static constexpr int64_t kEramWriteCommitStage = ERAM_COMMIT_STAGE;
	static constexpr bool    kEramHalfWords = false;
	static constexpr int64_t kPramLimit    = 0x400;
	static constexpr int64_t kHostReadbackSlots = kPramLimit;
};

// Architectural constants shared by every variant.
static constexpr int64_t PRAM_SIZE = 0x400;
static constexpr int64_t IRAM_SIZE = 0x200;
static constexpr int64_t IRAM_MASK = IRAM_SIZE - 1;
static constexpr int64_t ERAM_SIZE_FULL = 0x40000;
static constexpr int64_t ERAM_MASK_FULL = ERAM_SIZE_FULL - 1;

static constexpr int64_t ERAM_VAR_MASK = 0xffffc00;

static constexpr int64_t ACC_BITS = 30;
static constexpr int64_t MUL_BITS_A = 24;
static constexpr int64_t MUL_BITS_B = 16;
static constexpr int64_t MUL_BITS_R = 38;
static constexpr int64_t MUL_MASK_A = (((int64_t)1 << MUL_BITS_A) - 1);
static constexpr int64_t MUL_MASK_B = (((int64_t)1 << MUL_BITS_B) - 1);
static constexpr int64_t MUL_MASK_R = (((int64_t)1 << (MUL_BITS_R)) - 1);

static constexpr int PIPELINE_WRITE_DELAY = 3;

template <int32_t n_bits> static constexpr int32_t clamp_bits(int32_t v)
{
	if (v > (1LL << (n_bits - 1)) - 1)
		return static_cast<int32_t>((1LL << (n_bits - 1)) - 1);
	if (v < -(1LL << (n_bits - 1)))
		return static_cast<int32_t>(-(1LL << (n_bits - 1)));
	return static_cast<int32_t>(v);
}

template <int32_t n_bits> static constexpr int32_t sign_extend(int32_t x)
{
	x &= ((1 << n_bits) - 1);
	if (x & (1 << (n_bits - 1))) // If sign bit is set
		x |= ~((1 << n_bits) - 1);
	return x;
}

enum StoreDest {
	kStoreNone = 0,
	kStoreSynthBus,
	kStoreIram,
	kStoreSerialIn,
	kStoreSerialOut,
	kStoreERAMTap,
	kStoreERAMWriteLatch,
	kStoreERAMVarOffset,
	kStoreHostInterface,
	kStoreMulCoefA,
	kStoreMulCoefB,
	kStoreJmpAlways,
	kStoreJmpGT0,
	kStoreJmpOVF,
	kStoreJmpLT0,
	kStoreJmpEQ0,
	kStoreJmpGE0,
	kStoreDiscard
};

enum {kNone = 0, kSavesA = 1, kSavesB = 2};
struct RegAccess {
  uint8_t save {kNone}; bool writesAccB {false}, clr {false}, nop {false}; // stage 1, extract these.
  bool accGetsUsed {false}, nomac {false}; uint16_t writePC {0}; // stage 2, compute this
  int8_t carryAge {-1};
  int readReg {-1}, srcReg {-1}, destReg {-1}; // stage 3, compute this
};

struct CSPInstr
{
	uint8_t b0 = 0, b1 = 0, b2 = 0;
	int32_t coef = 0;

	RegAccess access;

	int eramStartPC = -1;

	// ERAM commit
	bool eramRead = false;
	bool eramWrite = false;
	uint32_t eramBaseAddr = 0;
	bool eramSumVar = false;			// adds the 0x185/0x18d offset (var and abs reads)
	bool eramAbsoluteAddr = false;	// leaves out the ring position (abs reads)

	// ERAM low-half stage (kEramHalfWords)
	bool eramLoRead = false;
	bool eramLoWrite = false;
	uint32_t eramLoBaseAddr = 0;
	bool eramLoSumVar = false;
	bool eramLoAbsoluteAddr = false;

	// ERAM pre commit
	bool eramLatchWrite = false;
	bool eramLatchPos = false;

	uint8_t storeCtrl = 0;
	uint16_t memOffs = 0;
	uint8_t opcode = 0;
	uint8_t scalerCtrl = 0;
	
	bool storeReadsAcc = false;
	bool storeSaturate = false;
	bool storeAccB = false;
	StoreDest storeDest = kStoreNone;
	uint8_t serialIODestSlot = 0;

	bool useImm = false;
	int32_t imm = 0;
	int8_t scalerAmnt = 0;

	bool mulShouldAbs4 = false;
	bool mulShouldAbs8 = false;
	bool mulForceNeg = false;
	bool mulShouldClamp5 = false;
	bool mulBFromVariable = false;
	bool accSumDestB = false;
	bool accumulate = false;
	bool dmac = false;
	bool nop = false;

	bool skippablePos = false;
	bool skippableNeg = false;
	// First slot of the positive zone (+3)
	bool skipFirstPos = false;
	// The flags above are the program-order form of the zones, for listings and analysis

	bool jmpDest = false;

	CSPInstr() {}

	CSPInstr(uint8_t b0, uint8_t b1, uint8_t b2, int32_t coef)
	{
		this->b0 = b0;
		this->b1 = b1;
		this->b2 = b2;
		this->coef = coef;

		storeCtrl = b1 & 0xe;
		memOffs = b2 | ((b1 & 1) << 8);
		opcode = b1 & 0xf0;
		scalerCtrl = b0 & 3;

		bool storeSpecial = storeCtrl == 0x04 || storeCtrl == 0x06;
		bool storeIram = storeCtrl == 0x08 || storeCtrl == 0x0a || storeCtrl == 0x0c || storeCtrl == 0x0e;
		storeSaturate = storeCtrl == 0x06 || storeCtrl == 0x0c || storeCtrl == 0x0e;
		storeReadsAcc = storeCtrl != 0x00 && storeCtrl != 0x02;
		storeAccB = storeCtrl == 0x0a || storeCtrl == 0x0e;

		if (storeCtrl == 0x02)
			storeDest = kStoreSynthBus;
		else if (storeIram)
			storeDest = kStoreIram;
		else if (storeSpecial)
		{
			if (memOffs >= 0x188 && memOffs <= 0x18f)
				storeAccB = true;
			if (memOffs >= 0x1d0 && memOffs <= 0x1ef)
				storeAccB = true;
			if (memOffs >= 0x178 && memOffs <= 0x17f)
				storeAccB = true;

			if (memOffs >= 0x190 && memOffs <= 0x1af) {
				storeDest = kStoreSerialIn;
				serialIODestSlot = (memOffs - 0x190) & 0x1f;
			}
			else if (memOffs >= 0x1f0 && memOffs <= 0x1ff)
				storeDest = kStoreERAMTap;
			else if (memOffs >= 0x1b0 && memOffs <= 0x1ef) {
				storeDest = kStoreSerialOut;
				serialIODestSlot = (memOffs - 0x1b0) & 0x1f;
			}
			else if (memOffs == 0x182 || memOffs == 0x18a)
				storeDest = kStoreHostInterface;
			else if (memOffs == 0x183 || memOffs == 0x18b)
				storeDest = kStoreERAMWriteLatch;
			else if (memOffs == 0x185 || memOffs == 0x18d)
				storeDest = kStoreERAMVarOffset;
			else if (memOffs == 0x186 || memOffs == 0x18e)
				storeDest = kStoreMulCoefA;
			else if (memOffs == 0x187 || memOffs == 0x18f)
				storeDest = kStoreMulCoefB;
			
			else if (memOffs == 0x172 || memOffs == 0x17a)
				storeDest = kStoreJmpAlways;
			else if (memOffs == 0x173 || memOffs == 0x17b)
				storeDest = kStoreJmpGT0;
			else if (memOffs == 0x174 || memOffs == 0x17c) {
				storeDest = kStoreJmpOVF;
				storeSaturate = false;
			}
			else if (memOffs == 0x175 || memOffs == 0x17d)
				storeDest = kStoreJmpLT0;
			else if (memOffs == 0x176 || memOffs == 0x17e)
				storeDest = kStoreJmpEQ0;
			else if (memOffs == 0x177 || memOffs == 0x17f)
				storeDest = kStoreJmpGE0;
			else if (memOffs == 0x170 || memOffs == 0x171 || memOffs == 0x180 || memOffs == 0x181 || memOffs == 0x184 ||
				memOffs == 0x178 || memOffs == 0x179 || memOffs == 0x188 || memOffs == 0x189 || memOffs == 0x18c)
				storeDest = kStoreDiscard;
			// Below 0x170 a special store selects no register
		}

		if (scalerCtrl == 0)
			scalerAmnt = 4;
		else if (scalerCtrl == 1)
			scalerAmnt = 3;
		else if (scalerCtrl == 2)
			scalerAmnt = 2;
		else if (scalerCtrl == 3)
			scalerAmnt = 0;
		scalerAmnt += 11;

		dmac = opcode == 0xa0 || opcode == 0xb0;
		if (dmac) scalerAmnt += 15;

		if (memOffs == 1) {
			useImm = true;
			imm = 0x008000;
		} else if (memOffs == 2) {
			useImm = true;
			imm = 0x400000;
		}

		mulShouldAbs4 = opcode == 0x40 || opcode == 0x50;
		mulShouldAbs8 = opcode == 0x80 || opcode == 0x90;
		mulForceNeg = opcode == 0x60 || opcode == 0x70;
		// Opcode 4 is a compare too
		mulShouldClamp5 = opcode == 0x40 || opcode == 0x50;
		mulBFromVariable = opcode == 0xc0 || opcode == 0xd0 || opcode == 0xe0 || opcode == 0xf0;
		accSumDestB = opcode == 0x10 || opcode == 0x30 || opcode == 0xb0 || opcode == 0xd0 || opcode == 0xf0;
		accumulate = opcode == 0x00 || opcode == 0x10 || opcode == 0x50 || opcode == 0x70 || opcode == 0x90 ||
			opcode == 0xa0 || opcode == 0xb0 || opcode == 0xe0 || opcode == 0xf0;
		nop = storeCtrl == 0 && opcode == 0x00 && scalerCtrl == 0 && memOffs == 0 && coef == 0;
	}
};

// Scan the executable window [0, _limit) for jump ops
struct CSPJumpScan
{
	bool any = false;
	bool backward = false;
	bool close = false;
};
inline bool cspIsJump(const CSPInstr& _instr)
{
	return _instr.storeDest >= kStoreJmpAlways && _instr.storeDest <= kStoreJmpGE0;
}
inline CSPJumpScan cspScanJumps(const CSPInstr* _cache, int64_t _limit)
{
	CSPJumpScan s;
	for (int64_t pc = 0; pc < _limit; ++pc)
	{
		if (cspIsJump(_cache[pc]))
		{
			s.any = true;
			if (static_cast<int64_t>(_cache[pc].coef & (PRAM_SIZE - 1)) <= pc + 2)
				s.backward = true;
		}
	}
	int64_t last = -3;
	for (int64_t pc = 0; pc < PRAM_SIZE; ++pc)
	{
		if (!cspIsJump(_cache[pc]))
			continue;
		if (pc - last < 3)
			s.close = true;
		last = pc;
	}
	return s;
}

struct CSPCarryPlan
{
  int8_t in[2][3] = {{-1, -1, -1}, {-1, -1, -1}};	// register loaded with the carried value at pass start
  int8_t out[2][3] = {{-1, -1, -1}, {-1, -1, -1}};	// register holding it at pass end; -1 = no writer, it passes through
};

// Register renaming for the static interpreter and the JITs
inline CSPCarryPlan assignRegs(CSPInstr *instrCache, int64_t _limit)
{
  for (int pc = 0; pc < PRAM_SIZE; pc++)
  {
    CSPInstr &o = instrCache[pc];
    o.access = RegAccess{};
    if (o.storeReadsAcc)
      o.access.save = (o.storeAccB) ? kSavesB : kSavesA;
    o.access.writesAccB = o.accSumDestB;
    o.access.clr = !o.accumulate;
    o.access.nop = o.nop;
    if (o.mulShouldClamp5) o.access.accGetsUsed = true;
  }

  // virtual producers: [age][acc]
  bool virtUsed[3][2] = {};
  int virtReg[3][2] = {};

  for (int pc = 0; pc < PRAM_SIZE; pc++)
  {
    if (instrCache[pc].access.nop || !instrCache[pc].access.save) continue;
    // this op saves a value. who generated it?
    bool savesB = (instrCache[pc].access.save == kSavesB);
    int i = pc - 3;
    while (i >= 0) // find the instruction that generated this value.
    {
      if (instrCache[i].access.nop || instrCache[i].access.writesAccB != savesB) {i--; continue;} // this writes to the wrong accumulator. skip.
      instrCache[i].access.accGetsUsed = true; // mark this write as being used.
      instrCache[pc].access.writePC = i;
      break;
    }
    if (i < 0) // produced in the previous pass
    {
      const int age = (i < -3 ? -1 : -i) - 1;	// pc -1 -> 0, -2 -> 1, -3 -> 2
      instrCache[pc].access.carryAge = static_cast<int8_t>(age);
      virtUsed[age][savesB] = true;
    }
  }

  // The last writers before the end of the pass hand their values on
  int outPC[2][3] = {{-1, -1, -1}, {-1, -1, -1}};
  for (int pc = 0; pc < _limit && pc < PRAM_SIZE; pc++)
  {
    const RegAccess &a = instrCache[pc].access;
    if (a.nop) continue;
    for (int age = 0; age < 3; age++)
      if (pc <= _limit - 1 - age) outPC[a.writesAccB][age] = pc;
  }
  for (int acc = 0; acc < 2; acc++)
    for (int age = 0; age < 3; age++)
      if (outPC[acc][age] >= 0) instrCache[outPC[acc][age]].access.accGetsUsed = true;

  for (int pc = 0; pc < PRAM_SIZE; pc++) // does our mac achieve anything, in theory?
  {
    if (instrCache[pc].access.accGetsUsed) continue; // yes.
    if (instrCache[pc].access.nop) {instrCache[pc].access.nomac = true; continue;} // no.
    int i = pc;
    while (++i < PRAM_SIZE)
    {
      if (instrCache[i].access.nop) continue; // dont care
      if (instrCache[i].access.writesAccB != instrCache[pc].access.writesAccB) continue; // doesn't apply to our acc. skip
      if (instrCache[i].access.clr) {instrCache[pc].access.nomac = true; break;} // we get overwritten
      if (instrCache[i].access.accGetsUsed) break; // the result gets saved.
    }
  }
  
  int reg[2] = {0, 0};
  bool used[2] = {false, false};
  for (int age = 2; age >= 0; age--) // the virtual producers, oldest first
    for (int acc = 0; acc < 2; acc++)
    {
      if (used[acc]) {reg[acc] = (reg[acc] + 1) % 3; used[acc] = false;}
      virtReg[age][acc] = reg[acc];
      if (virtUsed[age][acc]) used[acc] = true;
    }

  for (int pc = 0; pc < PRAM_SIZE; pc++) // hand out register numbers
  {
    RegAccess &a = instrCache[pc].access;
    if (instrCache[pc].access.nop) continue;
    if (a.save)
    {
      const bool savesB = a.save == kSavesB;
      a.readReg = a.carryAge >= 0 ? virtReg[a.carryAge][savesB] : instrCache[a.writePC].access.destReg;
    }

    a.srcReg = reg[a.writesAccB];

    if (used[a.writesAccB]) {reg[a.writesAccB] = (reg[a.writesAccB] + 1) % 3; used[a.writesAccB] = false;}

    a.destReg = reg[a.writesAccB];
    if (a.accGetsUsed) used[a.writesAccB] = true;
  }

  for (int pc = 0; pc < PRAM_SIZE; pc++) // flatten accA and accB
  {
    RegAccess &a = instrCache[pc].access;
    if (a.writesAccB) { a.srcReg += 3; a.destReg += 3; }
    if (a.save == kSavesB) a.readReg += 3;
  }

  CSPCarryPlan plan;
  for (int acc = 0; acc < 2; acc++)
    for (int age = 0; age < 3; age++)
    {
      plan.in[acc][age] = static_cast<int8_t>(virtReg[age][acc] + 3 * acc);
      plan.out[acc][age] = static_cast<int8_t>(outPC[acc][age] >= 0 ? instrCache[outPC[acc][age]].access.destReg : -1);
    }
  return plan;
}
