cmake_minimum_required(VERSION 3.10)

# JDTools - Roland JD-800 / JD-990 / JD-08 patch conversion library.
# Vendored (unmodified) from https://github.com/sagamusix/JDTools, version 0.20 (1c5cb4e)
# (C) 2022-2026 Johannes Schultz, 3-clause BSD (see LICENSE.md). miniz is MIT.
#
# Only the reusable conversion/reader/writer sources are vendored — the JDTools
# CLI front-end (JDTools.cpp, contains main()) is intentionally omitted; the
# jadeLib::jdImport adapter drives the free functions directly.

project(jdtools)

add_library(jdtools STATIC)

set(SOURCES
	Convert800to990.cpp
	Convert800toVST.cpp
	Convert990to800.cpp
	ConvertVSTto800.cpp
	InputFile.cpp InputFile.hpp
	JD-08.hpp
	JD-800.hpp
	JD-990.hpp
	JDTools.hpp
	PrecomputedTablesVST.hpp
	SVZ.cpp SVZ.hpp
	Utils.hpp
	WaveformNames.hpp
)

target_sources(jdtools PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

# Headers are included as "JD-800.hpp" etc., so expose this directory.
target_include_directories(jdtools PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# the miniz it comes with, moved to ../miniz to be shared
target_link_libraries(jdtools PRIVATE miniz)

set_property(TARGET jdtools PROPERTY FOLDER "3rdparty")

# Vendored third-party code — don't fail the build on its warnings.
if(MSVC)
	target_compile_options(jdtools PRIVATE /W0)
else()
	target_compile_options(jdtools PRIVATE -w)
endif()
