cmake_minimum_required(VERSION 3.15)

# The DSP56300 emulator has its own test suite and nearly every product uses it, so it stays in ALL. Every other core
# is built only when a product links it

add_subdirectory(dsp56300/source)

add_subdirectory(mc68k EXCLUDE_FROM_ALL)

# mc68k does not declare an include root of its own, so #include "mc68k/..."
# used to resolve only through the blanket source/ root that baseLib exported.
# Hand it the cpu/ root here until the submodule declares it itself.
target_include_directories(68kEmu PUBLIC ${CMAKE_CURRENT_LIST_DIR})

# A product that uses the ColdFire sets COLDFIRE_TESTS before this, which registers its test
add_subdirectory(coldfire EXCLUDE_FROM_ALL)

# the shared bus, scheduler and device layer of the cached threaded-code cores
if(${CMAKE_PROJECT_NAME}_SYNTH_88EMU OR ${CMAKE_PROJECT_NAME}_SYNTH_JE8086 OR ${CMAKE_PROJECT_NAME}_SYNTH_CANDYVERB
	OR ${CMAKE_PROJECT_NAME}_SYNTH_DIGISPACE OR ${CMAKE_PROJECT_NAME}_SYNTH_OL3S OR ${CMAKE_PROJECT_NAME}_SYNTH_SXX330
	OR ${CMAKE_PROJECT_NAME}_SYNTH_JADE OR ${CMAKE_PROJECT_NAME}_SYNTH_NOVA)
	add_subdirectory(common EXCLUDE_FROM_ALL)
endif()

# the cores of 88emu, their tests are built along with it
if(${CMAKE_PROJECT_NAME}_SYNTH_88EMU)
	add_subdirectory(h8500 EXCLUDE_FROM_ALL)
	add_subdirectory(m6801 EXCLUDE_FROM_ALL)
	add_subdirectory(mcs96 EXCLUDE_FROM_ALL)
	add_subdirectory(sh EXCLUDE_FROM_ALL)
	add_subdirectory(sh2 EXCLUDE_FROM_ALL)
	add_subdirectory(sh3 EXCLUDE_FROM_ALL)
endif()

# the cores of the effect processors, where 88emu has not added them already
if(NOT ${CMAKE_PROJECT_NAME}_SYNTH_88EMU)
	if(${CMAKE_PROJECT_NAME}_SYNTH_CANDYVERB OR ${CMAKE_PROJECT_NAME}_SYNTH_DIGISPACE)
		add_subdirectory(mcs96 EXCLUDE_FROM_ALL)
	endif()
	# the SE-70's H8/520 and the JD-990's H8/510
	if(${CMAKE_PROJECT_NAME}_SYNTH_OL3S OR ${CMAKE_PROJECT_NAME}_SYNTH_JADE)
		add_subdirectory(h8500 EXCLUDE_FROM_ALL)
	endif()
endif()
if(${CMAKE_PROJECT_NAME}_SYNTH_SXX330)
	add_subdirectory(v55 EXCLUDE_FROM_ALL)
endif()

# the JE8086's H8/3002 and the BlueGiant's H8/3003
if(${CMAKE_PROJECT_NAME}_SYNTH_JE8086 OR ${CMAKE_PROJECT_NAME}_SYNTH_NOVA)
	add_subdirectory(h8300h)
endif()
