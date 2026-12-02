add_subdirectory(candyVerbLib)

if(${CMAKE_PROJECT_NAME}_SYNTH_CANDYVERB AND ${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(candyVerbJucePlugin)
endif()
