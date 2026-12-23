cmake_minimum_required(VERSION 3.15)
project(goldfingerJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_q.json
	GoldfingerProcessor.cpp GoldfingerProcessor.h

	skins/qDefault/qDefault.rml
	skins/qDefault/qDefault.rcss
)

SET(ASSETS
	"parameterDescriptions_q.json"
	"tus_settings_dspaudio_Goldfinger.rml"
)

addSkin("Goldfinger" "qDefault" "skins/qDefault" "qDefault.rml")

buildSkinHeader()

juce_add_binary_data(goldfingerJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePluginWithFX(goldfingerJucePlugin "Goldfinger" "Tgfs" "Tgff" goldfingerJucePlugin_BinaryData mqJucePlugin mqLib/device.h mqLib::Device)
