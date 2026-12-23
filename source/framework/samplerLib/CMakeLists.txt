cmake_minimum_required(VERSION 3.10)

project(samplerLib)

add_library(samplerLib STATIC)

set(SOURCES
	container.cpp container.h
	ensoniq.cpp ensoniq.h
	ensoniqFs.cpp ensoniqFs.h
	types.h
)

target_sources(samplerLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_include_directories(samplerLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

set_property(TARGET samplerLib PROPERTY FOLDER "Gearmulator")
