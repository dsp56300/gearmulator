cmake_minimum_required(VERSION 3.15)

add_subdirectory(common)

# The custom-chip JITs have a back end on some hosts only; custom_chips/jitHost.h decides.
# Ask the header instead of second-guessing it, so asmjit is linked exactly when the code
# uses it and a host without a back end (32-bit, RISC-V, WebAssembly, ...) builds without.
option(CHIPS_FORCE_NO_JIT "Run the custom-chip DSPs on their interpreters even where a JIT back end exists" OFF)
if(CHIPS_FORCE_NO_JIT)
	add_compile_definitions(CHIPS_FORCE_NO_JIT=1)
	set(CHIPS_JIT_ASMJIT FALSE)
else()
	include(CheckCXXSourceCompiles)
	set(CMAKE_REQUIRED_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/custom_chips)
	check_cxx_source_compiles("
		#include \"jitHost.h\"
		#if !CHIPS_JIT_ASMJIT
		#error no asmjit back end on this host
		#endif
		int main() { return 0; }" CHIPS_JIT_ASMJIT)
	unset(CMAKE_REQUIRED_INCLUDES)
endif()
message(STATUS "Custom-chip JIT through asmjit: ${CHIPS_JIT_ASMJIT}")
# The WebAssembly back ends (CHIPS_JIT_WASM in jitHost.h) are built on framework/wasmJit,
# which exists in Emscripten builds only.
if(TARGET wasmJit AND NOT CHIPS_FORCE_NO_JIT)
	set(CHIPS_JIT_WASM TRUE)
else()
	set(CHIPS_JIT_WASM FALSE)
endif()
message(STATUS "Custom-chip JIT through wasmJit: ${CHIPS_JIT_WASM}")

# The TVF is the 88emu MV-30's filter and, with the EP, the JD-990's voice chain
if(${CMAKE_PROJECT_NAME}_SYNTH_88EMU OR ${CMAKE_PROJECT_NAME}_SYNTH_JADE)
	add_subdirectory(custom_chips/tvf)
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_88EMU)
	add_subdirectory(custom_chips/lsp)
	add_subdirectory(custom_chips/xp)
	add_subdirectory(custom_chips/gp)
	add_subdirectory(custom_chips/lp)
	add_subdirectory(custom_chips/rcc)
	add_subdirectory(custom_chips/hg62e33b08f)
	add_subdirectory(custom_chips/la32)
	add_subdirectory(custom_chips/mt32reverb)
	add_subdirectory(88emu)
endif()

# after lsp, whose jitCompileWorkerTest the ESP tests only build when it is missing
if(${CMAKE_PROJECT_NAME}_SYNTH_JE8086)
	add_subdirectory(custom_chips/esp)
	add_subdirectory(je8086)
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_SXX330)
	add_subdirectory(sxx330)
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_OL3S)
	add_subdirectory(ol3s)
endif()

# DigiSpace shares the converter model of the CandyVerb library
if(${CMAKE_PROJECT_NAME}_SYNTH_CANDYVERB OR ${CMAKE_PROJECT_NAME}_SYNTH_DIGISPACE)
	add_subdirectory(custom_chips/mb87126_002)
	add_subdirectory(candyverb)
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_DIGISPACE)
	add_subdirectory(digispace)
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_JADE)
	add_subdirectory(custom_chips/ep)
	add_subdirectory(jade)
endif()
