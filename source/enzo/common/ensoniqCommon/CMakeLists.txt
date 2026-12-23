cmake_minimum_required(VERSION 3.10)

project(ensoniqCommon)

add_library(ensoniqCommon STATIC)

set(SOURCES
	es550x.cpp es550x.hpp
	es5505.cpp es5505.hpp
	es5510/es5510.cpp es5510/es5510.hpp
	es5510/es5510_state.hpp
	es5510/es5510_interpreter.cpp
	es5510/es5510_lowering.cpp es5510/es5510_lowering.hpp
	es5510/es5510_mulbias_table.h
	esp/espIr.cpp esp/espIr.hpp esp/espMemory.hpp
	esp/espJit.cpp esp/espJit.hpp esp/espJit_internal.hpp
	esp/espJit_x64.cpp esp/espJit_arm64.cpp
	floppy_image.cpp floppy_image.hpp
	romchecksum.cpp romchecksum.h
	vfxpanel_device.cpp vfxpanel_device.hpp
	vfd_font.cpp vfd_font.h
	wd1772_lite.cpp wd1772_lite.hpp
	vfd_style.h
	vfd_state.h
	vfd_segment_masks.h
)

target_sources(ensoniqCommon PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET ensoniqCommon PROPERTY FOLDER "Ensoniq")
set_property(TARGET ensoniqCommon PROPERTY CXX_STANDARD 20)

target_include_directories(ensoniqCommon PUBLIC
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/es5510
	${CMAKE_CURRENT_SOURCE_DIR}/..
)

# The JIT back end selection (jitHost.h) and the compile worker (jitCompileWorker.h) of the Roland chips
target_include_directories(ensoniqCommon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../../ronaldo/custom_chips)
if(CHIPS_FORCE_NO_JIT)
	target_compile_definitions(ensoniqCommon PRIVATE CHIPS_FORCE_NO_JIT=1)
endif()

find_package(Threads REQUIRED)
target_link_libraries(ensoniqCommon PUBLIC asmjit baseLib samplerLib Threads::Threads)
