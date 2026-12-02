cmake_minimum_required(VERSION 3.10)

project(jadeLib)

add_library(jadeLib STATIC)

set(SOURCES
	device.cpp device.h
	firMagnitudeFit.h
	firmwareHacks.cpp firmwareHacks.h
	firmwareHacksTempPatch.cpp
	firmwareHacksUi.cpp firmwareHacksUi.h
	isp_device.cpp isp_device.h
	jade.cpp jade.h
	jadetypes.h
	jadeSysex.cpp jadeSysex.h
	jdImport.cpp jdImport.h
	jadePresetDecoder.cpp jadePresetDecoder.h
	jadePresetTables.cpp
	jadeFactoryCategories.h
	rom.cpp rom.h
	romloader.cpp romloader.h
	srjvCard.cpp srjvCard.h
	srjvCategories.cpp srjvCategories.h srjvCategoryTables.h
	state.cpp state.h
	sysexRemoteControl.cpp sysexRemoteControl.h
	uiScreenNames.h
)

target_sources(jadeLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET jadeLib PROPERTY FOLDER "Ronaldo/jade")

# synthLib for the Device base class; h8500 for the H8/570 MCU (the
# cached threaded-code core); asmjit + rLib for the (header-only) CSP DSP.
# CSP headers are reached through source/ronaldo, so push that on the include
# path (see ../.. below).
target_link_libraries(jadeLib PUBLIC synthLib hardwareLib h8500 epLib tvfLib asmjit rLib jdtools)

target_include_directories(jadeLib
	PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/.. ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
