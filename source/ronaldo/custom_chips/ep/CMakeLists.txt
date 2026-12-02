cmake_minimum_required(VERSION 3.10)

project(epLib)

# EP: Roland's DPCM sample player / envelope processor (Fujitsu MB87731A in the JD-990). 32 voice contexts,
# per-voice DPCM oscillator plus VCA, host-visible as a register file on the CPU bus.
add_library(epLib STATIC)

set(SOURCES
	ep_emulator.cpp ep_emulator.h
	../pcmInterpolation.h
)

target_sources(epLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET epLib PROPERTY FOLDER "Ronaldo")

target_include_directories(epLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../..)
