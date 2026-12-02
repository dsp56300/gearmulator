cmake_minimum_required(VERSION 3.15)

project(ol3sJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_ol3s.json

	Ol3sButtons.h
	Ol3sController.cpp   Ol3sController.h
	Ol3sEditor.cpp       Ol3sEditor.h
	Ol3sLcd.cpp          Ol3sLcd.h
	Ol3sPatchManager.cpp Ol3sPatchManager.h
	Ol3sProcessor.cpp    Ol3sProcessor.h
	Ol3sStages.cpp       Ol3sStages.h

	skins/ol3sDefault/ol3sDefault.rml
	skins/ol3sDefault/ol3sDefault.rcss
)

SET(ASSETS "parameterDescriptions_ol3s.json")

addSkin("OL-3S" "ol3sDefault" "skins/ol3sDefault" "ol3sDefault.rml")

buildSkinHeader()

juce_add_binary_data(ol3sJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

# SE-70 is an effects processor, so isSynth=FALSE.
createJucePlugin(ol3sJucePlugin "OL-3S" FALSE "Tol3" ol3sJucePlugin_BinaryData ol3sLib ol3sLib/ol3sDevice.h boss::Ol3sDevice)
