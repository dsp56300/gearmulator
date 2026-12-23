cmake_minimum_required(VERSION 3.15)

if(NOT ${CMAKE_PROJECT_NAME}_SYNTH_SONIQVX)
	return()
endif()

add_subdirectory(common/ensoniqCommon)

# ----------------- SoniqVX: VFX, VFX-SD, SD-1

add_subdirectory(soniqvx/soniqVxLib)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(soniqvx/soniqVxJucePlugin)
endif()
