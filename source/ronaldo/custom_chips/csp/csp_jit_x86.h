#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sstream>
#include <vector>
#include <asmjit/asmjit.h>
#include <asmjit/x86.h>

using namespace asmjit::x86;

#include "../jitHost.h"
#include "csp_common.h"
#include "csp_base.h"
#include "common/jit_x64_regpool.h"
#include "common/jit_x64_types.h"

static constexpr bool JIT_DEBUG = false;
static constexpr auto reg_pramCounter = rcx;

template <class Variant = CSPVariantSDE>
class CSPJIT : public CSPBase<Variant>
{
public:
  static constexpr chips::JitCompile Compile = chips::JitCompile::Worker;
  static constexpr bool Available = Compile != chips::JitCompile::None;

  using Base = CSPBase<Variant>;
  using Base::instrCache;
  using Base::coefs;
  using Base::eramMask;
  using Base::eramDataMask;
  using Base::eramConnected;
  using Base::muted;
  using Base::runtime;	// iram/eram/positions + serial+synth I/O live here now

  explicit CSPJIT(CSPRuntime* _rt = nullptr)
    : CSPBase<Variant>(_rt), logger(JIT_DEBUG ? fopen("csp_jit.log", "w") : nullptr)
  {
  }

  // Synchronous compile — decode + emit on the calling thread (standalone / test engines)
  bool cacheProgram()
  {
    prepareCompile();
    if (!genProgramFrom(instrCache, this->m_memOffsBaked))
    {
      if constexpr(JIT_DEBUG) printf("JIT failed\n");
      return false;
    }

    return true;
  }

  // The cheap, audio-thread half of a compile
  void prepareCompile()
  {
    Base::cacheProgram();
    this->carryPlan = assignRegs(instrCache, Variant::kPramLimit);
  }

private:
  struct EmitPlan
  {
    bool   needCounter = true;
    bool   hasJump = false;
    bool   closeJumps = false;	// a jump in another's delay slots: declined (see cspScanJumps)
    size_t emitEnd = PRAM_SIZE;
    bool   elideNomac = false;
  };
  EmitPlan m_plan;

  // Emission inputs for the CURRENT genProgramFrom call — see the arm64 backend
  const CSPInstr* m_emitCache = nullptr;
  bool m_emitBaked = true;

  void planEmit()
  {
    EmitPlan p;
    const CSPJumpScan jumps = cspScanJumps(m_emitCache, Variant::kPramLimit);
    p.hasJump     = jumps.any;
    p.closeJumps  = jumps.any && jumps.close;
    p.needCounter = p.hasJump && (jumps.backward || Variant::kPramLimit < PRAM_SIZE);
    p.emitEnd     = (p.needCounter || p.hasJump) ? PRAM_SIZE : static_cast<size_t>(Variant::kPramLimit);
    p.elideNomac  = !p.hasJump;
    m_plan = p;
  }

public:
  // Emit machine code for the program decoded in _cache
  bool genProgramFrom(const CSPInstr* _cache, const bool _baked) {
    m_emitCache = _cache;
    m_emitBaked = _baked;

    if (run) {
      m_rt.release(run);
      run = nullptr;
    }

    asmjit::CodeHolder code;
    code.init(m_rt.environment());
    if constexpr (JIT_DEBUG) code.setLogger(&logger);

    Builder m_asm(&code);

    if constexpr (JIT_DEBUG) m_asm.addDiagnosticOptions(asmjit::DiagnosticOptions::kValidateAssembler);
    if constexpr (JIT_DEBUG) m_asm.addDiagnosticOptions(asmjit::DiagnosticOptions::kValidateIntermediate);

    if constexpr (JIT_DEBUG)
    {
      fclose(logger._file);
      logger.setFile(fopen("csp_jit.log", "w"));
      logger.log("#### START ####\n");
    }

    // PROLOGUE: Save non-volatile registers
    for (const auto& r : rLib::g_nonVolatileGPs) {
      if (r != rsp)
        m_asm.push(r);
    }

    // Setup base pointer (g_regBasePtr) to point to jitState On Windows
#ifdef _WIN32
    m_asm.mov(rLib::g_regBasePtr, rcx);
#else
    m_asm.mov(rLib::g_regBasePtr, rdi);
#endif

    // Analyse this program
    planEmit();
    if (m_plan.closeJumps)
      return false;

    if (m_plan.needCounter)
      m_asm.mov(reg_pramCounter, Variant::kPramLimit + 1);

    // Create jump labels
    for (size_t pc = 0; pc < m_plan.emitEnd; pc++)
      if (m_emitCache[pc].jmpDest)
        labels[pc] = m_asm.newLabel();
    endLabel = m_asm.newLabel();
    m_stubs.clear();
    m_cmpShift = 0;
    m_cmpMaybe = 0xff;	// the carried compares, bits 0-7 (cspCmpPassEnd)
    m_cmpZero = false;

    // Emit instructions
    bool ok = true;
    {
      rLib::RegPoolX64 m_pool(m_asm, rLib::g_regBasePtr, &jitState);
	  // Keep the five immutable per-call pointers resident
	  auto pinnedCoefs = m_pool.get(&jitState.coefs, true, false);
	  auto pinnedIram = m_pool.get(&jitState.iram, true, false);
	  auto pinnedEram = m_pool.get(&jitState.eram, true, false);
	  auto pinnedSin = m_pool.get(&jitState.sin, true, false);
	  auto pinnedSout = m_pool.get(&jitState.sout, true, false);

	  for (size_t pc = 0; pc < m_plan.emitEnd;)
	  {
		// A jump target
		if (m_emitCache[pc].jmpDest)
		{
			cmpFlush(m_asm, m_pool);
			m_pool.evictAllNonTemp();
			m_asm.bind(labels[pc]);
			m_cmpMaybe = 0x1ff;
			m_cmpZero = false;
		}

		if (isPureNop(pc))
		{
			// A budget exit inside a run must see the compare state of the slots before it
			size_t count = 1;
			if (!(m_plan.needCounter && m_cmpMaybe))
				while (pc + count < m_plan.emitEnd && isPureNop(pc + count))
					++count;
			emitBudget(m_asm, m_pool, count);
			cmpTick(count);
			pc += count;
			continue;
		}

		emitBudget(m_asm, m_pool, 1);
		ok &= emitStep(pc, m_asm, m_pool);
		++pc;
	  }
	  cmpFlush(m_asm, m_pool);
	  m_pool.evictAllNonTemp();
	  m_asm.jmp(endLabel);

	  // A taken jump's delay slots
	  for (size_t i = 0; i < m_stubs.size(); ++i)
	  {
		const JumpStub stub = m_stubs[i];
		m_asm.bind(stub.label);
		m_cmpShift = 0;
		m_cmpMaybe = stub.cmpMaybe;
		m_cmpZero = stub.cmpZero;
		size_t q = stub.pc + 1;
		for (; q <= stub.pc + 2 && q < PRAM_SIZE; ++q)
		{
			emitBudget(m_asm, m_pool, 1);
			ok &= emitStep(q, m_asm, m_pool);
		}
		cmpFlush(m_asm, m_pool);
		m_pool.evictAllNonTemp();
		if (q == stub.pc + 3 && q < PRAM_SIZE)
			m_asm.jmp(labels[stub.target]);
		else
			m_asm.jmp(endLabel);
	  }

      m_asm.bind(endLabel);
    }

    // EPILOGUE: Restore non-volatile registers (in reverse order)
    for (auto it = std::rbegin(rLib::g_nonVolatileGPs); it != std::rend(rLib::g_nonVolatileGPs); ++it) {
      const auto r = *it;
      if (r != rsp)
        m_asm.pop(r);
    }

    m_asm.ret();

    // A failed finalize leaves the program out of the CodeHolder
    ok &= (m_asm.finalize() == asmjit::kErrorOk);

    if (ok)
    {
      const auto err = m_rt.add(&run, &code);
      if (err)
      {
        const auto* const errString = asmjit::DebugUtils::errorAsString(err);
        std::stringstream ss;
        ss << "JIT failed: " << err << " - " << errString;
        const std::string msg(ss.str());
        throw std::runtime_error(msg);
      }
    }

    return ok;
  }

  inline void runProgram() {
    CSPRuntime& rt = runtime();	// shared with the interpreter in a dispatcher
    jitState.coefs = coefs;
    jitState.iram = rt.iram;
    jitState.eram = rt.eram;
    jitState.sin = rt.sioInput;
    jitState.sout = rt.sioOutput;
    jitState.synth = rt.synthInput;
    jitState.memOffsFlat = this->memOffsFlat;
    jitState.synthReadCount = 0;	// per-frame SynthBus read index
    jitState.iramPos = rt.iramPos;
    jitState.eramPos = rt.eramPos;
    cspCarryIn(rt, this->carryPlan);
    cspHostPassStart(rt);
    cspFaderTick(rt, muted, this->faderRate);
    for (int i = 0; i < 6; ++i)
      jitState.accs[i] = rt.accs[i];
    jitState.eramWriteLatch        = rt.eramWriteLatch;
    jitState.eramWriteLatchCurrent = rt.eramWriteLatchCurrent;
    jitState.eramVarOffset         = rt.eramVarOffset;
    jitState.eramVarOffsetCurrent  = rt.eramVarOffsetCurrent;
    jitState.eramReadLatch         = rt.eramReadLatch;
    jitState.mulCoefA  = rt.mulCoefA;
    jitState.mulCoefB  = rt.mulCoefB;
    jitState.cmpState  = static_cast<int64_t>(rt.cmpState);
    if (run) run(&jitState);

    rt.iramPos = static_cast<uint16_t>(jitState.iramPos);
    rt.eramPos = jitState.eramPos;
    // accs/mulCoefs are stored int32-canonical by the emitted code (movsxd)
    for (int i = 0; i < 6; ++i)
      rt.accs[i] = static_cast<int32_t>(jitState.accs[i]);
    rt.eramWriteLatch        = static_cast<int32_t>(jitState.eramWriteLatch);
    rt.eramWriteLatchCurrent = static_cast<int32_t>(jitState.eramWriteLatchCurrent);
    rt.eramVarOffset         = jitState.eramVarOffset;
    rt.eramVarOffsetCurrent  = jitState.eramVarOffsetCurrent;
    rt.eramReadLatch         = static_cast<int32_t>(jitState.eramReadLatch);
    rt.mulCoefA      = static_cast<int32_t>(jitState.mulCoefA);
    rt.mulCoefB      = static_cast<int32_t>(jitState.mulCoefB);
    rt.cmpState      = static_cast<uint64_t>(jitState.cmpState);
    cspCarryOut(rt, this->carryPlan);
    cspCmpPassEnd(rt);
    cspSerialPassEnd(rt, this->loadMode);
  }

private:
struct JitState {
  int64_t accs[6];              // Accumulator pipeline registers (6 virtual regs)
  int64_t eramWriteLatch;       // ERAM write latch
  int64_t eramWriteLatchCurrent;
  int64_t eramVarOffset;
  int64_t eramVarOffsetCurrent;
  int64_t eramReadLatch;
  int64_t mulCoefA;
  int64_t mulCoefB;
  int64_t cmpState;             // CSPRuntime::cmpState, lazily shifted (see cmpFlush)
  int64_t ovfFlag;              // captured before saturate, for kStoreJmpOVF
  // Function arguments - accessed through base pointer
  int32_t* coefs;
  int32_t* iram;
  int32_t* eram;
  int32_t* sin;
  int32_t* sout;
  int32_t* synth;               // -> CSPBase::synthInput (kHasSynthBus variants)
  uint16_t* memOffsFlat;        // -> CSPBase::memOffsFlat (array-mode delay taps)
  uint32_t iramPos;
  uint32_t eramPos;
  uint32_t synthReadCount;      // per-frame SynthBus read index
};
JitState jitState;

asmjit::JitRuntime m_rt;
asmjit::FileLogger logger;
asmjit::Label labels[PRAM_SIZE];
asmjit::Label endLabel;

// A taken jump's delay-slot code, emitted after the main body (see genProgramFrom)
struct JumpStub
{
  asmjit::Label label;
  size_t pc;
  size_t target;
  uint32_t cmpMaybe;
  bool cmpZero;
};
std::vector<JumpStub> m_stubs;

// Compare state emission (jitState.cmpState)
uint32_t m_cmpShift = 0;
uint32_t m_cmpMaybe = 0;
bool m_cmpZero = false;

void cmpTick(size_t _count)
{
  m_cmpShift += static_cast<uint32_t>(_count);
  m_cmpMaybe = _count >= 9 ? 0 : (m_cmpMaybe << _count) & 0x1ff;
}

// Clobbers the flags.
void cmpFlush(Builder& m_asm, rLib::RegPoolX64& m_pool)
{
  if (!m_cmpMaybe)
  {
    if (!m_cmpZero)
    {
      auto c = m_pool.get(&jitState.cmpState, false, true);
      m_asm.xor_(c.r32(), c.r32());
    }
    m_cmpZero = true;
  }
  else if (m_cmpShift)
  {
    auto c = m_pool.get(&jitState.cmpState, true, true);
    m_asm.shl(c.r64(), m_cmpShift);
  }
  m_cmpShift = 0;
}

// The +3 reload (cspCmpSkip)
void cmpReload(Builder& m_asm, rLib::RegPoolX64& m_pool, const asmjit::x86::Gpq& _src, uint32_t _bit)
{
  if (!(m_cmpMaybe & 0x8))
    return;
  cmpFlush(m_asm, m_pool);
  auto c = m_pool.get(&jitState.cmpState, true, true);
  auto t = m_pool.getTemp();
  m_asm.mov(t.r64(), _src);
  m_asm.shr(t.r64(), _bit);
  m_asm.and_(t.r64(), 1);
  m_asm.shl(t.r64(), 35);
  m_asm.btr(c.r64(), 35);
  m_asm.or_(c.r64(), t.r64());
}

typedef void(*Run)(JitState* state);
Run run = nullptr;

  bool isPureNop(size_t pc) const
  {
	const auto& instr = m_emitCache[pc];
	return instr.nop && !instr.jmpDest && !instr.eramLatchWrite && !instr.eramLatchPos &&
		!instr.eramWrite && !instr.eramRead && !instr.eramLoWrite && !instr.eramLoRead;
  }

  // The exit branch lands behind the regpool's scope, so the pool is evicted first
  void emitBudget(Builder& m_asm, rLib::RegPoolX64& m_pool, size_t count)
  {
	if (!m_plan.needCounter)
		return;
	cmpFlush(m_asm, m_pool);
	m_pool.evictAllNonTemp();
	m_asm.sub(reg_pramCounter, static_cast<int32_t>(count));
	m_asm.jle(endLabel);
  }

  // Add memOffs to iramPosReg for a plain-IRAM access
  void emitAddMemOffs(Builder& m_asm, rLib::RegPoolX64& m_pool, size_t pc, rLib::ScopedPooledReg& iramPosReg)
  {
    if (m_emitBaked)
    {
      m_asm.add(iramPosReg, m_emitCache[pc].memOffs);
    }
    else
    {
      auto moPtr = m_pool.get(&jitState.memOffsFlat, true, false);
      auto moReg = m_pool.getTemp();
      m_asm.movzx(moReg.r32(), word_ptr(moPtr, static_cast<int32_t>(pc * 2)));
      m_asm.add(iramPosReg.r32(), moReg.r32());
    }
  }

  // One ERAM access (CSPBase::eramAccess)
  void emitEramAccess(Builder &m_asm, rLib::RegPoolX64& m_pool, uint32_t _base, bool _abs, bool _sumVar, bool _write,
                      bool _read, uint32_t _bits, int64_t* _wdataField)
  {
    // uint32_t addr = _base + (int64_t)eramPos;
    auto temp0 = m_pool.getTemp();
    auto temp1 = m_pool.getTemp();

    m_asm.mov(temp0, _base);

    if (!_abs)
    {
      // eramPos is at offset in JitState, load through g_regBasePtr
      constexpr size_t eramPosOffset = offsetof(JitState, eramPos);
      m_asm.mov(temp1.r32(), ptr(rLib::g_regBasePtr, eramPosOffset));
      m_asm.add(temp0, temp1);
    }
    if (_sumVar)
    {
      // addr += (eramVarOffsetCurrent & ERAM_VAR_MASK) >> 10;
      auto eramVarOffsetCurrent = m_pool.get(&jitState.eramVarOffsetCurrent, true, false);
      m_asm.mov(temp1, eramVarOffsetCurrent);
      m_asm.and_(temp1, ERAM_VAR_MASK);
      m_asm.shr(temp1, 10);
      m_asm.add(temp0, temp1);
    }
    // addr &= eramMask;
    m_asm.and_(temp0, eramMask);

    constexpr size_t eramOffset = offsetof(JitState, eram);

    // eramConnected=false (no DRAM)
    if (_bits == 0xffffff)
    {
      if (_write && eramConnected)
      {
        // eram[addr] = wdata;
        auto wdata = m_pool.get(_wdataField, true, false);
        auto eramPtr = m_pool.getTemp();
        m_asm.mov(eramPtr, ptr(rLib::g_regBasePtr, eramOffset));
        m_asm.mov(ptr(eramPtr, temp0, 2, 0), wdata.r32());
      }
      if (_read)
      {
        auto eramReadLatch = m_pool.get(&jitState.eramReadLatch, false, true);
        if (eramConnected)
        {
          // eramReadLatch = sign_extend<24>(eram[addr] & eramDataMask)
          auto eramPtr = m_pool.getTemp();
          m_asm.mov(eramPtr, ptr(rLib::g_regBasePtr, eramOffset));
          m_asm.movsxd(eramReadLatch, ptr(eramPtr, temp0, 2, 0));
          constexpr uint64_t deadLow = static_cast<uint64_t>(~eramDataMask & 0xffffff);
          if constexpr (deadLow != 0)
            m_asm.and_(eramReadLatch, static_cast<int32_t>(~deadLow));
        }
        else
        {
          m_asm.mov(eramReadLatch, 0);
        }
      }
      return;
    }

    // One half: x = sign_extend<24>((x & keep) | (y & _bits)).
    const int32_t keep = static_cast<int32_t>(0xffffff & ~_bits);
    auto temp2 = m_pool.getTemp();
    const auto merge = [&](const auto& _x, const auto& _y)
    {
      m_asm.and_(_x.r64(), keep);
      m_asm.mov(temp2.r64(), _y.r64());
      m_asm.and_(temp2.r64(), static_cast<int32_t>(_bits));
      m_asm.or_(_x.r64(), temp2.r64());
      m_asm.shl(_x.r64(), 64 - 24);
      m_asm.sar(_x.r64(), 64 - 24);
    };
    auto eramReadLatch = m_pool.get(&jitState.eramReadLatch, true, true);
    if (_write)
    {
      auto wdata = m_pool.get(_wdataField, true, false);
      if (eramConnected)
      {
        auto eramPtr = m_pool.getTemp();
        m_asm.mov(eramPtr, ptr(rLib::g_regBasePtr, eramOffset));
        m_asm.movsxd(temp1.r64(), ptr(eramPtr, temp0, 2, 0));
        merge(temp1, wdata);
        m_asm.mov(ptr(eramPtr, temp0, 2, 0), temp1.r32());
      }
      merge(eramReadLatch, wdata);
    }
    if (_read)
    {
      if (eramConnected)
      {
        auto eramPtr = m_pool.getTemp();
        m_asm.mov(eramPtr, ptr(rLib::g_regBasePtr, eramOffset));
        m_asm.movsxd(temp1.r64(), ptr(eramPtr, temp0, 2, 0));
        constexpr uint64_t deadLow = static_cast<uint64_t>(~eramDataMask & 0xffffff);
        if constexpr (deadLow != 0)
          m_asm.and_(temp1.r64(), static_cast<int32_t>(~deadLow));
        merge(eramReadLatch, temp1);
      }
      else
      {
        m_asm.and_(eramReadLatch.r64(), keep);
        m_asm.shl(eramReadLatch.r64(), 64 - 24);
        m_asm.sar(eramReadLatch.r64(), 64 - 24);
      }
    }
  }

  bool emitStep(size_t pc, Builder &m_asm, rLib::RegPoolX64& m_pool)
  {
    const CSPInstr &currentInstr = m_emitCache[pc];

    cmpTick(1);

    // ERAM
		if (currentInstr.eramLatchWrite)
    {
			// eramWriteLatchCurrent = eramWriteLatch;
      auto eramWriteLatch = m_pool.get(&jitState.eramWriteLatch, true, false);
      auto eramWriteLatchCurrent = m_pool.get(&jitState.eramWriteLatchCurrent, false, true);
      m_asm.mov(eramWriteLatchCurrent.r64(), eramWriteLatch.r64());
    }
		if (currentInstr.eramLatchPos)
    {
			// eramVarOffsetCurrent = eramVarOffset;
      auto eramVarOffset = m_pool.get(&jitState.eramVarOffset, true, false);
      auto eramVarOffsetCurrent = m_pool.get(&jitState.eramVarOffsetCurrent, false, true);
      m_asm.mov(eramVarOffsetCurrent.r64(), eramVarOffset.r64());
    }

    if constexpr (Variant::kEramHalfWords)
    {
      if (currentInstr.eramLoWrite || currentInstr.eramLoRead)
        emitEramAccess(m_asm, m_pool, currentInstr.eramLoBaseAddr, currentInstr.eramLoAbsoluteAddr, currentInstr.eramLoSumVar,
                       currentInstr.eramLoWrite, currentInstr.eramLoRead, 0x000fff, &jitState.eramWriteLatch);
      if (currentInstr.eramWrite || currentInstr.eramRead)
        emitEramAccess(m_asm, m_pool, currentInstr.eramBaseAddr, currentInstr.eramAbsoluteAddr, currentInstr.eramSumVar,
                       currentInstr.eramWrite, currentInstr.eramRead, 0xfff000, &jitState.eramWriteLatch);
    }
    else if (currentInstr.eramWrite || currentInstr.eramRead)
      emitEramAccess(m_asm, m_pool, currentInstr.eramBaseAddr, currentInstr.eramAbsoluteAddr, currentInstr.eramSumVar,
                     currentInstr.eramWrite, currentInstr.eramRead, 0xffffff, &jitState.eramWriteLatchCurrent);

    if (currentInstr.nop) return true;

    // Dead MAC
    const bool elideMac = m_plan.elideNomac && currentInstr.access.nomac;

    int  pendingJumpTarget = -1;
    bool pendingJumpCond   = false;

    // temp0 will hold mulInputA_24 throughout this instruction
    auto temp0 = m_pool.getTemp();
    auto temp1 = m_pool.getTemp();

    // Store
		if (currentInstr.storeDest != kStoreNone)
		{
      if (currentInstr.access.save)
      {
        // mulInputA_24 = accs[currentInstr.access.readReg];
        auto accReg = m_pool.get(&jitState.accs[currentInstr.access.readReg], true, false);
        m_asm.mov(temp0.r64(), accReg.r64());

        // For kStoreJmpOVF, derive ovf BEFORE the saturate clobbers it
        if (currentInstr.storeDest == kStoreJmpOVF)
        {
          auto ovfReg = m_pool.get(&jitState.ovfFlag, false, true);
          m_asm.xor_(ovfReg, ovfReg);
          auto se = m_pool.getTemp();
          m_asm.mov(se, temp0);
          m_asm.shl(se, 64 - 24);
          m_asm.sar(se, 64 - 24);
          m_asm.cmp(se, temp0);
          m_asm.setne(ovfReg.r64().r8());
        }

        if (currentInstr.storeSaturate)
        {
          // mulInputA_24 = clamp_bits<24>(mulInputA_24);
          m_asm.mov(temp1.r64(), -0x800000);
          m_asm.cmp(temp0.r64(), temp1.r64());
          m_asm.cmovl(temp0, temp1);  // if temp0 < -0x800000, temp0 = -0x800000

          m_asm.mov(temp1.r64(), 0x7fffff);
          m_asm.cmp(temp0.r64(), temp1.r64());
          m_asm.cmovg(temp0, temp1);  // if temp0 > 0x7fffff, temp0 = 0x7fffff
        }
        else
        {
          // mulInputA_24 = sign_extend<24>(mulInputA_24)
          m_asm.shl(temp0, 64 - 24);
          m_asm.sar(temp0, 64 - 24);
        }

        cmpReload(m_asm, m_pool, temp0.r64(), 63);

        if (currentInstr.storeDest == kStoreERAMVarOffset)
        {
          // eramVarOffset = (readAcc & ~0xffffff) | (mulInputA_24 & 0xffffff)
          auto eramVarOffset = m_pool.get(&jitState.eramVarOffset, false, true);
          m_asm.mov(eramVarOffset.r64(), accReg.r64());
          if (currentInstr.storeSaturate)
          {
            m_asm.and_(eramVarOffset.r64(), -0x1000000);
            m_asm.mov(temp1.r64(), temp0.r64());
            m_asm.and_(temp1.r64(), 0xffffff);
            m_asm.or_(eramVarOffset.r64(), temp1.r64());
          }
        }
      }
      else
      {
        // read iram?
      }

			switch (currentInstr.storeDest)
			{
			case kStoreSynthBus:
        {
          if constexpr (Variant::kHasSynthBus)
          {
            // temp0 = synthInput[synthReadCount & 31]; synthReadCount++
            constexpr size_t synthOffset = offsetof(JitState, synth);
            constexpr size_t synthCountOffset = offsetof(JitState, synthReadCount);
            auto synthPtr = m_pool.getTemp();
            auto idxReg = m_pool.getTemp();
            auto maskedIdx = m_pool.getTemp();
            m_asm.mov(idxReg.r32(), ptr(rLib::g_regBasePtr, synthCountOffset));
            m_asm.mov(maskedIdx.r32(), idxReg.r32());
            m_asm.and_(maskedIdx.r32(), 31);
            m_asm.mov(synthPtr, ptr(rLib::g_regBasePtr, synthOffset));
            m_asm.movsxd(temp0, ptr(synthPtr, maskedIdx.r64(), 2, 0));  // synth[idx] ×4, sign-ext
            m_asm.add(idxReg.r32(), 1);
            m_asm.mov(ptr(rLib::g_regBasePtr, synthCountOffset), idxReg.r32());
          }
          else
          {
            m_asm.mov(temp0, -0x800000);
          }
          auto iramPosReg = m_pool.getTemp();
          auto iramPtr = m_pool.getTemp();
          constexpr size_t iramPosOffset = offsetof(JitState, iramPos);
          constexpr size_t iramOffset = offsetof(JitState, iram);
          m_asm.mov(iramPosReg.r32(), ptr(rLib::g_regBasePtr, iramPosOffset));
          emitAddMemOffs(m_asm, m_pool, pc, iramPosReg);
          m_asm.and_(iramPosReg, IRAM_MASK);
          m_asm.mov(iramPtr, ptr(rLib::g_regBasePtr, iramOffset));
          m_asm.mov(ptr(iramPtr, iramPosReg, 2, 0), temp0.r32());
        }
				break;

			case kStoreIram:
				// writeIramOffset(currentInstr.memOffs, mulInputA_24);
        {
          auto iramPosReg = m_pool.getTemp();
          auto iramPtr = m_pool.getTemp();
          // Load iramPos from JitState through g_regBasePtr
          constexpr size_t iramPosOffset = offsetof(JitState, iramPos);
          constexpr size_t iramOffset = offsetof(JitState, iram);
          m_asm.mov(iramPosReg.r32(), ptr(rLib::g_regBasePtr, iramPosOffset));
          emitAddMemOffs(m_asm, m_pool, pc, iramPosReg);
          m_asm.and_(iramPosReg, IRAM_MASK);
          m_asm.mov(iramPtr, ptr(rLib::g_regBasePtr, iramOffset));
          m_asm.mov(ptr(iramPtr, iramPosReg, 2, 0), temp0.r32());
        }
				break;

			case kStoreSerialIn:
				// mulInputA_24 = sioInput[currentInstr.serialIODestSlot]
        if (!elideMac)
        {
          constexpr size_t sinOffset = offsetof(JitState, sin);
          auto sinPtr = m_pool.getTemp();
          m_asm.mov(sinPtr, ptr(rLib::g_regBasePtr, sinOffset));
          m_asm.movsxd(temp0, ptr(sinPtr, currentInstr.serialIODestSlot * 4));
        }
				break;

			case kStoreSerialOut:
				// sioOutput[currentInstr.serialIODestSlot] = mulInputA_24;
        {
          constexpr size_t soutOffset = offsetof(JitState, sout);
          auto soutPtr = m_pool.getTemp();
          m_asm.mov(soutPtr, ptr(rLib::g_regBasePtr, soutOffset));
          m_asm.mov(ptr(soutPtr, currentInstr.serialIODestSlot * 4), temp0.r32());
        }
				break;

			case kStoreERAMTap:
        {
          // mulInputA_24 = eramReadLatch;
          auto eramReadLatch = m_pool.get(&jitState.eramReadLatch, true, false);
          m_asm.mov(temp0, eramReadLatch);
          // writeIramOffset(currentInstr.memOffs, mulInputA_24);
          auto iramPosReg = m_pool.getTemp();
          auto iramPtr = m_pool.getTemp();
          constexpr size_t iramPosOffset = offsetof(JitState, iramPos);
          constexpr size_t iramOffset = offsetof(JitState, iram);
          m_asm.mov(iramPosReg.r32(), ptr(rLib::g_regBasePtr, iramPosOffset));
          emitAddMemOffs(m_asm, m_pool, pc, iramPosReg);
          m_asm.and_(iramPosReg, IRAM_MASK);
          m_asm.mov(iramPtr, ptr(rLib::g_regBasePtr, iramOffset));
          m_asm.mov(ptr(iramPtr, iramPosReg, 2, 0), temp0.r32());
        }
				break;

			case kStoreERAMWriteLatch:
        {
          // eramWriteLatch = mulInputA_24;
          auto eramWriteLatch = m_pool.get(&jitState.eramWriteLatch, false, true);
          m_asm.mov(eramWriteLatch, temp0);
        }
				break;

			case kStoreERAMVarOffset:
        {
          // eramVarOffset is set above from the accumulator
          if (!currentInstr.access.save)
          {
            auto eramVarOffset = m_pool.get(&jitState.eramVarOffset, false, true);
            m_asm.mov(eramVarOffset, temp0);
          }

          // mulCoefA = (mulInputA_24 & 0x3ff) << 13;
          auto mulCoefA = m_pool.get(&jitState.mulCoefA, false, true);
          m_asm.mov(mulCoefA, temp0);
          m_asm.and_(mulCoefA, 0x3ff);
          m_asm.shl(mulCoefA, 13);

          auto mulCoefB = m_pool.get(&jitState.mulCoefB, false, true);
          m_asm.movsxd(mulCoefB.r64(), temp0.r32());
        }
				break;

			case kStoreHostInterface:
        {
          auto tempAddr = m_pool.getTemp();
          m_asm.mov(tempAddr, reinterpret_cast<uint64_t>(&runtime().hostRegister));
          m_asm.mov(ptr(tempAddr), temp0.r32());
          if (m_plan.hasJump && Variant::kHostReadbackSlots < Variant::kPramLimit)
          {
            asmjit::Label late = m_asm.newLabel();
            m_asm.cmp(reg_pramCounter, static_cast<int32_t>(Variant::kPramLimit - Variant::kHostReadbackSlots));
            m_asm.jle(late);
            m_asm.mov(tempAddr, reinterpret_cast<uint64_t>(&runtime().hostReadback));
            m_asm.mov(ptr(tempAddr), temp0.r32());
            m_asm.bind(late);
          }
          else if (static_cast<int64_t>(pc) < Variant::kHostReadbackSlots || Variant::kHostReadbackSlots >= Variant::kPramLimit)
          {
            m_asm.mov(tempAddr, reinterpret_cast<uint64_t>(&runtime().hostReadback));
            m_asm.mov(ptr(tempAddr), temp0.r32());
          }
        }
				break;

			case kStoreMulCoefA:
        {
          // mulCoefA = mulInputA_24;
          auto mulCoefA = m_pool.get(&jitState.mulCoefA, false, true);
          m_asm.mov(mulCoefA, temp0);
        }
				break;

			case kStoreMulCoefB:
        {
          // mulCoefB = mulInputA_24;
          auto mulCoefB = m_pool.get(&jitState.mulCoefB, false, true);
          m_asm.mov(mulCoefB, temp0);
        }
				break;

      // Jump instructions COMPUTE their predicate here
			case kStoreJmpAlways:
        pendingJumpTarget = currentInstr.coef & 0x3ff;
				break;

			case kStoreJmpGT0:
        {
          auto p = m_pool.getTemp();
          m_asm.xor_(p, p);
          m_asm.cmp(temp0.r64(), 0);
          m_asm.setg(p.r64().r8());
          m_asm.push(p.r64());
        }
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;

			case kStoreJmpOVF:
        {
          auto p = m_pool.getTemp();
          auto ovfReg = m_pool.get(&jitState.ovfFlag, true, false);
          m_asm.xor_(p, p);
          m_asm.test(ovfReg.r64(), ovfReg.r64());
          m_asm.setnz(p.r64().r8());
          m_asm.push(p.r64());
        }
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;

			case kStoreJmpLT0:
        {
          auto p = m_pool.getTemp();
          m_asm.xor_(p, p);
          m_asm.cmp(temp0.r64(), 0);
          m_asm.setl(p.r64().r8());
          m_asm.push(p.r64());
        }
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;

			case kStoreJmpEQ0:
        {
          auto p = m_pool.getTemp();
          m_asm.xor_(p, p);
          m_asm.cmp(temp0.r64(), 0);
          m_asm.sete(p.r64().r8());
          m_asm.push(p.r64());
        }
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;

			case kStoreJmpGE0:
        {
          auto p = m_pool.getTemp();
          m_asm.xor_(p, p);
          m_asm.cmp(temp0.r64(), 0);
          m_asm.setge(p.r64().r8());
          m_asm.push(p.r64());
        }
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;

			default:
				break;
			}
		}
		else
		{
      if (currentInstr.access.save)
      {
        auto accReg = m_pool.get(&jitState.accs[currentInstr.access.readReg], true, false);
        cmpReload(m_asm, m_pool, accReg.r64(), currentInstr.storeSaturate ? 63 : 23);
      }
      if (!elideMac)
      {
        // mulInputA_24 = readIramOffset(currentInstr.memOffs);
        auto iramPosReg = m_pool.getTemp();
        auto iramPtr = m_pool.getTemp();
        constexpr size_t iramPosOffset = offsetof(JitState, iramPos);
        constexpr size_t iramOffset = offsetof(JitState, iram);
        m_asm.mov(iramPosReg.r32(), ptr(rLib::g_regBasePtr, iramPosOffset));
        emitAddMemOffs(m_asm, m_pool, pc, iramPosReg);
        m_asm.and_(iramPosReg, IRAM_MASK);
        m_asm.mov(iramPtr, ptr(rLib::g_regBasePtr, iramOffset));
        m_asm.movsxd(temp0, ptr(iramPtr, iramPosReg, 2, 0));  // Sign-extended load
      }
		}

    // Dead MAC
    if (elideMac)
      return true;

    // Immediate load coef
    if (currentInstr.useImm)
    {
      // mulInputA_24 = currentInstr.imm;
      m_asm.mov(temp0, currentInstr.imm);
    }

    // Load multiplier input B temp1 will hold mulInputB_16
    if (currentInstr.mulBFromVariable)
    {
      switch (currentInstr.coef & 7)
      {
      case 0x1:
        // mulInputB_16 = faderGain << 4;
        {
          auto tempAddr = m_pool.getTemp();
          m_asm.mov(tempAddr, reinterpret_cast<uint64_t>(&runtime().faderGain));
          m_asm.movsxd(temp1.r64(), ptr(tempAddr));
          m_asm.shl(temp1, 4);
        }
        break;
      case 0x2:
        {
          auto mulCoefA = m_pool.get(&jitState.mulCoefA, true, false);
          m_asm.mov(temp1, mulCoefA);
        }
        break;
      case 0x3:
        {
          auto mulCoefB = m_pool.get(&jitState.mulCoefB, true, false);
          m_asm.mov(temp1, mulCoefB);
        }
        break;
      case 0x4:
        {
          // mulInputB_16 = ~(mulCoefA >> 8);
          auto mulCoefA = m_pool.get(&jitState.mulCoefA, true, false);
          m_asm.mov(temp1, mulCoefA);
          m_asm.sar(temp1, 8);
          m_asm.not_(temp1);
        }
        break;
      case 0x5:
        {
          // mulInputB_16 = ~(mulCoefB >> 8);
          auto mulCoefB = m_pool.get(&jitState.mulCoefB, true, false);
          m_asm.mov(temp1, mulCoefB);
          m_asm.sar(temp1, 8);
          m_asm.not_(temp1);
        }
        break;
      case 0x6:
        {
          // mulInputB_16 = mulCoefA >> 8;
          auto mulCoefA = m_pool.get(&jitState.mulCoefA, true, false);
          m_asm.mov(temp1, mulCoefA);
          m_asm.sar(temp1, 8);
        }
        break;
      case 0x7:
        {
          // mulInputB_16 = mulCoefB >> 8;
          auto mulCoefB = m_pool.get(&jitState.mulCoefB, true, false);
          m_asm.mov(temp1, mulCoefB);
          m_asm.sar(temp1, 8);
        }
        break;
      default:
        // Load from coefficient array
        {
          constexpr size_t coefsOffset = offsetof(JitState, coefs);
          auto coefsPtr = m_pool.getTemp();
          m_asm.mov(coefsPtr, ptr(rLib::g_regBasePtr, coefsOffset));
          m_asm.movsxd(temp1, ptr(coefsPtr, pc * 4));
        }
        break;
      }
    }
    else
    {
      // int64_t mulInputB_16 = currentInstr.coef;
      constexpr size_t coefsOffset = offsetof(JitState, coefs);
      auto coefsPtr = m_pool.getTemp();
      m_asm.mov(coefsPtr, ptr(rLib::g_regBasePtr, coefsOffset));
      m_asm.movsxd(temp1, ptr(coefsPtr, pc * 4));
    }

    // CMP opcode 5 (cspCmpSkip)
    if (m_cmpMaybe & kCmpZone)
    {
      cmpFlush(m_asm, m_pool);
      auto c = m_pool.get(&jitState.cmpState, true, false);
      auto t = m_pool.getTemp();
      auto k = m_pool.getTemp();
      m_asm.mov(t.r64(), c.r64());
      m_asm.mov(k.r64(), kCmpPosZone);
      m_asm.xor_(t.r64(), k.r64());
      m_asm.shr(t.r64(), 32);
      m_asm.and_(t.r64(), c.r64());
      m_asm.xor_(k.r32(), k.r32());
      m_asm.test(t.r64(), static_cast<int32_t>(kCmpZone));
      m_asm.cmovnz(currentInstr.mulBFromVariable ? temp0.r64() : temp1.r64(), k.r64());
    }

    // temp2 will hold the multiplication result
    auto temp2 = m_pool.getTemp();

    // Special interpolation case for coef 0x0002 or 0x0003
    if (currentInstr.mulBFromVariable && ((currentInstr.coef & 7) == 2 || (currentInstr.coef & 7) == 3))
    {
      // Complex interpolation logic from ARM64
      auto temp3 = m_pool.getTemp();
      asmjit::Label L2 = m_asm.newLabel();
      asmjit::Label L3 = m_asm.newLabel();

      // temp3 = temp1 ^ (temp1 >> 63)  (eon in ARM64)
      auto signBit = m_pool.getTemp();
      m_asm.mov(signBit, temp1);
      m_asm.sar(signBit, 63);
      m_asm.not_(signBit);
      m_asm.mov(temp3, temp1);
      m_asm.xor_(temp3, signBit);

      // temp3 >>= 8
      m_asm.sar(temp3, 8);

      // Check sign bit of temp1
      m_asm.test(temp1, temp1);
      m_asm.js(L2);  // Jump if negative

      // Positive path
      m_asm.add(temp3, 32768);
      m_asm.mov(temp2, temp3);
      m_asm.imul(temp2, temp0);
      m_asm.jmp(L3);

      // Negative path
      m_asm.bind(L2);
      m_asm.add(temp3, 32769);
      m_asm.mov(temp2, temp0);
      m_asm.imul(temp2, temp3);
      m_asm.neg(temp2);

      m_asm.bind(L3);
    }
    else if (currentInstr.mulBFromVariable)
    {
      // Variable B sources can exceed 16 bits
      m_asm.shl(temp1, 64 - MUL_BITS_B);
      m_asm.sar(temp1, 64 - MUL_BITS_B);
      m_asm.mov(temp2, temp0);
      m_asm.imul(temp2, temp1);
    }
    else
    {
      // Plain coefficient
      m_asm.mov(temp2, temp0);
      m_asm.imul(temp2, temp1);
    }

    // Absolute value operations
    if (currentInstr.mulShouldAbs4 || currentInstr.mulShouldAbs8)
    {
      // Sign-magnitude abs (see the arm64 backend)
      auto fs = m_pool.getTemp();
      m_asm.mov(fs, temp0);
      m_asm.xor_(fs, temp1);        // finalSign in bit 63
      m_asm.shr(fs, 63);            // 0/1
      auto z = m_pool.getTemp();
      m_asm.xor_(z, z);
      m_asm.test(temp2, temp2);
      m_asm.setz(z.r64().r8());     // product == 0
      m_asm.and_(z, fs);            // zero && finalSign
      auto signBit = m_pool.getTemp();
      m_asm.mov(signBit, temp2);
      m_asm.sar(signBit, 63);
      m_asm.xor_(temp2, signBit);
      m_asm.sub(temp2, z);          // 0 -> -1 in that case
    }

    // Force negative operation
    if (currentInstr.mulForceNeg)
    {
      // if (temp2 >= 0) temp2 = ~temp2
      auto signBit = m_pool.getTemp();
      m_asm.mov(signBit, temp2);
      m_asm.sar(signBit, 63);
      m_asm.not_(signBit);
      m_asm.xor_(temp2, signBit);
      m_asm.mov(signBit, MUL_MASK_R);
      m_asm.and_(temp2, signBit);

      // Zero-input sentinels
      auto posSent = m_pool.getTemp();
      auto negSent = m_pool.getTemp();
      auto sel = m_pool.getTemp();
      m_asm.mov(posSent, 0x3fffffffffLL);
      m_asm.mov(negSent, -0x4000000000LL);

      // if (A == 0): temp2 = (B < 0) ? -0x4000000000 : 0x3fffffffff
      m_asm.test(temp1.r64(), temp1.r64());
      m_asm.mov(sel, posSent);
      m_asm.cmovs(sel, negSent);
      m_asm.test(temp0.r64(), temp0.r64());
      m_asm.cmove(temp2, sel);

      // if (B == 0): temp2 = (A < 0) ? -0x4000000000 : 0x3fffffffff
      m_asm.test(temp0.r64(), temp0.r64());
      m_asm.mov(sel, posSent);
      m_asm.cmovs(sel, negSent);
      m_asm.test(temp1.r64(), temp1.r64());
      m_asm.cmove(temp2, sel);
    }

    // Post multiplier scaler mulResult >>= currentInstr.scalerAmnt
    m_asm.sar(temp2, currentInstr.scalerAmnt);

    {
      if (currentInstr.accumulate)
      {
        // sumResult = accs[currentInstr.access.srcReg] + mulResult;
        auto srcAcc = m_pool.get(&jitState.accs[currentInstr.access.srcReg], true, false);
        m_asm.add(temp2, srcAcc);
      }
      auto destAcc = m_pool.get(&jitState.accs[currentInstr.access.destReg], false, true);
      m_asm.mov(destAcc.r64(), temp2.r64());
      m_asm.shl(destAcc.r64(), 64 - ACC_BITS);
      m_asm.sar(destAcc.r64(), 64 - ACC_BITS);

      // CMP opcode 5 (cspCmpLatch)
      if (currentInstr.mulShouldClamp5)
      {
        cmpFlush(m_asm, m_pool);
        auto c = m_pool.get(&jitState.cmpState, true, true);
        m_asm.mov(temp1.r64(), destAcc.r64());
        m_asm.shr(temp1.r64(), 63);
        m_asm.shl(temp1.r64(), 32);
        m_asm.btr(c.r64(), 32);
        m_asm.or_(c.r64(), 1);
        m_asm.or_(c.r64(), temp1.r64());
        m_cmpMaybe |= 1;
        m_cmpZero = false;
      }
    }

    // Deferred jump
    if (pendingJumpTarget >= 0)
    {
      cmpFlush(m_asm, m_pool);
      JumpStub stub;
      stub.label = m_asm.newLabel();
      stub.pc = pc;
      stub.target = static_cast<size_t>(pendingJumpTarget);
      stub.cmpMaybe = m_cmpMaybe;
      stub.cmpZero = m_cmpZero;
      m_stubs.push_back(stub);
      if (pendingJumpCond)
      {
        auto p = m_pool.getTemp();
        m_asm.pop(p.r64());
        m_asm.test(p.r64(), p.r64());
        m_pool.evictAllNonTemp();
        m_asm.jnz(stub.label);
      }
      else
      {
        m_pool.evictAllNonTemp();
        m_asm.jmp(stub.label);
      }
    }

    return true;
  }
};
