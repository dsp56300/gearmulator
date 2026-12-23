cmake_minimum_required(VERSION 3.15)

project(wPatchManagerTest)

# one executable per machine, both define the Musashi callbacks

if(TARGET mqJucePlugin)
	# the parameter descriptions of the microQ and the Q
	juce_add_binary_data(mqPatchManagerTest_BinaryData HEADER_NAME mqPatchManagerTestData.h NAMESPACE mqPatchManagerTestData SOURCES
		../../microq/vavraJucePlugin/parameterDescriptions_mq.json
		../../q/goldfingerJucePlugin/parameterDescriptions_q.json
	)
	set_property(TARGET mqPatchManagerTest_BinaryData PROPERTY FOLDER "Vavra")

	add_executable(mqPatchManagerTest wPatchManagerTest.cpp)
	target_compile_definitions(mqPatchManagerTest PRIVATE PATCHMANAGERTEST_MQ JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
	target_link_libraries(mqPatchManagerTest PRIVATE mqJucePlugin mqPatchManagerTest_BinaryData juce_plugin_modules)
	set_property(TARGET mqPatchManagerTest PROPERTY FOLDER "Vavra")

	add_test(NAME mqPatchManagerTest COMMAND mqPatchManagerTest)
	set_tests_properties(mqPatchManagerTest PROPERTIES LABELS "UnitTest")
endif()

if(TARGET xtJucePlugin)
	add_executable(xtPatchManagerTest wPatchManagerTest.cpp)
	target_compile_definitions(xtPatchManagerTest PRIVATE PATCHMANAGERTEST_XT JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)

	# xtJucePlugin is the shared code of the Xenia plugin, it does not export an include root of its own
	target_include_directories(xtPatchManagerTest PRIVATE $<TARGET_PROPERTY:xtJucePlugin,SOURCE_DIR>/..)
	target_link_libraries(xtPatchManagerTest PRIVATE xtJucePlugin xtLib jucePluginEditorLib wJucePlugin juce_plugin_modules)
	set_property(TARGET xtPatchManagerTest PROPERTY FOLDER "Xenia")

	add_test(NAME xtPatchManagerTest COMMAND xtPatchManagerTest)
	set_tests_properties(xtPatchManagerTest PROPERTIES LABELS "UnitTest")
endif()
