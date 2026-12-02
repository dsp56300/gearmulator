#pragma once

#include <memory>
#include <cstring>

#include "csp_common.h"

// The per-sample runtime state a CSP core mutates every frame
struct CSPRuntime
{
	// TR bus serial I/O
	int32_t sioInput[32] = {0};
	int32_t sioOutput[32] = {0};

	// 24-bit parallel SynthBus input (kHasSynthBus variants only)
	int32_t synthInput[32] = {0};
	uint32_t synthReadCount = 0;

	// Internal RAM + external delay RAM and their ring positions.
	int32_t iram[IRAM_SIZE] = {0};
	int32_t eram[ERAM_SIZE_FULL] = {0};
	uint16_t iramPos = 0;
	uint32_t eramPos = 0;

	// Cross-sample MAC/pipeline carry
	int32_t accs[6] = {0};
	// The accumulator values the previous pass handed on, [acc][age] (see CSPCarryPlan)
	int32_t accCarry[2][3] = {};
	int32_t mulCoefA = 0;
	int32_t mulCoefB = 0;
	uint64_t cmpState = 0;
	int32_t eramWriteLatch = 0;
	int32_t eramWriteLatchCurrent = 0;
	int64_t eramVarOffset = 0;
	int64_t eramVarOffsetCurrent = 0;
	int32_t eramReadLatch = 0;

	int32_t hostReadback = 0;
	// The register host stores write
	int32_t hostRegister = 0;

	int32_t faderGain = 0x7ff;

	void clear()
	{
		memset(iram, 0, sizeof(iram));
		memset(eram, 0, sizeof(eram));
		memset(sioInput, 0, sizeof(sioInput));
		memset(sioOutput, 0, sizeof(sioOutput));
		memset(synthInput, 0, sizeof(synthInput));
		synthReadCount = 0;
		iramPos = 0;
		eramPos = 0;
		memset(accs, 0, sizeof(accs));
		memset(accCarry, 0, sizeof(accCarry));
		mulCoefA = 0;
		mulCoefB = 0;
		cmpState = 0;
		faderGain = 0x7ff;
		eramWriteLatch = 0;
		eramWriteLatchCurrent = 0;
		eramVarOffset = 0;
		eramVarOffsetCurrent = 0;
		eramReadLatch = 0;
		hostReadback = 0;
		hostRegister = 0;
	}

	// Advance the ERAM/IRAM ring one sample
	inline void sync()
	{
		iramPos = (iramPos - 1) & IRAM_MASK;
		eramPos = (eramPos - 1) & ERAM_MASK_FULL;
	}
};

// Pass boundary of the accumulator carry
inline void cspCarryIn(CSPRuntime& _rt, const CSPCarryPlan& _plan)
{
	for (int acc = 0; acc < 2; ++acc)
		for (int age = 2; age >= 0; --age)	// oldest first: an unread one may share a register with a newer one
			_rt.accs[_plan.in[acc][age]] = _rt.accCarry[acc][age];
}

inline void cspCarryOut(CSPRuntime& _rt, const CSPCarryPlan& _plan)
{
	for (int acc = 0; acc < 2; ++acc)
	{
		const int32_t passStart = _rt.accCarry[acc][0];
		for (int age = 0; age < 3; ++age)
			_rt.accCarry[acc][age] = _plan.out[acc][age] >= 0 ? _rt.accs[_plan.out[acc][age]] : passStart;
	}
}

// Pass start
inline void cspFaderTick(CSPRuntime& _rt, bool _muted, uint8_t _rate)
{
	const int32_t g = _rt.faderGain + _rate - (_muted ? 128 : 0);
	_rt.faderGain = g < 0 ? 0 : (g > 0x7ff ? 0x7ff : g);
}

// Pass start
inline void cspHostPassStart(CSPRuntime& _rt)
{
	_rt.hostReadback = _rt.hostRegister;
}

// Compare state bits (see CSPRuntime::cmpState)
static constexpr uint64_t kCmpReloadBit = 1ull << 35;		// the result of the compare 3 slots ago
static constexpr uint64_t kCmpPosZone = 0x18ull << 32;		// results 3-4 slots ago, which skip when >= 0
static constexpr uint64_t kCmpZone = 0x1f8;					// compares 3-8 slots ago

// Starts a slot.
inline void cspCmpTick(CSPRuntime& _rt)
{
	_rt.cmpState <<= 1;
}

// Compare skip for the current slot
inline bool cspCmpSkip(CSPRuntime& _rt, bool _reload, int64_t _storedValue)
{
	if (_reload)
		_rt.cmpState = (_rt.cmpState & ~kCmpReloadBit) | (_storedValue < 0 ? kCmpReloadBit : 0);
	const uint64_t s = _rt.cmpState;
	return (s & ((s ^ kCmpPosZone) >> 32) & kCmpZone) != 0;
}

// Latches the result of a compare in the current slot.
inline void cspCmpLatch(CSPRuntime& _rt, int64_t _result)
{
	_rt.cmpState = (_rt.cmpState & ~0x100000001ull) | 1 | (_result < 0 ? 1ull << 32 : 0);
}

// Pass end
inline void cspCmpPassEnd(CSPRuntime& _rt)
{
	const uint64_t s = _rt.cmpState;
	_rt.cmpState = (s & 0xff) | ((s & (s >> 32) & 0xff) << 32);
}

inline void cspSerialPassEnd(CSPRuntime& _rt, bool _loadMode)
{
	if (_loadMode)
		memset(_rt.sioOutput, 0, sizeof(_rt.sioOutput));
}

// Per-host wiring is a *compile-time* template parameter
template <class Variant = CSPVariantSDE>
class CSPBase
{
	std::unique_ptr<CSPRuntime> m_ownRuntime;
	CSPRuntime* m_rt;

public:
	explicit CSPBase(CSPRuntime* _sharedRuntime = nullptr)
		: m_ownRuntime(_sharedRuntime ? nullptr : std::unique_ptr<CSPRuntime>(new CSPRuntime()))
		, m_rt(_sharedRuntime ? _sharedRuntime : m_ownRuntime.get())
	{}

	// The active runtime image (shared in a dispatcher, own when standalone)
	CSPRuntime&       runtime()       { return *m_rt; }
	const CSPRuntime& runtime() const { return *m_rt; }

	static constexpr int64_t eramMask     = Variant::kEramMask;
	static constexpr int64_t eramDataMask = Variant::kEramDataMask;
	static constexpr bool    bigEndian    = Variant::kBigEndian;
	static constexpr int64_t pramLimit    = Variant::kPramLimit;

	// Program RAM
	int32_t coefs[PRAM_SIZE] = {0};
	uint8_t instr0[PRAM_SIZE] = {0};
	uint8_t instr1[PRAM_SIZE] = {0};
	uint8_t instr2[PRAM_SIZE] = {0};

	// Host IF data
	uint8_t host_read[4] = {0};
	uint8_t host_write_latch[4]	= {0};
	// 32-bit wide
	uint32_t cfg_regs[16] = {0};
	// Config register B, low byte
	bool muted = false;
	uint8_t faderRate = 0;
	// Config register A, MSB bit 0: load mode (cspSerialPassEnd).
	bool loadMode = false;

	bool eramConnected = true;

	// Host choice, not CSP-core state (NOT reset by clear())
	bool clearEramOnMute = false;


	// Optimisations data
	CSPInstr instrCache[PRAM_SIZE] = {};
	// Accumulator carry of the renamed program in instrCache (assignRegs).
	CSPCarryPlan carryPlan;

	// Dense mirror of instrCache[].memOffs (2 KB)
	uint16_t memOffsFlat[PRAM_SIZE] = {};

	// Program-cache invalidation, split by WHAT changed
	bool programTaintedOp   = true;
	bool programTaintedEram = true;

	// A plain-IRAM memOffs (delay-tap address) change — see classifyPramTaint
	bool programTaintedMemOffs = false;

	// True when this engine bakes memOffs as an emitted immediate
	bool m_memOffsBaked = true;

	// Monotonic count of structural taints (op or ERAM-address — anything that needs a re-JIT)
	uint64_t structuralWrites = 0;
	inline void taintOp()   { programTaintedOp = true; programTaintedEram = true; ++structuralWrites; }
	inline void taintEram() { programTaintedEram = true; ++structuralWrites; }

	inline bool programTainted() const { return programTaintedOp || programTaintedEram; }

	void clear()
	{
		memset(coefs, 0, sizeof(coefs));
		memset(instr0, 0, sizeof(instr0));
		memset(instr1, 0, sizeof(instr1));
		memset(instr2, 0, sizeof(instr2));
		m_rt->clear();	// ERAM/IRAM/positions + I/O + carry + hostReadback
		taintOp();
		programTaintedMemOffs = false;
		muted = false;
		faderRate = 0;
		loadMode = false;
	}

	void writePgm(uint32_t pos, uint8_t b0, uint8_t b1, uint8_t b2, int32_t param)
	{
		instr0[pos] = b0;
		instr1[pos] = b1;
		instr2[pos] = b2;
		coefs[pos] = sign_extend<16>(param);
		// Wholesale slot write (opcode + coef together) — always structural.
		taintOp();
	}

	inline void writeIramOffset(uint16_t offset, int32_t value)
	{
		uint32_t ramPos = ((uint32_t)offset + m_rt->iramPos) & IRAM_MASK;
		m_rt->iram[ramPos] = value;
	}

	inline int32_t readIramOffset(uint16_t offset)
	{
		uint32_t ramPos = ((uint32_t)offset + m_rt->iramPos) & IRAM_MASK;
		return m_rt->iram[ramPos];
	}

	// One ERAM access
	inline void eramAccess(uint32_t _base, bool _abs, bool _sumVar, bool _write, bool _read, int32_t _bits, int32_t _wdata)
	{
		CSPRuntime& rt = *m_rt;
		uint32_t addr = _base;
		if (!_abs)
			addr += (int64_t)rt.eramPos;
		if (_sumVar)
			addr += (rt.eramVarOffsetCurrent & ERAM_VAR_MASK) >> 10;
		addr &= eramMask;
		const int32_t keep = 0xffffff & ~_bits;
		if (_write && eramConnected)
			rt.eram[addr] = sign_extend<24>((rt.eram[addr] & keep) | (_wdata & _bits));
		if (_write && Variant::kEramHalfWords)
			rt.eramReadLatch = sign_extend<24>((rt.eramReadLatch & keep) | (_wdata & _bits));
		if (_read)
			rt.eramReadLatch = sign_extend<24>((rt.eramReadLatch & keep) | (eramConnected ? rt.eram[addr] & eramDataMask & _bits : 0));
	}

	// The ERAM stages of one slot, run before its op.
	inline void eramSlot(const CSPInstr& _i)
	{
		CSPRuntime& rt = *m_rt;
		if (_i.eramLatchWrite)
			rt.eramWriteLatchCurrent = rt.eramWriteLatch;
		if (_i.eramLatchPos)
			rt.eramVarOffsetCurrent = rt.eramVarOffset;
		if constexpr (Variant::kEramHalfWords)
		{
			if (_i.eramLoWrite || _i.eramLoRead)
				eramAccess(_i.eramLoBaseAddr, _i.eramLoAbsoluteAddr, _i.eramLoSumVar, _i.eramLoWrite, _i.eramLoRead, 0x000fff, rt.eramWriteLatch);
			if (_i.eramWrite || _i.eramRead)
				eramAccess(_i.eramBaseAddr, _i.eramAbsoluteAddr, _i.eramSumVar, _i.eramWrite, _i.eramRead, 0xfff000, rt.eramWriteLatch);
		}
		else if (_i.eramWrite || _i.eramRead)
			eramAccess(_i.eramBaseAddr, _i.eramAbsoluteAddr, _i.eramSumVar, _i.eramWrite, _i.eramRead, 0xffffff, rt.eramWriteLatchCurrent);
	}

	// hostRead/hostWrite work on byte addresses directly — no offset swap
	uint8_t hostRead(size_t offset)
	{
		// LE status byte (offset 3)
		if constexpr (!bigEndian)
			if ((offset & 3) == 3)
				return (muted && m_rt->faderGain == 0) ? 1 : 0;
		return host_read[offset & 0x3];
	}

	void hostWrite(size_t offset, uint8_t data)
	{
		// CRAM (16-bit coefficient per slot)
		if (offset < 0x0800)
		{
			host_write_latch[offset & 0x1] = data;
			if ((offset & 1) == 1) {
				const uint32_t cram_ofs = ((offset - 0x0000) / 2) & 0x3ff;
				// Last byte just arrived
				const uint32_t v = bigEndian
					? ((host_write_latch[0] << 8) | host_write_latch[1])
					: (host_write_latch[0] | (host_write_latch[1] << 8));
				const int32_t coef = sign_extend<16>(v);

				if (coefs[cram_ofs] != coef)
				{
					coefs[cram_ofs] = coef;
					instrCache[cram_ofs].coef = coef;

					const bool taintMul = (instr1[cram_ofs] & 0xf0) >= 0xc0;
					const bool taintJmp = ((instr1[cram_ofs] & 0x0f) == 0x5 || (instr1[cram_ofs] & 0x0f) == 0x7) && instr2[cram_ofs] < 0x80;
					const bool taintNop = instrCache[cram_ofs].nop && coef != 0;
					if (taintMul || taintJmp || taintNop)
						taintOp();
				}
			}
		}

		// CONFIG (32-bit registers)
		else if (offset < 0x1000)
		{
			uint32_t config_ofs = ((offset - 0x800) / 4) & 0xf;


			if ((offset & 3) == 0x00)
				cfg_regs[config_ofs] = (cfg_regs[config_ofs] & 0x00ffffff) | (data << 24);
			else if ((offset & 3) == 0x01)
				cfg_regs[config_ofs] = (cfg_regs[config_ofs] & 0xff00ffff) | (data << 16);
			else if ((offset & 3) == 0x02)
				cfg_regs[config_ofs] = (cfg_regs[config_ofs] & 0xffff00ff) | (data << 8);
			else
				cfg_regs[config_ofs] = (cfg_regs[config_ofs] & 0xffffff00) | data;

			constexpr uint32_t mutedByteAddr = bigEndian ? 0x80B : 0x808;
			if (offset == mutedByteAddr)
			{
				muted = data & 0x80;
				faderRate = data & 0x7f;
			}

			// Config register A takes effect on its commit byte (LE 0x806 = MSB, BE 0x807 = LSB)
			constexpr uint32_t cfgACommitAddr = bigEndian ? 0x807 : 0x806;
			if (offset == cfgACommitAddr)
				loadMode = (cfg_regs[1] >> (bigEndian ? 16 : 8)) & 1;

			if (muted && clearEramOnMute)
				memset(m_rt->eram, 0, sizeof(m_rt->eram));
		}

		else if (offset < 0x2000)
		{

			host_write_latch[offset & 0x3] = data;
			constexpr uint8_t triggerOffset = bigEndian ? 0x03 : 0x02;
			if ((offset & 3) == triggerOffset) {
				uint32_t pram_ofs = ((offset - 0x1000) / 4) & 0x3ff;

				const uint8_t oldB0 = instr0[pram_ofs];
				const uint8_t oldB1 = instr1[pram_ofs];
				const uint8_t oldB2 = instr2[pram_ofs];

				if constexpr (bigEndian)
				{
					instr0[pram_ofs] = host_write_latch[1];
					instr1[pram_ofs] = host_write_latch[2];
					instr2[pram_ofs] = host_write_latch[3];
				}
				else
				{
					instr0[pram_ofs] = host_write_latch[2];
					instr1[pram_ofs] = host_write_latch[1];
					instr2[pram_ofs] = host_write_latch[0];
				}

				classifyPramTaint(pram_ofs, oldB0, oldB1, oldB2);
			}
		}

		else if (offset < 0x2800)
		{
			uint32_t cram_ofs = (offset - 0x2000) / 2;
			uint16_t cram_val = coefs[cram_ofs & 0x3ff];
			if constexpr (bigEndian)
			{
				host_read[0] = 0x00;
				host_read[1] = 0x00;
				host_read[2] = (cram_val >> 8) & 0xff;	// MSB
				host_read[3] = cram_val & 0xff;			// LSB
			}
			else
			{
				host_read[0] = cram_val & 0xff;
				host_read[1] = (cram_val >> 8) & 0xff;
				host_read[2] = 0x00;
				host_read[3] = 0x00;
			}
		}

		// read host register — 24-bit hostReadback packed into low 24 bits of 32-bit response slot
		else if (offset < 0x3000)
		{
			const int32_t hostReadback = m_rt->hostReadback;
			if constexpr (bigEndian)
			{
				host_read[0] = 0x00;
				host_read[1] = (hostReadback >> 16) & 0xff;
				host_read[2] = (hostReadback >> 8) & 0xff;
				host_read[3] = hostReadback & 0xff;
			}
			else
			{
				host_read[0] = hostReadback & 0xff;
				host_read[1] = (hostReadback >> 8) & 0xff;
				host_read[2] = (hostReadback >> 16) & 0xff;
				host_read[3] = 0x00;
			}
		}

		// read PRAM — 3 instruction bytes packed into a 32-bit response slot
		else if (offset < 0x4000)
		{
			uint32_t pram_ofs = (offset - 0x3000) / 4;
			if constexpr (bigEndian)
			{
				host_read[0] = 0x00;
				host_read[1] = instr0[pram_ofs & 0x3ff];
				host_read[2] = instr1[pram_ofs & 0x3ff];
				host_read[3] = instr2[pram_ofs & 0x3ff];
			}
			else
			{
				host_read[2] = instr0[pram_ofs & 0x3ff];
				host_read[1] = instr1[pram_ofs & 0x3ff];
				host_read[0] = instr2[pram_ofs & 0x3ff];
				host_read[3] = 0x00;
			}
		}
	}

	void classifyPramTaint(uint32_t pramOfs, uint8_t oldB0, uint8_t oldB1, uint8_t oldB2)
	{
		// instr1 (opcode / storeCtrl / memOffs high bit) — always structural.
		if (oldB1 != instr1[pramOfs])
		{
			taintOp();
			return;
		}

		// instr2 (memOffs low byte)
		if (oldB2 != instr2[pramOfs])
		{
			const int32_t coef = sign_extend<16>(coefs[pramOfs]);
			const CSPInstr oldI(oldB0, oldB1, oldB2, coef);
			const CSPInstr newI(instr0[pramOfs], instr1[pramOfs], instr2[pramOfs], coef);
			const bool plainIram = newI.storeDest == kStoreIram || newI.storeDest == kStoreNone;
			const bool shapeSame = !newI.nop && oldI.nop == newI.nop &&
			                       oldI.storeDest == newI.storeDest && oldI.useImm == newI.useImm;
			if (plainIram && shapeSame)
			{
				instrCache[pramOfs].memOffs = newI.memOffs;	// patch decoded slot in place
				memOffsFlat[pramOfs] = newI.memOffs;		// keep the JIT's flat mirror live
				programTaintedMemOffs = true;
				if (m_memOffsBaked)	// a baked JIT still needs to recompile the immediate
					taintOp();
				// fall through — b0 (scaler/start/ERAM) may also have changed.
			}
			else
			{
				taintOp();
				return;
			}
		}

		const uint8_t d0 = oldB0 ^ instr0[pramOfs];
		if (d0 == 0)
			return;

		// Scaler is baked into the emitted shift amount.
		if (d0 & 0x03)
		{
			taintOp();
		}

		// Start flag
		if (d0 & 0x08)
		{
			taintOp();
		}

		if (d0 & 0xf0)
		{
			// A word that is a start in either the old or the new encoding has its mode in bits 7:6
			const bool isStart = ((oldB0 | instr0[pramOfs]) & 0x08) != 0;
			if (isStart && (d0 & 0xc0))
				taintOp();
			else
				taintEram();
		}

	}

	void cacheProgram()
	{
		// Pre-decode
		for (size_t pc = 0; pc < PRAM_SIZE; pc++)
		{
			instrCache[pc] = CSPInstr(instr0[pc], instr1[pc], instr2[pc], sign_extend<16>(coefs[pc]));
			memOffsFlat[pc] = instrCache[pc].memOffs;
		}

		cacheERAM();
		cacheCMP();
		cacheJMP();

    	programTaintedOp = false;
    	programTaintedEram = false;
    	programTaintedMemOffs = false;
	}

	// Cheap path for a pure ERAM address move
	void cacheProgramEramOnly()
	{
		cacheERAM();
		programTaintedEram = false;
	}

	void cacheERAM()
	{
		// Reset the fields this projection owns, so a re-run over a live cache is self-contained
		for (int pc = 0; pc < PRAM_SIZE; pc++)
		{
			CSPInstr &i = instrCache[pc];
			i.eramStartPC = -1;
			i.eramRead = false;
			i.eramWrite = false;
			i.eramBaseAddr = 0;
			i.eramSumVar = false;
			i.eramAbsoluteAddr = false;
			i.eramLatchWrite = false;
			i.eramLatchPos = false;
			i.eramLoRead = false;
			i.eramLoWrite = false;
			i.eramLoBaseAddr = 0;
			i.eramLoSumVar = false;
			i.eramLoAbsoluteAddr = false;
		}

		for (int startPC = 0; startPC < PRAM_SIZE; startPC++)
		{
			const uint8_t eramCtrl = instr0[startPC] & 0xf8;
			if ((eramCtrl & 0x8) == 0)
				continue;

			// Bits 7:6 select the new transfer's mode
			const uint8_t mode = (eramCtrl >> 4) & 0xc;

			uint32_t effectiveAddr = 0;
			for (int stage = 1; stage <= 5; stage++)
			{
				const int pc = startPC + stage;
				if (pc >= PRAM_SIZE)
					break;
				instrCache[pc].eramStartPC = startPC;
				const uint32_t nibble = (instr0[pc] & 0xf8) >> 4;
				effectiveAddr |= nibble << ((stage - 1) << 2);
			}

			const int latchPosPC = startPC + 5;
			if (latchPosPC < PRAM_SIZE)
				instrCache[latchPosPC].eramLatchPos = true;

			const int latchWritePC = startPC + 8;
			if (!Variant::kEramHalfWords && latchWritePC < PRAM_SIZE)
				instrCache[latchWritePC].eramLatchWrite = true;

			// Reads commit at the per-variant kEramReadCommitStage, writes at kEramWriteCommitStage
			const bool isWrite = (mode == 0x4);
			const int commitPC = startPC + (int)(isWrite ? Variant::kEramWriteCommitStage
			                                             : Variant::kEramReadCommitStage);
			if (commitPC >= PRAM_SIZE)
				continue;

			CSPInstr &commitInstr = instrCache[commitPC];
			if (mode == 0x8 || mode == 0xc)
				effectiveAddr &= 1;
			commitInstr.eramBaseAddr = effectiveAddr;
			if (isWrite)
				commitInstr.eramWrite = true;
			else
			{
				commitInstr.eramRead = true;
				// Both add the 0x185/0x18d offset
				commitInstr.eramAbsoluteAddr = mode == 0x8;
				commitInstr.eramSumVar = mode == 0x8 || mode == 0xc;
			}

			if constexpr (Variant::kEramHalfWords)
			{
				const int loPC = startPC + 8;
				CSPInstr &lo = instrCache[loPC];
				lo.eramLoBaseAddr = effectiveAddr;
				lo.eramLoWrite = commitInstr.eramWrite;
				lo.eramLoRead = commitInstr.eramRead;
				lo.eramLoAbsoluteAddr = commitInstr.eramAbsoluteAddr;
				lo.eramLoSumVar = commitInstr.eramSumVar;
			}
		}
	}

	void cacheCMP()
	{
		int opcode5Cycles = 0;

		for (size_t pc = 0; pc < PRAM_SIZE; pc++)
		{
			if (opcode5Cycles != 0)
				opcode5Cycles--;

			if (opcode5Cycles == 6 || opcode5Cycles == 5) instrCache[pc].skippablePos = true;
			if (opcode5Cycles == 6) instrCache[pc].skipFirstPos = true;
			else if (opcode5Cycles != 0 && opcode5Cycles <= 4) instrCache[pc].skippableNeg = true;

			// CMP opcode 5
			if (instrCache[pc].mulShouldClamp5)
				opcode5Cycles = 9;
		}
	}

	void cacheJMP()
	{
		for (size_t pc = 0; pc < PRAM_SIZE; pc++)
		{
			StoreDest dest = instrCache[pc].storeDest;
			if (dest == kStoreJmpAlways || dest == kStoreJmpGT0 || dest == kStoreJmpOVF ||
				dest == kStoreJmpLT0 || dest == kStoreJmpEQ0 || dest == kStoreJmpGE0)
			{
				instrCache[instrCache[pc].coef & (PRAM_SIZE - 1)].jmpDest = true;
			}
		}
	}
	
	inline void sync()
	{
		m_rt->sync();
	}

  	inline void runProgram()
	{
		// noop, implemented in subclasses
	}
};
