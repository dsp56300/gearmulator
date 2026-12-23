cmake_minimum_required(VERSION 3.15)

project(soniqVxJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
    ../../common/ensoniqJucePluginCommon/ensoniqLcd.cpp
    ../../common/ensoniqJucePluginCommon/ensoniqLcd.h
    soniqVxController.cpp soniqVxController.h
    soniqVxEditor.cpp soniqVxEditor.h
    soniqVxPatchManager.cpp soniqVxPatchManager.h
    soniqVxProgramDumpMapper.cpp soniqVxProgramDumpMapper.h
    soniqVxLua.cpp
    soniqVxPluginEditorState.cpp soniqVxPluginEditorState.h
    soniqVxPluginProcessor.cpp soniqVxPluginProcessor.h
    parameterDescriptions_soniqvx.json
)

set(ASSETS "parameterDescriptions_soniqvx.json")
addSkin("SoniqVX" "heapVX" "skins/heapVX" "heapVX.rml")
list(APPEND SOURCES ${ASSETS_SKINS})

buildSkinHeader()

juce_add_binary_data(soniqVxJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePlugin(soniqVxJucePlugin "SoniqVX" TRUE "Tsvx" soniqVxJucePlugin_BinaryData soniqVxLib soniqVxLib/device.h soniqVxLib::Device)
