cmake_minimum_required(VERSION 3.10)

project(JadeTestConsole)

add_executable(JadeTestConsole)

set(SOURCES
	jadeTestConsole.cpp
)

target_sources(JadeTestConsole PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

createMacSetupScript("JadeTestConsole")

target_link_libraries(JadeTestConsole PUBLIC jadeLib)

if(UNIX AND NOT APPLE)
	target_link_libraries(JadeTestConsole PUBLIC -static-libgcc -static-libstdc++)
endif()

install(TARGETS JadeTestConsole DESTINATION . COMPONENT JadeTestConsole)

if(APPLE)
	installMacSetupScript(. JadeTestConsole)
endif()

set_property(TARGET JadeTestConsole PROPERTY FOLDER "Ronaldo/jade")
