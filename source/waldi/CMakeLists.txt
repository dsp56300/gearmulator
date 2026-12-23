cmake_minimum_required(VERSION 3.15)

add_subdirectory(common/wLib EXCLUDE_FROM_ALL)

if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
	# what the plugins of the Waldorf products share, built when one of them links it
	add_subdirectory(common/wJucePlugin EXCLUDE_FROM_ALL)
endif()

# ----------------- Vavra (microQ) / Goldfinger (Q) - shared mqLib + code base

if(${CMAKE_PROJECT_NAME}_SYNTH_VAVRA OR ${CMAKE_PROJECT_NAME}_SYNTH_GOLDFINGER)
	add_subdirectory(common/mqLib EXCLUDE_FROM_ALL)
	add_subdirectory(common/mqConsoleLib EXCLUDE_FROM_ALL)
	add_subdirectory(microq/mqTestConsole)
	add_subdirectory(microq/mqPerformanceTest)
	add_subdirectory(q/qPerformanceTest)

	if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
		# shared plugin code base; each edition is a thin wrapper (like Osirus/OsTIrus around virusJucePlugin)
		add_subdirectory(common/mqJucePlugin EXCLUDE_FROM_ALL)
		if(${CMAKE_PROJECT_NAME}_SYNTH_VAVRA)
			add_subdirectory(microq/vavraJucePlugin)
		endif()
		if(${CMAKE_PROJECT_NAME}_SYNTH_GOLDFINGER)
			add_subdirectory(q/goldfingerJucePlugin)
		endif()
	endif()
endif()

# ----------------- Xenia

if(${CMAKE_PROJECT_NAME}_SYNTH_XENIA)
	add_subdirectory(xt/xtLib EXCLUDE_FROM_ALL)
	add_subdirectory(xt/xtTestConsole)

	if(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN)
		add_subdirectory(xt/xtJucePlugin)
	endif()
endif()

if(${CMAKE_PROJECT_NAME}_SYNTH_VAVRA OR ${CMAKE_PROJECT_NAME}_SYNTH_XENIA)
	add_subdirectory(common/wFlashTest)
endif()

if(TARGET mqJucePlugin OR TARGET xtJucePlugin)
	add_subdirectory(common/wPatchManagerTest)
endif()
