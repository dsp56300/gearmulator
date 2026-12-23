cmake_minimum_required(VERSION 3.15)
project(wJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	wController.cpp wController.h
	wPatchManager.cpp wPatchManager.h
)

add_library(wJucePlugin STATIC)

target_sources(wJucePlugin PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_link_libraries(wJucePlugin PUBLIC jucePluginEditorLib)
target_link_libraries(wJucePlugin PRIVATE wLib)

target_compile_definitions(wJucePlugin PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)

set_property(TARGET wJucePlugin PROPERTY FOLDER "Waldorf")

target_include_directories(wJucePlugin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
