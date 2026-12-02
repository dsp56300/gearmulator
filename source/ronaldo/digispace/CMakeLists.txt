add_subdirectory(digiSpaceLib)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	add_subdirectory(digiSpaceJucePlugin)
endif()
