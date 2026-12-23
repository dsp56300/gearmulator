cmake_minimum_required(VERSION 3.15)
project(vavraJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_mq.json
	VavraProcessor.cpp VavraProcessor.h

	skins/mqDefault/mqDefault.rml
	skins/mqDefault/mqDefault.rcss

	skins/mqFrontPanel/mqFrontPanel.rml
	skins/mqFrontPanel/mqFrontPanel.rcss
)

SET(ASSETS
	"parameterDescriptions_mq.json"
	"tus_settings_dspaudio_Vavra.rml"
)

addSkin("Vavra" "mqDefault" "skins/mqDefault" "mqDefault.rml")
addSkin("Vavra" "mqFrontPanel" "skins/mqFrontPanel" "mqFrontPanel.rml")

buildSkinHeader()

juce_add_binary_data(vavraJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePluginWithFX(vavraJucePlugin "Vavra" "Tmqs" "Tmqf" vavraJucePlugin_BinaryData mqJucePlugin mqLib/device.h mqLib::Device)
