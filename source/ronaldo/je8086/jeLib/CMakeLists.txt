cmake_minimum_required(VERSION 3.10)

project(jeLib)

add_library(jeLib STATIC)

set(SOURCES
	device.cpp device.h
	je8086.cpp je8086.h
	je8086devices.cpp je8086devices.h
	je8080devices.h
	jeLcd.cpp jeLcd.h
	jemiditypes.h
	jetypes.h
	../../custom_chips/frameWorkers.h
	rom.cpp rom.h
	romloader.cpp romloader.h
	state.cpp state.h
)

target_sources(jeLib PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

set_property(TARGET jeLib PROPERTY FOLDER "JE8086")

target_link_libraries(jeLib PUBLIC synthLib hardwareLib rLib esp h8300h)

target_include_directories(jeLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

if(BUILD_TESTING)
	# Checks that the ESPs produce the same output with any number of threads, for both the JP-8000 and JP-8080
	# chip layouts. Does not need a ROM.
	add_executable(jeMultiAsicTest multiAsic_test.cpp)
	target_link_libraries(jeMultiAsicTest PRIVATE jeLib)
	set_property(TARGET jeMultiAsicTest PROPERTY FOLDER "JE8086/tests")
	add_test(NAME jeMultiAsicTest COMMAND jeMultiAsicTest)
endif()
