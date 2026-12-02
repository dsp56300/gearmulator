cmake_minimum_required(VERSION 3.15)

project(candyVerbJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_candyverb.json
	CandyVerbController.cpp CandyVerbController.h
	CandyVerbEditor.cpp CandyVerbEditor.h
	CandyVerbProcessor.cpp CandyVerbProcessor.h
	skins/candyVerbDefault/candyVerbDefault.rml
	skins/candyVerbDefault/candyVerbDefault.rcss
)

set(ASSETS parameterDescriptions_candyverb.json)
addSkin("CandyVerb" "candyVerbDefault" "skins/candyVerbDefault" "candyVerbDefault.rml")
buildSkinHeader()
juce_add_binary_data(candyVerbJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})
# Effects processor: CandyVerb, the DEP-5.
createJucePlugin(candyVerbJucePlugin "CandyVerb" FALSE "Tcvb" candyVerbJucePlugin_BinaryData candyVerbLib candyVerbLib/device.h candyVerbLib::Device)
