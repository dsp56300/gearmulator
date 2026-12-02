cmake_minimum_required(VERSION 3.10)

project(sxxLib)

add_library(sxxLib STATIC)

set(SOURCES
	board.cpp board.h
	device.cpp device.h
	patch.h
	rom.cpp rom.h
	romloader.cpp romloader.h
	srv330miditypes.h
	srv330patch.cpp srv330patch.h
	srv330sysex.cpp srv330sysex.h
	state.h
	frontPanel.cpp frontPanel.h
	types.h
)

target_sources(sxxLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET sxxLib PROPERTY FOLDER "sxx330")

target_link_libraries(sxxLib PUBLIC synthLib hardwareLib v55 rLib)

target_include_directories(sxxLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
