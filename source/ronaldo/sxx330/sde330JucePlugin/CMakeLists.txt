cmake_minimum_required(VERSION 3.15)

project(sde330JucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_sde330.json
	Sde330Processor.cpp   Sde330Processor.h

	skins/sdeTrancy/sdeTrancy.rml
	skins/sdeTrancy/sdeTrancy.rcss
	skins/sdeTrancy/triplex.rcss
	skins/sdeTrancy/triplex.lua
)

SET(ASSETS "parameterDescriptions_sde330.json")

addSkin("Triplex-D-330" "sdeTrancy" "skins/sdeTrancy" "sdeTrancy.rml")

buildSkinHeader()

juce_add_binary_data(sde330JucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePlugin(sde330JucePlugin "Triplex-D-330" FALSE "Tsde" sde330JucePlugin_BinaryData sxxJucePlugin sxxLib/device.h sxxLib::Device)
