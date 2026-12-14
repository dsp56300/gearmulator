cmake_minimum_required(VERSION 3.10)

# miniz 10.2.0 (MIT, see the top of miniz.c): zlib compatible deflate and inflate. Unmodified, as bundled with JDTools
# 0.20 (1c5cb4e), and shared by everything that needs it.

project(miniz)

add_library(miniz STATIC)

set(SOURCES
	miniz.c miniz.h
)

target_sources(miniz PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_include_directories(miniz PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

set_property(TARGET miniz PROPERTY FOLDER "3rdparty")

# Vendored third-party code - don't fail the build on its warnings.
if(MSVC)
	target_compile_options(miniz PRIVATE /W0)
else()
	target_compile_options(miniz PRIVATE -w)
endif()
