cmake_minimum_required(VERSION 3.10)

project(novaLib)

add_library(novaLib STATIC)

set(SOURCES
	novadevice.cpp novadevice.h
	novadumplayout.cpp novadumplayout.h
	novadsp.cpp novadsp.h
	novaflash.cpp novaflash.h
	novafrontpanel.cpp novafrontpanel.h
	novahardware.cpp novahardware.h
	novahdi08.cpp novahdi08.h
	novamc.cpp novamc.h
	novamidi.cpp novamidi.h
	novamiditypes.cpp novamiditypes.h
	novapal.cpp novapal.h
	novaparam.cpp novaparam.h
	novaparams.cpp novaparams.h
	novarom.cpp novarom.h
	novaromloader.cpp novaromloader.h
	novastate.cpp novastate.h
	novatypes.h
	novavoicefeed.cpp novavoicefeed.h
)

target_sources(novaLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_link_libraries(novaLib PUBLIC synthLib dsp56kEmu h8300h hardwareLib)

if(DSP56300_DEBUGGER)
	target_link_libraries(novaLib PUBLIC dsp56kDebugger)
endif()

set_property(TARGET novaLib PROPERTY FOLDER "Nova")

target_include_directories(novaLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
