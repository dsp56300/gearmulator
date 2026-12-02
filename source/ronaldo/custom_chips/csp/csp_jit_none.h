#pragma once

// The CSP back end of a host without a code generator (../jitHost.h)

#include "../jitHost.h"
#include "csp_common.h"
#include "csp_base.h"

template <class Variant = CSPVariantSDE>
class CSPJIT : public CSPBase<Variant>
{
public:
  static constexpr chips::JitCompile Compile = chips::JitCompile::None;
  static constexpr bool Available = Compile != chips::JitCompile::None;

  using Base = CSPBase<Variant>;

  explicit CSPJIT(CSPRuntime* _rt = nullptr) : Base(_rt) {}

  bool cacheProgram()
  {
    prepareCompile();
    return false;
  }

  void prepareCompile() { Base::cacheProgram(); }
  bool genProgramFrom(const CSPInstr*, bool) { return false; }
  void runProgram() {}
};
