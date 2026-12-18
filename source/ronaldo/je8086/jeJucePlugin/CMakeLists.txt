cmake_minimum_required(VERSION 3.15)

project(jeJucePlugin VERSION ${CMAKE_PROJECT_VERSION}) 

set(SOURCES
	jeAssign.cpp jeAssign.h
	jeController.cpp jeController.h
	jeEditor.cpp jeEditor.h
	jeLcd.cpp jeLcd.h
	jePartButton.cpp jePartButton.h
	jePartSelect.cpp jePartSelect.h
	jePatchManager.cpp jePatchManager.h
	jePluginProcessor.cpp jePluginProcessor.h
	jeSettingsDspAudio.cpp jeSettingsDspAudio.h
	jeTypes.h
	parameterDescriptions_je.json
	tus_settings_dspaudio_JE8086.rml

	skins/jeTrancy/jeTrancy.rml
	skins/jeTrancy/jeTrancy.rcss
)

SET(ASSETS "parameterDescriptions_je.json" "tus_settings_dspaudio_JE8086.rml")

addSkin("JE8086" "jeTrancy" "skins/jeTrancy" "jeTrancy.rml")

buildSkinHeader()

juce_add_binary_data(jeJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePluginWithFX(jeJucePlugin "JE8086" "Tjpv" "Tjpf" jeJucePlugin_BinaryData jeLib jeLib/device.h jeLib::Device)
