cmake_minimum_required(VERSION 3.15)
project(mqJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	PluginProcessor.cpp PluginProcessor.h
	mqController.cpp mqController.h
	mqEditor.cpp mqEditor.h
	mqFrontPanel.cpp mqFrontPanel.h
	mqLcd.cpp mqLcd.h
	mqLcdBase.h
	mqLcdText.cpp mqLcdText.h
	mqPartButton.cpp mqPartButton.h
	mqPartSelect.cpp mqPartSelect.h
	mqPatchManager.cpp mqPatchManager.h
	mqXphorm.cpp mqXphorm.h
	mqXphormMap.cpp mqXphormMap.h
)

add_library(mqJucePlugin STATIC)

target_sources(mqJucePlugin PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_link_libraries(mqJucePlugin PUBLIC jucePluginEditorLib mqLib wJucePlugin)

target_include_directories(mqJucePlugin PUBLIC ../JUCE/modules)

target_compile_definitions(mqJucePlugin PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)

set_property(TARGET mqJucePlugin PROPERTY FOLDER "Vavra")

target_include_directories(mqJucePlugin PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
