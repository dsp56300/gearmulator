#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sstream>
#include <vector>
#include <asmjit/asmjit.h>
#include <asmjit/a64.h>

using namespace asmjit::a64;

#include "../jitHost.h"
#include "csp_common.h"
#include "csp_base.h"

static constexpr bool JIT_DEBUG = false;

static constexpr auto reg_ptr_coefs = x0;
static constexpr auto reg_ptr_iram = x1;
static constexpr auto reg_ptr_eram = x2;
static constexpr auto reg_ptr_sin = x3;
static constexpr auto reg_ptr_sout = x4;
static constexpr auto reg_iramPos = x5;
static constexpr auto reg_eramPos = x6;

static constexpr auto reg_eramWriteLatch = x8;
static constexpr auto reg_eramWriteLatchCurrent = x9;
static constexpr auto reg_eramVarOffset = x10;
static constexpr auto reg_eramVarOffsetCurrent = x11;
static constexpr auto reg_eramReadLatch = x12;
static constexpr auto reg_mulCoefA = x15;
static constexpr auto reg_mulCoefB = x7;
// CSPRuntime::cmpState, kept lazily shifted (see cmpFlush)
static constexpr auto reg_cmpState = x30;

// x19-x24 accs
static constexpr auto reg_acc_start = 19;

static constexpr auto reg_temp0 = x13;
static constexpr auto reg_temp1 = x14;
static constexpr auto reg_temp2 = x26;
static constexpr auto reg_temp3 = x27;
static constexpr auto reg_temp4 = x28;

// Per-sample remaining-instruction counter
static constexpr auto reg_pramCounter = x16;

// Per-frame SynthBus read index (kHasSynthBus variants only)
static constexpr auto reg_synthReadCount = x17;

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
  // Per-compile emission plan
  enum CarryRole
  {
    kCarryAcc0 = 0,	// .. kCarryAcc0+5
    kCarryWL   = 6,	// eramWriteLatch
    kCarryWLC,		// eramWriteLatchCurrent
    kCarryVO,		// eramVarOffset
    kCarryVOC,		// eramVarOffsetCurrent
    kCarryRL,		// eramReadLatch
    kCarryMcA,		// mulCoefA
    kCarryMcB,		// mulCoefB
    kCarryCount
  };

  struct EmitPlan
  {
    bool   needCounter = true;
    bool   hasJump = false;
    bool   closeJumps = false;	// a jump in another's delay slots: declined (see cspScanJumps)
    size_t emitEnd = PRAM_SIZE;
    bool   elideNomac = false;
    int    memOffsBase = -1;	// scavenged reg holding &memOffsFlat[0], -1 = none
    int    satConst = -1;		// scavenged reg holding 0x7fffff, -1 = none
    bool   synthBusUsed = false;
    bool   eramUsed = false;
    bool   mulCoefUsed = false;
    uint16_t carryLoad = 0;
    uint16_t carryStore = 0;
  };
  EmitPlan m_plan;

  // Emission inputs for the CURRENT genProgramFrom call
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

    // Register usage scan (over the emitted window).
    bool temp4Used = false, anySat = false;
    for (size_t pc = 0; pc < p.emitEnd; ++pc)
    {
      const auto& o = m_emitCache[pc];
      // ERAM latch/commit stages run even on nop slots.
      if (o.eramRead || o.eramWrite || o.eramLoRead || o.eramLoWrite || o.eramLatchWrite || o.eramLatchPos ||
          o.storeDest == kStoreERAMTap || o.storeDest == kStoreERAMWriteLatch ||
          o.storeDest == kStoreERAMVarOffset)
        p.eramUsed = true;
      if (o.nop)
        continue;
      if (o.storeDest == kStoreSynthBus)
        p.synthBusUsed = true;
      if (o.mulBFromVariable || o.storeDest == kStoreERAMVarOffset ||
          o.storeDest == kStoreMulCoefA || o.storeDest == kStoreMulCoefB)
        p.mulCoefUsed = true;
      if (o.storeDest == kStoreJmpOVF || o.mulForceNeg || o.mulShouldAbs4 || o.mulShouldAbs8)
        temp4Used = true;
      if (o.storeDest != kStoreNone && o.access.save && o.storeSaturate)
        anySat = true;
    }

    // Cross-sample carry classification
    {
      uint16_t firstRead = 0, touched = 0, written = 0;
      const auto rd = [&](int _r) { if (!(touched & (1u << _r))) { touched |= 1u << _r; firstRead |= 1u << _r; } };
      const auto wr = [&](int _r) { touched |= 1u << _r; written |= 1u << _r; };
      for (size_t pc = 0; pc < p.emitEnd; ++pc)
      {
        const auto& o = m_emitCache[pc];
        // ERAM latch stages, then the commit — before the nop check, exactly like the engines
        if (o.eramLatchWrite) { rd(kCarryWL); wr(kCarryWLC); }
        if (o.eramLatchPos)   { rd(kCarryVO); wr(kCarryVOC); }
        if (o.eramLoWrite || o.eramLoRead)
        {
          if (o.eramLoSumVar) rd(kCarryVOC);
          if (o.eramLoWrite)  rd(kCarryWL);
          rd(kCarryRL); wr(kCarryRL);
        }
        if (o.eramWrite || o.eramRead)
        {
          if (o.eramSumVar) rd(kCarryVOC);
          if constexpr (Variant::kEramHalfWords)
          {
            if (o.eramWrite) rd(kCarryWL);
            rd(kCarryRL); wr(kCarryRL);
          }
          else
          {
            if (o.eramWrite)  rd(kCarryWLC);
            if (o.eramRead)   wr(kCarryRL);
          }
        }
        if (o.nop)
          continue;
        const bool elided = p.elideNomac && o.access.nomac;
        // Store block
        if (o.access.save && o.access.readReg >= 0)
          rd(kCarryAcc0 + o.access.readReg);
        switch (o.storeDest)
        {
        case kStoreERAMTap:         rd(kCarryRL); break;
        case kStoreERAMWriteLatch:  wr(kCarryWL); break;
        case kStoreERAMVarOffset:   wr(kCarryVO); wr(kCarryMcA); wr(kCarryMcB); break;
        case kStoreMulCoefA:        wr(kCarryMcA); break;
        case kStoreMulCoefB:        wr(kCarryMcB); break;
        default: break;
        }
        // The MAC tail (variable-coef read, accumulate, acc write) — elided entirely for dead MACs
        if (elided)
          continue;
        if (o.mulBFromVariable && (o.coef & 7) >= 0x2)
          rd((o.coef & 1) ? kCarryMcB : kCarryMcA);
        if (o.accumulate)
          rd(kCarryAcc0 + o.access.srcReg);
        wr(kCarryAcc0 + o.access.destReg);
      }
      p.carryLoad  = p.hasJump ? touched : firstRead;
      p.carryStore = p.hasJump ? touched : written;
    }

    // Free-register pool, cheapest casualties first
    int pool[9];	// max: x25, x16, x17, x8..x12, x28
    int poolN = 0;
    pool[poolN++] = 25;
    if (!p.needCounter)                              pool[poolN++] = 16;	// reg_pramCounter
    if (!Variant::kHasSynthBus || !p.synthBusUsed)   pool[poolN++] = 17;	// reg_synthReadCount
    if (!p.eramUsed)
      for (int r = 8; r <= 12; ++r)                  pool[poolN++] = r;	// ERAM latches
    if (!temp4Used)                                  pool[poolN++] = 28;	// reg_temp4
    int next = 0;
    if (!m_emitBaked && next < poolN)
      p.memOffsBase = pool[next++];
    if (anySat && next < poolN)
      p.satConst = pool[next++];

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

    // Analyse this program
    planEmit();
    if (m_plan.closeJumps)
      return false;

    // save x19-x28
    m_asm.stp(x29, x30, Mem(sp, -16).pre());   // [sp, #-16]!
    m_asm.mov(x29, sp);
    m_asm.stp(x19, x20, Mem(sp, -16).pre());
    m_asm.stp(x21, x22, Mem(sp, -16).pre());
    m_asm.stp(x23, x24, Mem(sp, -16).pre());
    m_asm.stp(x25, x26, Mem(sp, -16).pre());
    m_asm.stp(x27, x28, Mem(sp, -16).pre());

    // Cross-sample carry (see CSPRuntime)
    constexpr int32_t kCarry = static_cast<int32_t>(offsetof(CSPRuntime, accs));
    m_asm.mov(reg_temp0, reinterpret_cast<uint64_t>(&runtime().accs[0]));
    m_asm.ldr(reg_cmpState, ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, cmpState)) - kCarry));
    m_cmpShift = 0;
    m_cmpMaybe = 0xff;	// the carried compares, bits 0-7 (cspCmpPassEnd)
    m_cmpZero = false;
    if (m_plan.carryLoad != 0)
    {
      for (int i = 0; i < 6; ++i)
        if (m_plan.carryLoad & (1u << (kCarryAcc0 + i)))
          m_asm.ldrsw(GpX(reg_acc_start + i), ptr(reg_temp0, i * 4));
      if (m_plan.carryLoad & (1u << kCarryWL))
        m_asm.ldrsw(reg_eramWriteLatch,        ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramWriteLatch)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryWLC))
        m_asm.ldrsw(reg_eramWriteLatchCurrent, ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramWriteLatchCurrent)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryVO))
        m_asm.ldr  (reg_eramVarOffset,         ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramVarOffset)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryVOC))
        m_asm.ldr  (reg_eramVarOffsetCurrent,  ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramVarOffsetCurrent)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryRL))
        m_asm.ldrsw(reg_eramReadLatch,         ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramReadLatch)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryMcA))
        m_asm.ldrsw(reg_mulCoefA, ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, mulCoefA)) - kCarry));
      if (m_plan.carryLoad & (1u << kCarryMcB))
        m_asm.ldrsw(reg_mulCoefB, ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, mulCoefB)) - kCarry));
    }

    for (size_t pc = 0; pc < m_plan.emitEnd; pc++)
      if (m_emitCache[pc].jmpDest)
        labels[pc] = m_asm.newLabel();
    endLabel = m_asm.newLabel();
    m_stubs.clear();

    // Init per-sample instruction counter
    if (m_plan.needCounter)
      m_asm.mov(reg_pramCounter, Variant::kPramLimit + 1);

    if constexpr (Variant::kHasSynthBus)
    {
      if (m_plan.synthBusUsed)
        m_asm.mov(reg_synthReadCount, 0);
    }

    // Scavenged constants
    if (m_plan.memOffsBase >= 0)
      m_asm.mov(GpX(m_plan.memOffsBase), reinterpret_cast<uint64_t>(&this->memOffsFlat[0]));
    if (m_plan.satConst >= 0)
      m_asm.mov(GpX(m_plan.satConst), 0x7fffff);

    bool ok = true;
    for (size_t pc = 0; pc < m_plan.emitEnd;)
    {
      // A jump target
      if (m_emitCache[pc].jmpDest)
      {
        cmpFlush(m_asm);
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
        emitBudget(m_asm, count);
        cmpTick(count);
        pc += count;
        continue;
      }

      emitBudget(m_asm, 1);
      ok &= emitStep(pc, m_asm);
      ++pc;
    }
    cmpFlush(m_asm);
    m_asm.b(endLabel);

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
        emitBudget(m_asm, 1);
        ok &= emitStep(q, m_asm);
      }
      cmpFlush(m_asm);
      if (q == stub.pc + 3 && q < PRAM_SIZE)
        m_asm.b(labels[stub.target]);
      else
        m_asm.b(endLabel);
    }

    m_asm.bind(endLabel);
    m_asm.mov(reg_temp0, reinterpret_cast<uint64_t>(&runtime().accs[0]));
    m_asm.str(reg_cmpState, ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, cmpState)) - kCarry));

    // Cross-sample carry
    if (m_plan.carryStore != 0)
    {
      for (int i = 0; i < 6; ++i)
        if (m_plan.carryStore & (1u << (kCarryAcc0 + i)))
          m_asm.str(GpX(reg_acc_start + i).w(), ptr(reg_temp0, i * 4));
      if (m_plan.carryStore & (1u << kCarryWL))
        m_asm.str(reg_eramWriteLatch.w(),        ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramWriteLatch)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryWLC))
        m_asm.str(reg_eramWriteLatchCurrent.w(), ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramWriteLatchCurrent)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryVO))
        m_asm.str(reg_eramVarOffset,             ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramVarOffset)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryVOC))
        m_asm.str(reg_eramVarOffsetCurrent,      ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramVarOffsetCurrent)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryRL))
        m_asm.str(reg_eramReadLatch.w(),         ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, eramReadLatch)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryMcA))
        m_asm.str(reg_mulCoefA.w(), ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, mulCoefA)) - kCarry));
      if (m_plan.carryStore & (1u << kCarryMcB))
        m_asm.str(reg_mulCoefB.w(), ptr(reg_temp0, static_cast<int32_t>(offsetof(CSPRuntime, mulCoefB)) - kCarry));
    }

    // restore x19-x28
    m_asm.ldp(x27, x28, Mem(sp, 16).post(0));   // [sp], #16
    m_asm.ldp(x25, x26, Mem(sp, 16).post(0));
    m_asm.ldp(x23, x24, Mem(sp, 16).post(0));
    m_asm.ldp(x21, x22, Mem(sp, 16).post(0));
    m_asm.ldp(x19, x20, Mem(sp, 16).post(0));
    m_asm.ldp(x29, x30, Mem(sp, 16).post(0));
    m_asm.ret(x30);

    // finalize() reports emission errors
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
    CSPRuntime& rt = runtime();
    cspCarryIn(rt, this->carryPlan);
    cspHostPassStart(rt);
    cspFaderTick(rt, muted, this->faderRate);
    if (run) run(coefs, rt.iram, rt.eram, rt.sioInput, rt.sioOutput, rt.iramPos, rt.eramPos);
    cspCarryOut(rt, this->carryPlan);
    cspCmpPassEnd(rt);
    cspSerialPassEnd(rt, this->loadMode);
  }

private:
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

  // Compare state emission (CSPRuntime::cmpState in reg_cmpState)
  uint32_t m_cmpShift = 0;
  uint32_t m_cmpMaybe = 0;
  bool m_cmpZero = false;

  void cmpTick(size_t _count)
  {
    m_cmpShift += static_cast<uint32_t>(_count);
    m_cmpMaybe = _count >= 9 ? 0 : (m_cmpMaybe << _count) & 0x1ff;
  }

  void cmpFlush(Builder& m_asm)
  {
    if (!m_cmpMaybe)
    {
      if (!m_cmpZero)
        m_asm.mov(reg_cmpState, 0);
      m_cmpZero = true;
    }
    else if (m_cmpShift)
    {
      m_asm.lsl(reg_cmpState, reg_cmpState, m_cmpShift);
    }
    m_cmpShift = 0;
  }

  // The +3 reload (cspCmpSkip)
  void cmpReload(Builder& m_asm, GpX _src, uint32_t _bit)
  {
    if (!(m_cmpMaybe & 0x8))
      return;
    cmpFlush(m_asm);
    m_asm.ubfx(reg_temp3, _src, _bit, 1);
    m_asm.bfi(reg_cmpState, reg_temp3, 35, 1);
  }

  typedef void(*Run)(int32_t* coefs, int32_t* iram, int32_t* eram, int32_t* sin, int32_t* sout,
                      uint32_t iramPos, uint32_t eramPos);
  Run run = nullptr;

  bool isPureNop(size_t pc) const
  {
    const auto& instr = m_emitCache[pc];
    return instr.nop && !instr.jmpDest && !instr.eramLatchWrite && !instr.eramLatchPos &&
      !instr.eramWrite && !instr.eramRead && !instr.eramLoWrite && !instr.eramLoRead;
  }

  // Emit reg_temp1 = (iramPos + memOffs) & IRAM_MASK for a plain-IRAM access
  void emitIramAddr(Builder& m_asm, size_t pc)
  {
    if (m_emitBaked)
    {
      m_asm.add(reg_temp1, reg_iramPos, m_emitCache[pc].memOffs);
    }
    else if (m_plan.memOffsBase >= 0)
    {
      m_asm.ldrh(reg_temp1.w(), ptr(GpX(m_plan.memOffsBase), static_cast<int32_t>(pc * 2)));
      m_asm.add(reg_temp1, reg_iramPos, reg_temp1);
    }
    else
    {
      m_asm.mov(reg_temp2, reinterpret_cast<uint64_t>(&this->memOffsFlat[pc]));
      m_asm.ldrh(reg_temp2.w(), ptr(reg_temp2));	// zero-extended 16-bit memOffs
      m_asm.add(reg_temp1, reg_iramPos, reg_temp2);
    }
    m_asm.and_(reg_temp1, reg_temp1, IRAM_MASK);
  }

  void emitBudget(Builder& m_asm, size_t count)
  {
    if (!m_plan.needCounter)
      return;
    cmpFlush(m_asm);
    m_asm.subs(reg_pramCounter, reg_pramCounter, static_cast<uint32_t>(count));
    m_asm.b(CondCode::kLE, endLabel);
  }

  // One ERAM access (CSPBase::eramAccess)
  void emitEramAccess(Builder &m_asm, uint32_t _base, bool _abs, bool _sumVar, bool _write, bool _read, uint32_t _bits, GpX _wdata)
  {
    // uint32_t addr = _base + (int64_t)eramPos;
    m_asm.mov(reg_temp0, _base);
    if (!_abs)
      m_asm.add(reg_temp0, reg_temp0, reg_eramPos);
    if (_sumVar)
    {
      // addr += (eramVarOffsetCurrent & ERAM_VAR_MASK) >> 10;
      m_asm.and_(reg_temp1, reg_eramVarOffsetCurrent, ERAM_VAR_MASK);
      m_asm.lsr(reg_temp1, reg_temp1, 10);
      m_asm.add(reg_temp0, reg_temp0, reg_temp1);
    }
    // addr &= eramMask;
    m_asm.and_(reg_temp0, reg_temp0, eramMask);

    // eramConnected=false (no DRAM)
    if (_bits == 0xffffff)
    {
      if (_write && this->eramConnected)
      {
        // eram[addr] = wdata;
        m_asm.str(_wdata.w(), ptr(reg_ptr_eram, reg_temp0, lsl(2)));
      }
      if (_read)
      {
        if (this->eramConnected)
        {
          // eramReadLatch = sign_extend<24>(eram[addr] & eramDataMask)
          m_asm.ldrsw(reg_eramReadLatch, ptr(reg_ptr_eram, reg_temp0, lsl(2)));
          constexpr uint64_t deadLow = static_cast<uint64_t>(~eramDataMask & 0xffffff);
          if constexpr (deadLow != 0)
            m_asm.and_(reg_eramReadLatch, reg_eramReadLatch, ~deadLow);
        }
        else
        {
          m_asm.mov(reg_eramReadLatch, 0);
        }
      }
      return;
    }

    // One half: x = sign_extend<24>((x & keep) | (y & _bits)).
    const uint64_t keep = 0xffffff & ~_bits;
    const auto merge = [&](GpX _dst, GpX _x, GpX _y)
    {
      m_asm.and_(reg_temp1, _x, keep);
      m_asm.and_(reg_temp2, _y, _bits);
      m_asm.orr(_dst, reg_temp1, reg_temp2);
      m_asm.sbfx(_dst, _dst, 0, 24);
    };
    if (_write)
    {
      if (this->eramConnected)
      {
        m_asm.ldrsw(reg_temp1, ptr(reg_ptr_eram, reg_temp0, lsl(2)));
        merge(reg_temp1, reg_temp1, _wdata);
        m_asm.str(reg_temp1.w(), ptr(reg_ptr_eram, reg_temp0, lsl(2)));
      }
      merge(reg_eramReadLatch, reg_eramReadLatch, _wdata);
    }
    if (_read)
    {
      if (this->eramConnected)
      {
        m_asm.ldrsw(reg_temp2, ptr(reg_ptr_eram, reg_temp0, lsl(2)));
        constexpr uint64_t deadLow = static_cast<uint64_t>(~eramDataMask & 0xffffff);
        if constexpr (deadLow != 0)
          m_asm.and_(reg_temp2, reg_temp2, ~deadLow);
        merge(reg_eramReadLatch, reg_eramReadLatch, reg_temp2);
      }
      else
      {
        m_asm.and_(reg_eramReadLatch, reg_eramReadLatch, keep);
        m_asm.sbfx(reg_eramReadLatch, reg_eramReadLatch, 0, 24);
      }
    }
  }

  bool emitStep(size_t pc, Builder &m_asm)
  {
    const CSPInstr &currentInstr = m_emitCache[pc];

    cmpTick(1);

    // ERAM
		if (currentInstr.eramLatchWrite)
    {
			// eramWriteLatchCurrent = eramWriteLatch;
      m_asm.mov(reg_eramWriteLatchCurrent, reg_eramWriteLatch);
    }
		if (currentInstr.eramLatchPos)
    {
			// eramVarOffsetCurrent = eramVarOffset;
      m_asm.mov(reg_eramVarOffsetCurrent, reg_eramVarOffset);
    }
		
    if constexpr (Variant::kEramHalfWords)
    {
      if (currentInstr.eramLoWrite || currentInstr.eramLoRead)
        emitEramAccess(m_asm, currentInstr.eramLoBaseAddr, currentInstr.eramLoAbsoluteAddr, currentInstr.eramLoSumVar,
                       currentInstr.eramLoWrite, currentInstr.eramLoRead, 0x000fff, reg_eramWriteLatch);
      if (currentInstr.eramWrite || currentInstr.eramRead)
        emitEramAccess(m_asm, currentInstr.eramBaseAddr, currentInstr.eramAbsoluteAddr, currentInstr.eramSumVar,
                       currentInstr.eramWrite, currentInstr.eramRead, 0xfff000, reg_eramWriteLatch);
    }
    else if (currentInstr.eramWrite || currentInstr.eramRead)
      emitEramAccess(m_asm, currentInstr.eramBaseAddr, currentInstr.eramAbsoluteAddr, currentInstr.eramSumVar,
                     currentInstr.eramWrite, currentInstr.eramRead, 0xffffff, reg_eramWriteLatchCurrent);

    if (currentInstr.nop) return true;

    // Dead MAC
    const bool elideMac = m_plan.elideNomac && currentInstr.access.nomac;

    int  pendingJumpTarget = -1;
    bool pendingJumpCond   = false;

    // Store
		if (currentInstr.storeDest != kStoreNone)
		{
      if (currentInstr.access.save)
      {
        // Load raw acc into temp0 (used by every saturate/sign-extend path below).
        m_asm.mov(reg_temp0, GpX(currentInstr.access.readReg + reg_acc_start));

        // For kStoreJmpOVF, derive ovf BEFORE the saturate clobbers it
        if (currentInstr.storeDest == kStoreJmpOVF)
        {
          m_asm.sbfx(reg_temp1, reg_temp0, 0, 24);
          m_asm.cmp(reg_temp1, reg_temp0);
          m_asm.cset(reg_temp4, CondCode::kNE);
        }

        if (currentInstr.storeSaturate)
        {
          // mulInputA_24 = clamp_bits<24>(mulInputA_24)
          GpX satC = GpX(14);	// reg_temp1
          if (m_plan.satConst >= 0)
            satC = GpX(m_plan.satConst);
          else
            m_asm.mov(reg_temp1, 0x7fffff);
          m_asm.cmn(reg_temp0, 0x800000);
          m_asm.csinv(reg_temp0, reg_temp0, satC, CondCode::kGE);
          m_asm.cmp(reg_temp0, satC);
          m_asm.csel(reg_temp0, reg_temp0, satC, CondCode::kLE);
        }
        else
        {
          // mulInputA_24 = sign_extend<24>(mulInputA_24);
          m_asm.sbfx(reg_temp0, reg_temp0, 0, 24);
        }

        cmpReload(m_asm, reg_temp0, 63);

        if (currentInstr.storeDest == kStoreERAMVarOffset)
        {
          // eramVarOffset = (readAcc & ~0xffffff) | (mulInputA_24 & 0xffffff)
          const GpX acc = GpX(currentInstr.access.readReg + reg_acc_start);
          if (currentInstr.storeSaturate)
          {
            m_asm.and_(reg_eramVarOffset, acc, ~uint64_t(0xffffff));
            m_asm.bfxil(reg_eramVarOffset, reg_temp0, 0, 24);
          }
          else
            m_asm.mov(reg_eramVarOffset, acc);
        }
      }
      else
      {
        // read iram?
      }

			switch (currentInstr.storeDest)
			{
			case kStoreSynthBus:
        if constexpr (Variant::kHasSynthBus)
        {
          m_asm.and_(reg_temp1, reg_synthReadCount, 31);                            // idx = count & 31
          m_asm.mov(reg_temp2, reinterpret_cast<uint64_t>(&runtime().synthInput[0]));// shared-runtime synthInput ptr
          m_asm.ldrsw(reg_temp0, ptr(reg_temp2, reg_temp1, lsl(2)));                // temp0 = synth[idx]
          m_asm.add(reg_synthReadCount, reg_synthReadCount, 1);                     // count++
        }
        else
        {
          m_asm.mov(reg_temp0, -0x800000);
        }
        emitIramAddr(m_asm, pc);
        m_asm.str(reg_temp0.w(), ptr(reg_ptr_iram, reg_temp1, lsl(2)));
				break;

			case kStoreIram:
				// writeIramOffset(currentInstr.memOffs, mulInputA_24);
        emitIramAddr(m_asm, pc);
        m_asm.str(reg_temp0.w(), ptr(reg_ptr_iram, reg_temp1, lsl(2)));
				break;

			case kStoreSerialIn:
				// mulInputA_24 = sioInput[currentInstr.serialIODestSlot]
        if (!elideMac)
          m_asm.ldrsw(reg_temp0, ptr(reg_ptr_sin, currentInstr.serialIODestSlot << 2));
				break;
			case kStoreSerialOut:
				// sioOutput[currentInstr.serialIODestSlot] = mulInputA_24;
				m_asm.str(reg_temp0.w(), ptr(reg_ptr_sout, currentInstr.serialIODestSlot << 2));
				break;

			case kStoreERAMTap:
				// mulInputA_24 = eramReadLatch;
        m_asm.mov(reg_temp0, reg_eramReadLatch);
				// writeIramOffset(currentInstr.memOffs, mulInputA_24);
        emitIramAddr(m_asm, pc);
        m_asm.str(reg_temp0.w(), ptr(reg_ptr_iram, reg_temp1, lsl(2)));
				break;

			case kStoreERAMWriteLatch:
				// eramWriteLatch = mulInputA_24;
        m_asm.mov(reg_eramWriteLatch, reg_temp0);
				break;
			case kStoreERAMVarOffset:
				// eramVarOffset is set above from the accumulator
        if (!currentInstr.access.save)
          m_asm.mov(reg_eramVarOffset, reg_temp0);
				// mulCoefA = (mulInputA_24 & 0x3ff) << 13;
        m_asm.mov(reg_mulCoefA, reg_temp0);
        m_asm.and_(reg_mulCoefA, reg_mulCoefA, 0x3ff);
        m_asm.lsl(reg_mulCoefA, reg_mulCoefA, 13);
				// mulCoefB = mulInputA_24;
        m_asm.mov(reg_mulCoefB, reg_temp0);
				break;
			case kStoreHostInterface:
        m_asm.mov(reg_temp1, &runtime().hostRegister);
        m_asm.str(reg_temp0.w(), ptr(reg_temp1));
        if (m_plan.hasJump && Variant::kHostReadbackSlots < Variant::kPramLimit)
        {
          asmjit::Label late = m_asm.newLabel();
          m_asm.cmp(reg_pramCounter, static_cast<uint32_t>(Variant::kPramLimit - Variant::kHostReadbackSlots));
          m_asm.b(CondCode::kLE, late);
          m_asm.mov(reg_temp1, &runtime().hostReadback);
          m_asm.str(reg_temp0.w(), ptr(reg_temp1));
          m_asm.bind(late);
        }
        else if (static_cast<int64_t>(pc) < Variant::kHostReadbackSlots || Variant::kHostReadbackSlots >= Variant::kPramLimit)
        {
          m_asm.mov(reg_temp1, &runtime().hostReadback);
          m_asm.str(reg_temp0.w(), ptr(reg_temp1));
        }
				break;
			case kStoreMulCoefA:
				// mulCoefA = mulInputA_24;
        m_asm.mov(reg_mulCoefA, reg_temp0);
				break;
			case kStoreMulCoefB:
				// mulCoefB = mulInputA_24;
        m_asm.mov(reg_mulCoefB, reg_temp0);
				break;

			case kStoreJmpAlways:
        pendingJumpTarget = currentInstr.coef & 0x3ff;
				break;
			case kStoreJmpGT0:
        m_asm.cmp(reg_temp0, 0);
        m_asm.cset(reg_temp1, CondCode::kGT);
        m_asm.str(reg_temp1, Mem(sp, -16).pre());
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;
			case kStoreJmpOVF:
        m_asm.str(reg_temp4, Mem(sp, -16).pre());	// ovf predicate from the save block
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;
			case kStoreJmpLT0:
        m_asm.cmp(reg_temp0, 0);
        m_asm.cset(reg_temp1, CondCode::kLT);
        m_asm.str(reg_temp1, Mem(sp, -16).pre());
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;
			case kStoreJmpEQ0:
        m_asm.cmp(reg_temp0, 0);
        m_asm.cset(reg_temp1, CondCode::kEQ);
        m_asm.str(reg_temp1, Mem(sp, -16).pre());
        pendingJumpTarget = currentInstr.coef & 0x3ff;
        pendingJumpCond = true;
				break;
			case kStoreJmpGE0:
        m_asm.cmp(reg_temp0, 0);
        m_asm.cset(reg_temp1, CondCode::kGE);
        m_asm.str(reg_temp1, Mem(sp, -16).pre());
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
        cmpReload(m_asm, GpX(currentInstr.access.readReg + reg_acc_start), currentInstr.storeSaturate ? 63 : 23);
      if (!elideMac)
      {
        // mulInputA_24 = readIramOffset(currentInstr.memOffs);
        emitIramAddr(m_asm, pc);
        m_asm.ldrsw(reg_temp0, ptr(reg_ptr_iram, reg_temp1, lsl(2)));
      }
		}

    // Dead MAC
    if (elideMac)
      return true;

    // Immediate load coef
    if (currentInstr.useImm)
    {
      // mulInputA_24 = currentInstr.imm;
      m_asm.mov(reg_temp0, currentInstr.imm);
    }

    // Custom coef mult
    if (currentInstr.mulBFromVariable)
    {
      switch (currentInstr.coef & 7)
      {
      case 0x1:
        // mulInputB_16 = faderGain << 4;
        m_asm.mov(reg_temp2, &runtime().faderGain);
        m_asm.ldr(reg_temp1.w(), ptr(reg_temp2));
        m_asm.lsl(reg_temp1, reg_temp1, 4);
        break;
      case 0x2:
        m_asm.mov(reg_temp1, reg_mulCoefA);
        break;
      case 0x3:
        m_asm.mov(reg_temp1, reg_mulCoefB);
        break;
      case 0x4:
        // mulInputB_16 = ~(mulCoefA >> 8);
        m_asm.asr(reg_temp1, reg_mulCoefA, 8);
        m_asm.mvn(reg_temp1, reg_temp1);
        break;
      case 0x5:
        // mulInputB_16 = ~(mulCoefB >> 8);
        m_asm.asr(reg_temp1, reg_mulCoefB, 8);
        m_asm.mvn(reg_temp1, reg_temp1);
        break;
      case 0x6:
        // mulInputB_16 = mulCoefA >> 8;
        m_asm.asr(reg_temp1, reg_mulCoefA, 8);
        break;
      case 0x7:
        // mulInputB_16 = mulCoefB >> 8;
        m_asm.asr(reg_temp1, reg_mulCoefB, 8);
        break;
      default:
        m_asm.ldrsw(reg_temp1, ptr(reg_ptr_coefs, pc << 2)); // invalid?
        break;
      }
    }
    else
    {
      // int64_t mulInputB_16 = currentInstr.coef
      m_asm.ldrsw(reg_temp1, ptr(reg_ptr_coefs, pc << 2));
    }

    // CMP opcode 5 (cspCmpSkip)
    if (m_cmpMaybe & kCmpZone)
    {
      cmpFlush(m_asm);
      m_asm.eor(reg_temp3, reg_cmpState, kCmpPosZone);
      m_asm.and_(reg_temp3, reg_cmpState, reg_temp3, lsr(32));
      m_asm.tst(reg_temp3, kCmpZone);
      const GpX zeroed = currentInstr.mulBFromVariable ? reg_temp0 : reg_temp1;
      m_asm.csel(zeroed, xzr, zeroed, CondCode::kNE);
    }

    if (currentInstr.mulBFromVariable && ((currentInstr.coef & 7) == 2 || (currentInstr.coef & 7) == 3))
    {
      asmjit::Label L2 = m_asm.newLabel();
      asmjit::Label L3 = m_asm.newLabel();

      m_asm.eon(reg_temp3, reg_temp1, reg_temp1, asr(63));
      m_asm.asr(reg_temp3, reg_temp3, 8);
      m_asm.tbnz(reg_temp1, 63, L2);
      m_asm.add(reg_temp3, reg_temp3, 32768);
      m_asm.mul(reg_temp2, reg_temp3, reg_temp0);
      m_asm.b(L3);
      m_asm.bind(L2);
      m_asm.mov(reg_temp1, 32769);
      m_asm.add(reg_temp3, reg_temp3, reg_temp1);
      m_asm.mneg(reg_temp2, reg_temp0, reg_temp3);
      m_asm.bind(L3);
    }
    else if (currentInstr.mulBFromVariable)
    {
      // Variable B sources can exceed 16 bits
      m_asm.and_(reg_temp1, reg_temp1, MUL_MASK_B);
      m_asm.lsl(reg_temp1, reg_temp1, 64-MUL_BITS_B);
      m_asm.asr(reg_temp1, reg_temp1, 64-MUL_BITS_B);
      m_asm.mul(reg_temp2, reg_temp0, reg_temp1);
    }
    else
    {
      // Plain coefficient
      m_asm.mul(reg_temp2, reg_temp0, reg_temp1);
    }

    if (currentInstr.mulShouldAbs4 || currentInstr.mulShouldAbs8)
    {
      // Sign-magnitude abs
      m_asm.eor(reg_temp3, reg_temp0, reg_temp1);	// finalSign in bit 63
      m_asm.cmp(reg_temp2, 0);
      m_asm.cset(reg_temp4, CondCode::kEQ);			// product == 0
      m_asm.eor(reg_temp2, reg_temp2, reg_temp2, asr(63));
      m_asm.and_(reg_temp4, reg_temp4, reg_temp3, lsr(63));	// zero && finalSign
      m_asm.sub(reg_temp2, reg_temp2, reg_temp4);	// 0 -> -1 in that case
    }

    if (currentInstr.mulForceNeg)
    {
      // if (reg_temp2 >= 0) reg_temp2 = ~reg_temp2;
      m_asm.eon(reg_temp2, reg_temp2, reg_temp2, asr(63));
      // reg_temp2 &= MUL_MASK_R;
      m_asm.and_(reg_temp2, reg_temp2, MUL_MASK_R);

      m_asm.mov(reg_temp3, 0x3fffffffffLL);

      // if (A == 0): temp2 = (B < 0) ? -0x4000000000 : 0x3fffffffff
      m_asm.cmp(reg_temp1, 0);
      m_asm.csinv(reg_temp4, reg_temp3, reg_temp3, CondCode::kGE);
      m_asm.cmp(reg_temp0, 0);
      m_asm.csel(reg_temp2, reg_temp4, reg_temp2, CondCode::kEQ);

      // if (B == 0): temp2 = (A < 0) ? -0x4000000000 : 0x3fffffffff
      m_asm.cmp(reg_temp0, 0);
      m_asm.csinv(reg_temp4, reg_temp3, reg_temp3, CondCode::kGE);
      m_asm.cmp(reg_temp1, 0);
      m_asm.csel(reg_temp2, reg_temp4, reg_temp2, CondCode::kEQ);
    }


    // Post multiplier scaler mulResult >>= currentInstr.scalerAmnt
    m_asm.asr(reg_temp2, reg_temp2, currentInstr.scalerAmnt);

    const GpX destAcc = GpX(currentInstr.access.destReg + reg_acc_start);
    if (currentInstr.accumulate)
    {
      // sumResult = accs[currentInstr.access.srcReg] + mulResult;
      m_asm.add(reg_temp2, reg_temp2, GpX(currentInstr.access.srcReg + reg_acc_start));
    }
    m_asm.sbfx(destAcc, reg_temp2, 0, ACC_BITS);

		// CMP opcode 5 (cspCmpLatch)
    if (currentInstr.mulShouldClamp5)
    {
      cmpFlush(m_asm);
      m_asm.orr(reg_cmpState, reg_cmpState, 1);
      m_asm.lsr(reg_temp3, destAcc, 63);
      m_asm.bfi(reg_cmpState, reg_temp3, 32, 1);
      m_cmpMaybe |= 1;
      m_cmpZero = false;
    }

    // Deferred jump
    if (pendingJumpTarget >= 0)
    {
      cmpFlush(m_asm);
      JumpStub stub;
      stub.label = m_asm.newLabel();
      stub.pc = pc;
      stub.target = static_cast<size_t>(pendingJumpTarget);
      stub.cmpMaybe = m_cmpMaybe;
      stub.cmpZero = m_cmpZero;
      m_stubs.push_back(stub);
      if (pendingJumpCond)
      {
        m_asm.ldr(reg_temp0, Mem(sp, 16).post(0));
        m_asm.cbnz(reg_temp0, stub.label);
      }
      else
      {
        m_asm.b(stub.label);
      }
    }

    return true;
  }
};
