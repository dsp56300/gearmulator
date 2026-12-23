cmake_minimum_required(VERSION 3.10)

project(soniqVxLib)

add_library(soniqVxLib STATIC)

set(SOURCES
    device.cpp device.h
    soniqVxMidiTypes.h
    rom.cpp rom.h
    romloader.cpp romloader.h
    firmware.cpp firmware.h
    sysexRemoteControl.cpp sysexRemoteControl.h
    soniqVxDiskImage.cpp soniqVxDiskImage.h
    soniqVxParams.cpp soniqVxParams.h
    programTables.cpp programTables.h
    soniqVxSysex.cpp soniqVxSysex.h
    state.cpp state.h
    soniqVxCore.cpp soniqVxCore.hpp
    soniqVxBoard.cpp soniqVxBoard.h
)

target_sources(soniqVxLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET soniqVxLib PROPERTY FOLDER "Ensoniq")
set_property(TARGET soniqVxLib PROPERTY CXX_STANDARD 20)

target_link_libraries(soniqVxLib PUBLIC hardwareLib ensoniqCommon ptypes synthLib)

target_include_directories(soniqVxLib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)
