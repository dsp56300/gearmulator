#pragma once

#include <cstring>
#include <memory>
#include <vector>

#include "../jitCompileWorker.h"

#include "csp_interpreter_static.h"
#include "csp_jit.h"

// Runs a CSP program on the JIT when it is compiled and on the static interpreter otherwise
template <class Variant = CSPVariantSDE>
class CSPDispatcher
{
private:
  using Jit = CSPJIT<Variant>;

  struct CompileSnapshot
  {
    std::vector<CSPInstr> instr = std::vector<CSPInstr>(PRAM_SIZE);
    bool baked = false;
  };

  std::unique_ptr<CSPRuntime>                    m_runtime;
  std::unique_ptr<Jit>                           cspJit;
  std::unique_ptr<CSPInterpreterStatic<Variant>> cspStatic;

  bool canJIT = false;
  bool m_autoReJit = true;	// see setAutoReJit()

  // Declared after the engines so that it is destroyed, and its thread joined, before them
  chips::JitCompileWorker<Jit::Compile, CompileSnapshot> m_compiler;

  bool noJit() const { return forceNoJit || !Jit::Available; }

  // [audio thread] prepareCompile() is the decode/taint bookkeeping of a synchronous compile
  void fillSnapshot(CompileSnapshot& _snapshot)
  {
    cspJit->prepareCompile();
    memcpy(_snapshot.instr.data(), cspJit->instrCache, sizeof(CSPInstr) * PRAM_SIZE);
    _snapshot.baked = cspJit->m_memOffsBaked;
  }

  // The program changed: run it on the interpreter now, compile it in the background
  void kickCompile()
  {
    if (noJit())
    {
      canJIT = false;
      return;
    }
    if (cspStatic->programTainted())
      cspStatic->cacheProgram();
    canJIT = false;
    m_compiler.kick([this](CompileSnapshot& _s) { fillSnapshot(_s); });
  }

  inline void pollCompile()
  {
    bool ok = false;
    if (m_compiler.poll([this](CompileSnapshot& _s) { fillSnapshot(_s); }, ok))
      canJIT = ok && !noJit();
  }

public:
  // Force the interpreter and never JIT
  bool forceNoJit = false;
  unsigned long long reJitCount = 0;	// diagnostic: number of JIT recompiles

  // Automatic re-JIT policy
  void setAutoReJit(bool _on) { m_autoReJit = _on; }
  bool autoReJit() const { return m_autoReJit; }

  void setMemOffsBaked(bool _baked) {
    if (cspJit->m_memOffsBaked == _baked)
      return;
    cspJit->m_memOffsBaked = _baked;
    // A pending change (tainted) recompiles with the new mode anyway.
    if (!noJit() && !cspJit->programTainted())
      kickCompile();
  }
  bool memOffsBaked() const { return cspJit->m_memOffsBaked; }

  uint64_t structuralWrites() const { return cspJit->structuralWrites; }

  // diagnostic: true while the JIT engine is the active one
  bool jitActive() const { return canJIT; }

  CSPDispatcher()
    : m_runtime(new CSPRuntime())
    , cspJit(new Jit(m_runtime.get()))	// the arm64 JIT bakes &synthInput[0], so the runtime is bound first
    , cspStatic(new CSPInterpreterStatic<Variant>(m_runtime.get()))
    , m_compiler([this](const CompileSnapshot& _s) { return cspJit->genProgramFrom(_s.instr.data(), _s.baked); })
  {
    // Array memOffs by default
    cspJit->m_memOffsBaked = false;
  }

  CSPDispatcher(const CSPDispatcher&) = delete;
  CSPDispatcher& operator=(const CSPDispatcher&) = delete;

  inline void clear() {
    // Both engines zero the shared runtime; the second time is harmless.
    cspJit->clear();
    cspStatic->clear();
  }

  inline void clearERAM() {
    memset(m_runtime->eram, 0, sizeof(m_runtime->eram));
  }

  // Not hardware: the host has no path to IRAM
  inline void clearIRAM() {
    memset(m_runtime->iram, 0, sizeof(m_runtime->iram));
  }

  // Config register A's load mode
  inline bool isLoadMode() const { return cspStatic->loadMode; }

  inline void hostWrite(size_t address, uint8_t data)
  {
    cspJit->hostWrite(address, data);
    cspStatic->hostWrite(address, data);
  }

  inline uint8_t hostRead(size_t address)
  {
    if (canJIT) return cspJit->hostRead(address);
    else return cspStatic->hostRead(address);
  }

  inline void checkTaint()
  {
    // A structural taint takes effect immediately
    if (m_autoReJit && !noJit() && cspJit->programTainted())
    {
      kickCompile();
      ++reJitCount;
    }

    // Keep the interpreter current when it is the only engine
    if ((noJit() || (!canJIT && !m_compiler.inFlight())) && cspStatic->programTainted())
      cspStatic->cacheProgram();
  }

  inline void sync()
  {
    // Advances the ring positions of the one shared runtime, so exactly once per sample
    cspStatic->sync();
  }

  inline void runProgram()
  {
    pollCompile();
    if (canJIT) cspJit->runProgram();
    else cspStatic->runProgram();
  }

  // Serial I/O lanes of the shared runtime, whichever engine ran this sample.
  inline int32_t* getSIOInput()
  {
    return m_runtime->sioInput;
  }

  inline int32_t* getSIOOutput()
  {
    return m_runtime->sioOutput;
  }

  inline CSPRuntime&       runtime()       { return *m_runtime; }
  inline const CSPRuntime& runtime() const { return *m_runtime; }

  inline const CSPBase<Variant>& base() const { return static_cast<const CSPBase<Variant>&>(*cspStatic); }
  inline CSPBase<Variant>&       base()       { return static_cast<CSPBase<Variant>&>(*cspStatic); }

  inline void setEramConnected(bool connected) {
    cspJit->eramConnected    = connected;
    cspStatic->eramConnected = connected;
  }
  inline void setClearEramOnMute(bool _clear) {
    cspJit->clearEramOnMute    = _clear;
    cspStatic->clearEramOnMute = _clear;
  }
  inline bool programTainted() const { return cspStatic->programTainted(); }
  inline void cacheProgram() {
    if (noJit())
    {
      cspStatic->cacheProgram();
      canJIT = false;
      return;
    }
    kickCompile();
  }
  inline void clearSIO() {
    for (int i = 0; i < 32; ++i)
      m_runtime->sioInput[i] = m_runtime->sioOutput[i] = 0;
  }
};
