#pragma once

// The back end of this host (../jitHost.h)
#include "../jitHost.h"
#if CHIPS_JIT_X86_64
#	include "csp_jit_x86.h"
#elif CHIPS_JIT_ARM64
#	include "csp_jit_arm64.h"
#else
#	include "csp_jit_none.h"
#endif
