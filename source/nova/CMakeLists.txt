cmake_minimum_required(VERSION 3.15)

if(${CMAKE_PROJECT_NAME}_SYNTH_NOVA)
	add_subdirectory(novaLib)
	add_subdirectory(novaTestConsole)

	if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
		add_subdirectory(novaJucePlugin)
	endif()
endif()
