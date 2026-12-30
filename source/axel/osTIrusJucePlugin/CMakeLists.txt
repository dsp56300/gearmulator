cmake_minimum_required(VERSION 3.15)
project(osTIrusJucePlugin VERSION ${CMAKE_PROJECT_VERSION}) 

set(SOURCES
	skins/TrancyTI/VirusTI_Trancy.rml
	skins/TrancyTI/VirusTI_Trancy.rcss
	skins/Bone/VirusTI_Bone.rml
	skins/Bone/VirusTI_Bone.rcss
	parameterDescriptions_TI.json
	OsTIrusProcessor.cpp
	OsTIrusProcessor.h

	tus_settings_gui_OsTIrus.rcss
	tus_settings_gui_OsTIrus.rml
	tus_settings_dspaudio_OsTIrus.rcss
	tus_settings_dspaudio_OsTIrus.rml
)

SET(ASSETS 
	"parameterDescriptions_TI.json"
	"tus_settings_gui_OsTIrus.rml"
	"tus_settings_gui_OsTIrus.rcss"
	"tus_settings_dspaudio_OsTIrus.rml"
	"tus_settings_dspaudio_OsTIrus.rcss"
)

addSkin("OsTIrus" "TrancyTI" "skins/TrancyTI" "VirusTI_Trancy.rml")
addSkin("OsTIrus" "Bone" "skins/Bone" "VirusTI_Bone.rml")

buildSkinHeader()

juce_add_binary_data(osTIrusJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePluginWithFX(osTIrusJucePlugin "OsTIrus" "Ttip" "Ttif" osTIrusJucePlugin_BinaryData virusJucePlugin virusLib/device.h virusLib::Device)
