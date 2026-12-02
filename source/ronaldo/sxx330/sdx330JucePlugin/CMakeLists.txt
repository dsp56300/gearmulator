cmake_minimum_required(VERSION 3.15)

project(sdx330JucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_sdx330.json
	Sdx330Processor.cpp   Sdx330Processor.h

	skins/sdxTrancy/sdxTrancy.rml
	skins/sdxTrancy/sdxTrancy.rcss
	skins/sdxTrancy/triplex.rcss
	skins/sdxTrancy/triplex.lua
)

SET(ASSETS "parameterDescriptions_sdx330.json")

addSkin("Triplex-X-330" "sdxTrancy" "skins/sdxTrancy" "sdxTrancy.rml")

buildSkinHeader()

juce_add_binary_data(sdx330JucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePlugin(sdx330JucePlugin "Triplex-X-330" FALSE "Tsdx" sdx330JucePlugin_BinaryData sxxJucePlugin sxxLib/device.h sxxLib::Device)
