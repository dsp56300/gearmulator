cmake_minimum_required(VERSION 3.10)

project(ol3sLib)

add_library(ol3sLib STATIC)

set(SOURCES
	ol3s.cpp ol3s.h
	ol3sliveedit.cpp ol3sliveedit.h
	ol3sDevice.h
	ol3s_mcu.h
	ol3smiditypes.h
	ol3ssysex.cpp ol3ssysex.h
	ol3sstate.cpp ol3sstate.h
	ol3sassigntargets.cpp ol3sassigntargets.h
	ol3sfactorypresets.cpp ol3sfactorypresets.h
	ol3sdistortion.h ol3sdistortiondata.h
	pitch_comparator.cpp pitch_comparator.h
	rom.cpp rom.h
	romloader.cpp romloader.h
	frontPanel.cpp frontPanel.h
)

target_sources(ol3sLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET ol3sLib PROPERTY FOLDER "Ronaldo/ol3s")

# synthLib for the Device base class; h8500 for the MCU; asmjit + rLib
# for the (header-only) CSP DSP. CSP headers are reached through
# source/ronaldo, so push that on the include path.
target_link_libraries(ol3sLib PUBLIC synthLib hardwareLib h8500 asmjit rLib)

target_include_directories(ol3sLib
	PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
