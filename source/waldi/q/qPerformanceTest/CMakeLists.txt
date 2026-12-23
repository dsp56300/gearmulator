cmake_minimum_required(VERSION 3.10)

project(qPerformanceTest)

add_executable(qPerformanceTest)

set(SOURCES
	qPerformanceTest.cpp
)

target_sources(qPerformanceTest PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

createMacSetupScript("qPerformanceTest")

target_link_libraries(qPerformanceTest PUBLIC mqConsoleLib)

if(UNIX AND NOT APPLE)
	target_link_libraries(qPerformanceTest PUBLIC -static-libgcc -static-libstdc++)
endif()

install(TARGETS qPerformanceTest DESTINATION . COMPONENT GoldfingerPerformanceTest)

if(APPLE)
	installMacSetupScript(. GoldfingerPerformanceTest)
endif()

set_property(TARGET qPerformanceTest PROPERTY FOLDER "WaldorfQ")
