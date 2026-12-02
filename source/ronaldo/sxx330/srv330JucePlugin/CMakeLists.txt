cmake_minimum_required(VERSION 3.15)

project(srv330JucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_srv330.json
	Srv330Processor.cpp   Srv330Processor.h

	skins/srvTrancy/srvTrancy.rml
	skins/srvTrancy/srvTrancy.rcss
	skins/srvTrancy/triplex.rcss
	skins/srvTrancy/triplex.lua
)

SET(ASSETS "parameterDescriptions_srv330.json")

addSkin("Triplex-R-330" "srvTrancy" "skins/srvTrancy" "srvTrancy.rml")

buildSkinHeader()

juce_add_binary_data(srv330JucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePlugin(srv330JucePlugin "Triplex-R-330" FALSE "Tsrv" srv330JucePlugin_BinaryData sxxJucePlugin sxxLib/device.h sxxLib::Device)
