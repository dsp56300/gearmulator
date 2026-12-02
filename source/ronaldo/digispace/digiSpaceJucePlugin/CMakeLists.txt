cmake_minimum_required(VERSION 3.15)

project(digiSpaceJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_digispace.json
	DigiSpaceController.cpp DigiSpaceController.h
	DigiSpaceEditor.cpp DigiSpaceEditor.h
	DigiSpaceProcessor.cpp DigiSpaceProcessor.h
	skins/digiSpaceDefault/digiSpaceDefault.rml
	skins/digiSpaceDefault/digiSpaceDefault.rcss
)

set(ASSETS parameterDescriptions_digispace.json)
addSkin("DigiSpace" "digiSpaceDefault" "skins/digiSpaceDefault" "digiSpaceDefault.rml")
buildSkinHeader()
juce_add_binary_data(digiSpaceJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})
# Effects processor: DigiSpace, the RE-3.
createJucePlugin(digiSpaceJucePlugin "DigiSpace" FALSE "Tdgs" digiSpaceJucePlugin_BinaryData digiSpaceLib digiSpaceLib/device.h digiSpaceLib::Device)
