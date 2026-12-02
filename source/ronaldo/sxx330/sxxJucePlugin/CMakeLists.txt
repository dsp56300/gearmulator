cmake_minimum_required(VERSION 3.15)

project(sxxJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	sxxController.cpp sxxController.h
	sxxEditor.cpp sxxEditor.h
	sxxLcd.cpp sxxLcd.h
	sxxLcdMainParam.cpp sxxLcdMainParam.h
	sxxLcdSmall.cpp sxxLcdSmall.h
	sxxMeterLeds.cpp sxxMeterLeds.h
	sxxMidiLed.cpp sxxMidiLed.h
	sxxPatchManager.cpp sxxPatchManager.h
	sxxPluginEditorState.cpp sxxPluginEditorState.h
	sxxPluginProcessor.cpp sxxPluginProcessor.h
)

add_library(sxxJucePlugin STATIC)

target_sources(sxxJucePlugin PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_link_libraries(sxxJucePlugin PUBLIC jucePluginEditorLib sxxLib)

target_include_directories(sxxJucePlugin PUBLIC ../../../JUCE/modules)

target_compile_definitions(sxxJucePlugin PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)

set_property(TARGET sxxJucePlugin PROPERTY FOLDER "Ronaldo")

target_include_directories(sxxJucePlugin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
