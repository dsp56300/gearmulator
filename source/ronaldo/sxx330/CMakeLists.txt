cmake_minimum_required(VERSION 3.15)

add_subdirectory(sxxLib)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(sxxJucePlugin)       # shared JUCE base lib (Processor / Controller / Editor / PatchManager)
	add_subdirectory(srv330JucePlugin)
	add_subdirectory(sde330JucePlugin)
	add_subdirectory(sdx330JucePlugin)
endif()
