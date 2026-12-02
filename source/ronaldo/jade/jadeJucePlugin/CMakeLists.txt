cmake_minimum_required(VERSION 3.15)

project(jadeJucePlugin VERSION ${CMAKE_PROJECT_VERSION})

set(SOURCES
	parameterDescriptions_jade.json

	JadeTypes.h
	JadeController.cpp       JadeController.h
	JadeEditor.cpp           JadeEditor.h
	JadeEditorPanel.cpp
	JadeEditorTones.cpp
	JadeLcd.cpp              JadeLcd.h
	JadePatchManager.cpp     JadePatchManager.h
	JadePluginEditorState.cpp JadePluginEditorState.h
	JadeProcessor.cpp        JadeProcessor.h
	JadeSettingsDspAudio.cpp JadeSettingsDspAudio.h
	tus_settings_dspaudio_Jade.rml
	jadeToneDragButton.cpp   jadeToneDragButton.h
	jadeToneEnable.cpp       jadeToneEnable.h
	jadeToneMultiEdit.cpp    jadeToneMultiEdit.h
)

SET(ASSETS "parameterDescriptions_jade.json" "jade_init_patch.syx" "tus_settings_dspaudio_Jade.rml")

# The three Beely skins share one asset folder and differ only in their root
# rml (panel artwork + LCD colours), so they are registered against the same
# folder; addSkin() de-duplicates the shared file list.
addSkin("Jade" "jadeBeely" "skins/jadeBeely" "jadeBeely.rml")
addSkin("Jade" "jadeBeely Blue A" "skins/jadeBeely" "jadeBeelyBlueA.rml")
addSkin("Jade" "jadeBeely Blue B" "skins/jadeBeely" "jadeBeelyBlueB.rml")
# Jade FX only: its effects and the browser (JadePluginEditorState picks the skins of each build)
addSkin("Jade" "jadeBeely FX" "skins/jadeBeely" "jadeBeelyFx.rml")

# the skin files in the IDE, as addSkin() found them
list(APPEND SOURCES ${ASSETS_SKINS})

buildSkinHeader()

juce_add_binary_data(jadeJucePlugin_BinaryData SOURCES ${ASSETS} ${ASSETS_SKINS})

createJucePluginWithFX(jadeJucePlugin "Jade" "Tjad" "Tjaf" jadeJucePlugin_BinaryData jadeLib jadeLib/device.h jadeLib::Device)
