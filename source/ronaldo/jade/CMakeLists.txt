cmake_minimum_required(VERSION 3.15)

add_subdirectory(jadeLib)
add_subdirectory(jadeTestConsole)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(jadeJucePlugin)
endif()
