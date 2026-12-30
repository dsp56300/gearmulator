option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN "Build Juce plugins" on)
option(${CMAKE_PROJECT_NAME}_BUILD_FX_PLUGIN "Build FX plugin variants" off)

option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_VST2 "Build VST2 version of Juce plugins" on)
option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_VST3 "Build VST3 version of Juce plugins" on)
option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_CLAP "Build CLAP version of Juce plugins" on)
option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_LV2 "Build LV2 version of Juce plugins" off)
option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_AU "Build AU version of Juce plugins" on)
option(${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_Standalone "Build Standalone version of Juce plugins" off)

set(USE_CLAP ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_CLAP})
set(USE_LV2 ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_LV2})
set(USE_VST2 ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_VST2})
set(USE_VST3 ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_VST3})
set(USE_AU ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_AU})
set(USE_Standalone ${${CMAKE_PROJECT_NAME}_BUILD_JUCEPLUGIN_Standalone})

# the .ttl files are written by loading the plugin that was just built
if(NOT TUS_CAN_RUN_BUILT_BINARIES)
	set(USE_LV2 OFF)
endif()

set(JUCE_CMAKE_DIR ${CMAKE_CURRENT_LIST_DIR})

set(juce_formats "")
set(plugin_formats "")

if(USE_AU AND APPLE)
	set(juce_formats AU)
	set(plugin_formats AU)
	add_custom_target(PluginFormat_AU)
	set_property(TARGET PluginFormat_AU PROPERTY FOLDER CustomTargets)
endif()

if(USE_VST2 AND JUCE_GLOBAL_VST2_SDK_PATH)
    list(APPEND juce_formats VST)
	list(APPEND plugin_formats VST2)
	add_custom_target(PluginFormat_VST2)
	set_property(TARGET PluginFormat_VST2 PROPERTY FOLDER CustomTargets)
endif()

if(USE_VST3)
    list(APPEND juce_formats VST3)
	list(APPEND plugin_formats VST3)
	add_custom_target(PluginFormat_VST3)
	set_property(TARGET PluginFormat_VST3 PROPERTY FOLDER CustomTargets)
endif()

if(USE_LV2)
    list(APPEND juce_formats LV2)
    list(APPEND plugin_formats LV2)
	add_custom_target(PluginFormat_LV2)
	set_property(TARGET PluginFormat_LV2 PROPERTY FOLDER CustomTargets)
endif()

if(USE_CLAP)
    list(APPEND plugin_formats CLAP)
	add_custom_target(PluginFormat_CLAP)
	set_property(TARGET PluginFormat_CLAP PROPERTY FOLDER CustomTargets)
endif()

if(USE_Standalone)
    list(APPEND juce_formats Standalone)
    list(APPEND plugin_formats Standalone)
	add_custom_target(PluginFormat_Standalone)
	set_property(TARGET PluginFormat_Standalone PROPERTY FOLDER CustomTargets)
endif()

add_custom_target(ServerPlugins)
set_property(TARGET ServerPlugins PROPERTY FOLDER CustomTargets)

add_library(juce_plugin_modules STATIC)

target_link_libraries(juce_plugin_modules PRIVATE
    juce::juce_core
    juce::juce_audio_basics
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_audio_processors
	juce::juce_cryptography
	juce::juce_opengl
)

target_compile_definitions(juce_plugin_modules PUBLIC
	JUCE_WEB_BROWSER=0  # If you remove this, add `NEEDS_WEB_BROWSER TRUE` to the `juce_add_plugin` call
	JUCE_USE_CURL=0     # If you remove this, add `NEEDS_CURL TRUE` to the `juce_add_plugin` call
	JUCE_VST3_CAN_REPLACE_VST2=0
	JUCE_WIN_PER_MONITOR_DPI_AWARE=1
	JUCE_USE_OGGVORBIS=0
	JUCE_USE_MP3AUDIOFORMAT=0
	JUCE_USE_FLAC=0
	JUCE_USE_WINDOWS_MEDIA_FORMAT=0
	JUCE_DISPLAY_SPLASH_SCREEN=0  # Permitted by the JUCE 7 EULA because we ship under the GPLv3
	JUCE_MODULE_AVAILABLE_juce_core=1
	JUCE_MODULE_AVAILABLE_juce_audio_basics=1
	JUCE_MODULE_AVAILABLE_juce_audio_utils=1
	JUCE_MODULE_AVAILABLE_juce_audio_devices=1
	JUCE_MODULE_AVAILABLE_juce_audio_processors=1
	JUCE_MODULE_AVAILABLE_juce_cryptopgraphy=1
)

# ASIO is Steinberg's, and its SDK may not be redistributed, so JUCE only
# builds the backend when the headers are present. Without this the audio
# settings of every standalone offer DirectSound and WASAPI only.
if(WIN32 AND ${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH)
	if(EXISTS "${${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH}/common/iasiodrv.h")
		message(STATUS "ASIO SDK found at ${${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH}, enabling ASIO")
		target_compile_definitions(juce_plugin_modules PUBLIC JUCE_ASIO=1)
		target_include_directories(juce_plugin_modules PUBLIC "${${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH}/common")
	else()
		message(WARNING "${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH is set to '${${CMAKE_PROJECT_NAME}_ASIO_SDK_PATH}' but common/iasiodrv.h is not there, ASIO stays disabled")
	endif()
endif()

# JACK, which on Linux is also the way into PipeWire (pipewire-jack), for the standalones beside ALSA (BUG-10527). JUCE
# loads libjack when it is used, so only the build needs it. One library serves every product, so the JACK client is
# named after the program instead of after JucePlugin_Name, which would be "JUCEJack" here.
if(UNIX AND NOT APPLE)
	find_path(JACK_INCLUDE_DIR jack/jack.h)
	if(JACK_INCLUDE_DIR)
		target_compile_definitions(juce_plugin_modules PUBLIC JUCE_JACK=1
			"JUCE_JACK_CLIENT_NAME=juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFileNameWithoutExtension().toRawUTF8()")
		target_include_directories(juce_plugin_modules PRIVATE ${JACK_INCLUDE_DIR})
	else()
		message(WARNING "jack/jack.h not found (libjack-jackd2-dev): the standalones are built without JACK and reach PipeWire through ALSA only")
	endif()
endif()

target_include_directories(juce_plugin_modules
    INTERFACE
        $<TARGET_PROPERTY:juce_plugin_modules,INCLUDE_DIRECTORIES>)

_juce_fixup_module_source_groups()

# MinGW links only mingw-w64's default manifest, which does not ask for comctl32 6; MSVC gets that
# dependency from JUCE's linker pragma. Embed the same manifest for a target that shows dialogs.
function(tus_embedWindowsManifest target)
	if(NOT WIN32 OR MSVC)
		return()
	endif()

	if(NOT TARGET ${target})
		message(WARNING "tus_embedWindowsManifest: target '${target}' does not exist")
		return()
	endif()

	if(NOT CMAKE_RC_COMPILER)
		message(WARNING "tus_embedWindowsManifest: RC language not enabled, '${target}' gets no manifest")
		return()
	endif()

	set(manifest ${JUCE_CMAKE_DIR}/windows/app.manifest)
	set(rcFile   ${JUCE_CMAKE_DIR}/windows/app.manifest.rc)

	target_sources(${target} PRIVATE ${rcFile})
	set_source_files_properties(${rcFile} PROPERTIES INCLUDE_DIRECTORIES ${JUCE_CMAKE_DIR}/windows)
	set_property(SOURCE ${rcFile} PROPERTY OBJECT_DEPENDS ${manifest})
endfunction()

# juce::juce_audio_plugin_client is the lib that every plugin links. However, this pulls in lots of juce modules that are 
# all INTERFACE targets, causing all the sources to end up in every plugin we build. We remove this dependency as we already
# link them via our rebuilt static lib that we created above. This causes all juce modules to only show up in our static
# lib instead of every plugin

macro(removeJuceDependencies targetName)
	# Get the current link libraries before modifying

	get_target_property(pluginLibs ${targetName} LINK_LIBRARIES)
	list(REMOVE_ITEM pluginLibs juce::juce_dsp juce::juce_audio_processors juce::juce_audio_formats juce::juce_audio_basics juce::juce_audio_plugin_client $<LINK_ONLY:juce::juce_audio_plugin_client>)
	set_target_properties(${targetName} PROPERTIES LINK_LIBRARIES "${pluginLibs}")

	get_target_property(pluginLibs ${targetName} INTERFACE_LINK_LIBRARIES)
	list(REMOVE_ITEM pluginLibs juce::juce_dsp juce::juce_audio_processors juce::juce_audio_formats juce::juce_audio_basics juce::juce_audio_plugin_client $<LINK_ONLY:juce::juce_audio_plugin_client>)
	set_target_properties(${targetName} PROPERTIES INTERFACE_LINK_LIBRARIES "${pluginLibs}")
endmacro()

macro(createJucePlugin targetName productName isSynth plugin4CC binaryDataProject synthLibProject)
	set(tusLv2Uri "http://theusualsuspects.lv2/${productName}")
	if(${ARGC} GREATER 8)
		set(tusLv2Uri "${ARGV8}")
	endif()

	# The application icon of the Standalone: an icon.png next to the product's CMakeLists.txt, square, 512x512 or larger.
	# JUCE builds the .icns and the .ico from it. Without one the Standalone has the system's default icon
	if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/icon.png)
		set(tusIconArgs ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
	else()
		set(tusIconArgs "")
	endif()

	juce_add_plugin(${targetName}
		# VERSION ...                                     # Set this if the plugin version is different to the project version
		${tusIconArgs}
		COMPANY_NAME "The Usual Suspects"                 # Specify the name of the plugin's author
		COMPANY_WEBSITE "https://dsp56300.wordpress.com"
		IS_SYNTH ${isSynth}                               # Is this a synth or an effect?
		NEEDS_MIDI_INPUT TRUE                             # Does the plugin need midi input?
		NEEDS_MIDI_OUTPUT TRUE                            # Does the plugin need midi output?
		IS_MIDI_EFFECT FALSE                              # Is this plugin a MIDI effect?
		EDITOR_WANTS_KEYBOARD_FOCUS TRUE                  # Does the editor need keyboard focus?
		COPY_PLUGIN_AFTER_BUILD FALSE                     # Should the plugin be installed to a default location after building?
		PLUGIN_MANUFACTURER_CODE TusP                     # A four-character manufacturer id with at least one upper-case character
		PLUGIN_CODE ${plugin4CC}                          # A unique four-character plugin id with exactly one upper-case character
		PRODUCTS_FOLDER "${TUS_BIN_DIR}/plugins/$<CONFIG>"
		                                                  # GarageBand 10.3 requires the first letter to be upper-case, and the remaining letters to be lower-case
		FORMATS ${juce_formats}                           # The formats to build. Other valid formats are: AAX Unity VST AU AUv3 LV2
		PRODUCT_NAME ${productName}                       # The name of the final executable, which can differ from the target name
		VST3_AUTO_MANIFEST ${TUS_CAN_RUN_BUILT_BINARIES}  # While generating a moduleinfo.json is nice, Juce does not properly package using cpack on Win/Linux
		                                                  # and completely fails on Linux if we change the suffix to .vst3, so we skip that completely for now
		                                                  # Writing it loads the plugin just built, a cross build goes without
		BUNDLE_ID "com.theusualsuspects.${productName}"
		LV2URI "${tusLv2Uri}"
	)

	# The DSPBridge entry point: generated from a device header and class passed as two optional trailing arguments,
	# else the product's own serverPlugin.cpp. With neither the product has no entry point and no server plugin
	if(${ARGC} GREATER 7)
		set(tusServerPluginSource ${JUCE_CMAKE_DIR}/serverPlugin.cpp)
		set(tusServerPluginDefinitions TUS_DEVICE_HEADER="${ARGV6}" TUS_DEVICE_CLASS=${ARGV7})
	elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/serverPlugin.cpp)
		set(tusServerPluginSource ${CMAKE_CURRENT_SOURCE_DIR}/serverPlugin.cpp)
		set(tusServerPluginDefinitions "")
	else()
		set(tusServerPluginSource "")
		set(tusServerPluginDefinitions "")
	endif()

	target_sources(${targetName} PRIVATE ${SOURCES} ${tusServerPluginSource})
	if(tusServerPluginDefinitions)
		# per directory: the FX variant and the server plugin are created in the same one and get the same
		set_source_files_properties(${tusServerPluginSource} PROPERTIES COMPILE_DEFINITIONS "${tusServerPluginDefinitions}")
	endif()

	# skins.h, see buildSkinHeader()
	target_include_directories(${targetName} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

	# serverPlugin.cpp lands in the shared code library, and nothing in the plugin calls the bridge entry points it
	# exports, so the linker leaves it out of every plugin binary. Pull it in: the DSPBridge server can then load a regular
	# plugin of the same version, not only the server plugin built next to it.
	if(NOT tusServerPluginSource)
		# nothing to pull in, a forced undefined symbol would fail the link
	elseif(MSVC)
		target_link_options(${targetName} INTERFACE /INCLUDE:bridgeDeviceCreate)
	elseif(APPLE)
		target_link_options(${targetName} INTERFACE -Wl,-u,_bridgeDeviceCreate)
	else()
		target_link_options(${targetName} INTERFACE -Wl,-u,bridgeDeviceCreate)
	endif()

	source_group("source" FILES ${SOURCES})

	removeJuceDependencies(${targetName})

	target_compile_definitions(${targetName} 
	PUBLIC
		PluginName="${productName}"
		PluginVersionMajor=${CMAKE_PROJECT_VERSION_MAJOR}
		PluginVersionMinor=${CMAKE_PROJECT_VERSION_MINOR}
		PluginVersionPatch=${CMAKE_PROJECT_VERSION_PATCH}
		Plugin4CC="${plugin4CC}"
		JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1
	)

	target_link_libraries(${targetName}
	PRIVATE
		${binaryDataProject}
		${synthLibProject}
		jucePluginEditorLib
		juce_plugin_modules
	)

	# Every product needs the macOS quarantine removal script, synth or effect. Gating
	# this on isSynth left every standalone effect without one: installMacSetupScript()
	# below then expanded to install(FILES <empty>), which CMake accepts silently, so
	# the Mac ZIPs shipped without a setup script and nothing ever complained.
	createMacSetupScript(${productName})

	set(clapFeatures "")
	if(${isSynth})
		list(APPEND clapFeatures instrument synthesizer)
	else()
		list(APPEND clapFeatures audio-effect synthesizer multi-effects)
	endif()

	if(TARGET ${targetName}_rc_lib)
		set_property(TARGET ${targetName}_rc_lib PROPERTY FOLDER ${targetName})
	endif()

	if(TARGET ${binaryDataProject} AND ${isSynth})
		set_property(TARGET ${binaryDataProject} PROPERTY FOLDER ${targetName})
	endif()

	if(USE_CLAP)
		clap_juce_extensions_plugin(TARGET ${targetName}
			CLAP_ID "com.theusualsuspects.${plugin4CC}"
			CLAP_FEATURES ${clapFeatures}
			CLAP_SUPPORT_URL "https://dsp56300.wordpress.com"
			CLAP_MANUAL_URL "https://dsp56300.wordpress.com"
			CLAP_USE_JUCE_PARAMETER_RANGES "DISCRETE"
			)
		set_property(TARGET ${targetName}_CLAP PROPERTY FOLDER ${targetName})
		add_dependencies(${targetName}_All ${targetName}_CLAP)
		add_dependencies(PluginFormat_CLAP ${targetName}_CLAP)

		# The CLAP target is built by clap-juce-extensions rather than by JUCE, so it misses the
		# version resource JUCE links into every format of its own. Without it the .clap file has no
		# version at all - Explorer shows none, and nothing can tell which build it is. It is the
		# same resource the other formats get.
		if(WIN32 AND TARGET ${targetName}_rc_lib)
			target_link_libraries(${targetName}_CLAP PRIVATE ${targetName}_rc_lib)
		endif()
	endif()

	# On Linux, JUCE clears the default "lib" prefix for VST3/AAX but not for the
	# VST2 shared object, leaving it named libXxx.so. Hosts derive the friendly
	# plugin name from the filename, so it shows up as "libXxx". Clear the prefix
	# so the VST2 is named Xxx.so like the other formats. (BUG-10214)
	if(UNIX AND NOT APPLE AND TARGET ${targetName}_VST)
		set_target_properties(${targetName}_VST PROPERTIES PREFIX "")
	endif()

	# MinGW's CMake platform module gives shared and module libraries a "lib" prefix,
	# MSVC's is empty. Windows hosts take the plugin name from the file name, and the
	# LV2 bundle would otherwise carry a different DLL name than the MSVC build.
	# Windows plugin binaries carry no prefix at all. (MSVC is already empty, so this
	# is a no-op there.)
	if(WIN32)
		if(TARGET ${targetName}_VST)
			set_target_properties(${targetName}_VST PROPERTIES PREFIX "")
		endif()
		if(TARGET ${targetName}_LV2)
			set_target_properties(${targetName}_LV2 PROPERTIES PREFIX "")
		endif()
	endif()

	if(USE_VST2)
		add_dependencies(PluginFormat_VST2 ${targetName}_VST)
	endif()

	# LIBRARY: without it the icon, a resource of the bundle, is packed a second time beside the plugin on macOS (BUG-10648)
	if(USE_VST3)
		if(APPLE)
			install(TARGETS ${targetName}_VST3 LIBRARY DESTINATION . COMPONENT ${productName}-VST3)
			installMacSetupScript(. ${productName}-VST3)
		else()
			get_target_property(vst3OutputFolder ${targetName}_VST3 ARCHIVE_OUTPUT_DIRECTORY)
			if(UNIX)
				set(dest lib/vst3)
				set(pattern "*.so")
			else()
				set(dest .)
				set(pattern "*.vst3")
			endif()
			install(DIRECTORY ${vst3OutputFolder}/${productName}.vst3 DESTINATION ${dest} COMPONENT ${productName}-VST3 FILES_MATCHING PATTERN ${pattern} PATTERN "*.json")
		endif()
		add_dependencies(PluginFormat_VST3 ${targetName}_VST3)
	endif()

	if(WIN32 OR APPLE)
		if(USE_VST2 AND JUCE_GLOBAL_VST2_SDK_PATH)
			install(TARGETS ${targetName}_VST LIBRARY DESTINATION . COMPONENT ${productName}-VST2)
			if(APPLE)
				installMacSetupScript(. ${productName}-VST2)
			endif()
		endif()
		if(USE_AU AND APPLE)
			install(TARGETS ${targetName}_AU LIBRARY DESTINATION . COMPONENT ${productName}-AU)
			installMacSetupScript(. ${productName}-AU)
		endif()
		if(USE_CLAP)
			install(TARGETS ${targetName}_CLAP LIBRARY DESTINATION . COMPONENT ${productName}-CLAP)
			if(APPLE)
				installMacSetupScript(. ${productName}-CLAP)
			endif()
		endif()
	elseif(UNIX)
		if(USE_VST2 AND JUCE_GLOBAL_VST2_SDK_PATH)
			install(TARGETS ${targetName}_VST LIBRARY DESTINATION lib/vst/ COMPONENT ${productName}-VST2)
		endif()
		if(USE_CLAP)
			install(TARGETS ${targetName}_CLAP LIBRARY DESTINATION lib/clap/ COMPONENT ${productName}-CLAP)
		endif()
	endif()

	target_compile_definitions(${targetName} PUBLIC JucePlugin_Lv2Uri="$<TARGET_PROPERTY:${targetName},JUCE_LV2URI>")
	
	if(USE_LV2)
		get_target_property(lv2OutputFolder ${targetName}_LV2 ARCHIVE_OUTPUT_DIRECTORY)
		if(WIN32)
			set(pattern "*.dll")
		else()
			set(pattern "*.so")
		endif()
		if(WIN32 OR APPLE)
			set(dest .)
		else()
			set(dest lib/lv2/)
		endif()
		# Xcode writes the dSYM into the bundle and its DWARF file carries the plugin's name, which *.so matches.
		# scripts/deploySymbols.cmake archives the symbols, they do not go into the package
		install(DIRECTORY ${lv2OutputFolder}/${productName}.lv2 DESTINATION ${dest} COMPONENT ${productName}-LV2 FILES_MATCHING PATTERN ${pattern} PATTERN "*.ttl" PATTERN "*.dSYM" EXCLUDE)
		if(APPLE)
			installMacSetupScript(${dest} ${productName}-LV2)
		endif()
		add_dependencies(PluginFormat_LV2 ${targetName}_LV2)
	endif()

	if(USE_AU AND APPLE AND ${isSynth})
		add_test(NAME ${targetName}_AU_Validate COMMAND ${CMAKE_COMMAND} 
			-DIDCOMPANY=TusP
			-DIDPLUGIN=${plugin4CC}
			-DBINDIR=${CMAKE_BINARY_DIR}
			-DCOMPONENT_NAME=${productName}
			-DCPACK_FILE=${CPACK_PACKAGE_NAME}-${productName}-AU-${CMAKE_PROJECT_VERSION}-${CPACK_SYSTEM_NAME}.zip
			-P ${JUCE_CMAKE_DIR}/runAuValidation.cmake)
		set_tests_properties(${targetName}_AU_Validate PROPERTIES LABELS "PluginTest")
	endif()

	if(USE_Standalone AND TARGET ${targetName}_Standalone)
		add_dependencies(PluginFormat_Standalone ${targetName}_Standalone)

		if(MINGW)
			tus_embedWindowsManifest(${targetName}_Standalone)
		endif()

		# Without this the Standalone package held nothing but the changelog every format gets, so the
		# program was never shipped at all.
		install(TARGETS ${targetName}_Standalone DESTINATION . COMPONENT ${productName}-Standalone)
		if(APPLE)
			installMacSetupScript(. ${productName}-Standalone)
		endif()
	endif()

	if(USE_VST2)
		addPluginTest(${targetName}_VST)
	endif()
	if(USE_VST3)
		addPluginTest(${targetName}_VST3)
	endif()
	if(USE_AU AND APPLE AND ${isSynth})	# Apparently FX AU plugins are not supported by juce audio plugin host
		addPluginTest(${targetName}_AU)
	endif()
	if(USE_LV2)
		addPluginTest(${targetName}_LV2)
	endif()

	# CLAP hosting is not currently supported by the clap-juce-extensions
#	if(USE_CLAP)
#		addPluginTest(${targetName}_CLAP)
#	endif()

	set_target_properties(${targetName} PROPERTIES TUS_PRODUCT_NAME "${productName}")
	set_target_properties(${targetName} PROPERTIES TUS_PLUGIN_FORMATS "${juce_formats}")
	set_target_properties(${targetName} PROPERTIES TUS_PLUGIN_IS_SYNTH ${isSynth})
	set_target_properties(${targetName} PROPERTIES TUS_PLUGIN_4CC ${plugin4CC})

	# Every product we ship gets deployed, synth or effect - deployAll.cmake walks
	# this list. The one thing that must stay out is the FX companion a synth builds
	# alongside itself: it ships inside that synth's own folder, not as a product of
	# its own. Testing isSynth here excluded the standalone effects too.
	if(NOT TUS_FX_COMPANION)
		tus_exportTarget(${targetName})
	endif()

	# ---------- add changelog to each plugin ----------
	tus_registerChangelog(${targetName})

	foreach(format IN LISTS plugin_formats)
		string(REPLACE "FX" "" productNameClean ${productName})
		install(FILES "${CMAKE_SOURCE_DIR}/doc/changelog_split/changelog_${productNameClean}.txt"
			DESTINATION .
			COMPONENT ${productName}-${format}
			OPTIONAL)
	endforeach()

	# --------- Server Plugin ---------

	# Only when the DSPBridge server is built, it is the one that loads these
	if(TARGET bridgeServer AND tusServerPluginSource)
		set(serverTarget ${productName}ServerPlugin)

		add_library(${serverTarget} SHARED)

		if(WIN32)
			set_target_properties(${serverTarget} PROPERTIES PREFIX "")
		endif()

		target_compile_definitions(${serverTarget} PUBLIC 
			PluginName="${productName}"
			PluginVersionMajor=${CMAKE_PROJECT_VERSION_MAJOR}
			PluginVersionMinor=${CMAKE_PROJECT_VERSION_MINOR}
			PluginVersionPatch=${CMAKE_PROJECT_VERSION_PATCH}
			Plugin4CC="${plugin4CC}"
		)
		target_sources(${serverTarget} PRIVATE ${tusServerPluginSource})
		target_link_libraries(${serverTarget} ${synthLibProject} bridgeClient)
		set_property(TARGET ${serverTarget} PROPERTY FOLDER ${targetName})

		# build plugins to the "plugins" dir of the server binary output dir
		get_target_property(serverOutputDir bridgeServer BINARY_DIR)

		if(NOT serverOutputDir)
			get_target_property(serverOutputDir bridgeServer RUNTIME_OUTPUT_DIRECTORY)
		endif()
	
		if(serverOutputDir)
			set_property(TARGET ${serverTarget} PROPERTY RUNTIME_OUTPUT_DIRECTORY "${serverOutputDir}/plugins")
			set_property(TARGET ${serverTarget} PROPERTY LIBRARY_OUTPUT_DIRECTORY "${serverOutputDir}/plugins")

			get_property(isMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
		
			if(isMultiConfig)
				set_property(TARGET ${serverTarget} PROPERTY RUNTIME_OUTPUT_DIRECTORY_DEBUG "${serverOutputDir}/Debug/plugins")
				set_property(TARGET ${serverTarget} PROPERTY RUNTIME_OUTPUT_DIRECTORY_RELEASE "${serverOutputDir}/Release/plugins")
				set_property(TARGET ${serverTarget} PROPERTY LIBRARY_OUTPUT_DIRECTORY_DEBUG "${serverOutputDir}/Debug/plugins")
				set_property(TARGET ${serverTarget} PROPERTY LIBRARY_OUTPUT_DIRECTORY_RELEASE "${serverOutputDir}/Release/plugins")
			endif()
		endif()

		install(TARGETS ${serverTarget} 
			RUNTIME DESTINATION plugins/ COMPONENT DSPBridgeServer 
			LIBRARY DESTINATION plugins/ COMPONENT DSPBridgeServer)

		add_dependencies(ServerPlugins ${serverTarget})
	endif()
endmacro()

macro(createJucePluginWithFX targetName productName plugin4CCSynth plugin4CCFX binaryDataProject synthLibProject)
	createJucePlugin(${targetName} "${productName}" TRUE "${plugin4CCSynth}" ${binaryDataProject} ${synthLibProject} ${ARGN})

	if(${CMAKE_PROJECT_NAME}_BUILD_FX_PLUGIN)
		set(TUS_FX_COMPANION TRUE)
		createJucePlugin(${targetName}_FX "${productName}FX" FALSE "${plugin4CCFX}" ${binaryDataProject} ${synthLibProject} ${ARGN})
		unset(TUS_FX_COMPANION)
	endif()
endmacro()
