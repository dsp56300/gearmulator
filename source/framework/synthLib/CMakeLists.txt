cmake_minimum_required(VERSION 3.10)
project(synthLib)

add_library(synthLib STATIC)

set(SOURCES
	midi/songReset.h midi/songReset.cpp
	midi/midiFile.h midi/smfReader.cpp midi/rcpDecoder.cpp midi/rcpInternal.h midi/rcpTrack.cpp midi/rcpTempo.cpp
	analog/analogFilter.cpp analog/analogFilter.h
	arpeggiator.cpp arpeggiator.h
	audiobuffer.cpp audiobuffer.h
	audioTypes.h
	boardThread.h
	consoleTools.cpp consoleTools.h
	dac.cpp dac.h
	delayLine.h
	hostRateBridge.cpp hostRateBridge.h
	dcFilter.h
	device.cpp device.h
	deviceException.cpp deviceException.h
	deviceTypes.h
	dspClockDevice.h
	frontPanelSysex.cpp frontPanelSysex.h
	hostAudioWorkgroup.cpp hostAudioWorkgroup.h
	lcdfonts.cpp lcdfonts.h
	lv2PresetExport.cpp lv2PresetExport.h
	midiBufferParser.cpp midiBufferParser.h
	midiClock.cpp midiClock.h
	midiControllerThinner.cpp midiControllerThinner.h
	midiInputQueue.h
	midiRateLimiter.cpp midiRateLimiter.h
	midiRunningStatus.cpp midiRunningStatus.h
	midiRoutingMatrix.cpp midiRoutingMatrix.h
	midiToSysex.cpp midiToSysex.h
	midiTranslator.cpp midiTranslator.h
	midiTypes.h
	os.cpp os.h
	plugin.cpp plugin.h
	mameResamplers.cpp mameResamplers.h
	resampler.cpp resampler.h
	resamplerInOut.cpp resamplerInOut.h
	resetOnTransportCheck.h
	romLoader.cpp romLoader.h
	sounddiverLibLoader.cpp sounddiverLibLoader.h
	sysexRemoteControl.cpp sysexRemoteControl.h
	sysexToMidi.cpp sysexToMidi.h
	vstpreset.cpp vstpreset.h
	wavReader.cpp wavReader.h
	wavTypes.h
	wavWriter.cpp wavWriter.h
)

target_sources(synthLib PRIVATE ${SOURCES})
if(MSVC)
	set_source_files_properties(midi/rcpTempo.cpp PROPERTIES COMPILE_OPTIONS /fp:precise)
else()
	set_source_files_properties(midi/rcpTempo.cpp PROPERTIES COMPILE_OPTIONS -fno-finite-math-only)
endif()
source_group("source" FILES ${SOURCES})

if(EMSCRIPTEN)
	# Of dsp56kBase, synthLib uses headers and the logger. The rest of that library is threads
	# and OS glue that does not build for the web, so the one source file is compiled here.
	get_target_property(DSP56KBASE_DIR dsp56kBase SOURCE_DIR)
	target_sources(synthLib PRIVATE ${DSP56KBASE_DIR}/logging.cpp)
	target_link_libraries(synthLib PUBLIC resample baseLib)
	target_include_directories(synthLib PUBLIC $<TARGET_PROPERTY:dsp56kBase,INTERFACE_INCLUDE_DIRECTORIES>)
else()
	target_link_libraries(synthLib PUBLIC resample dsp56kBase baseLib)
endif()

if(NOT MSVC)
	target_link_libraries(synthLib PUBLIC ${CMAKE_DL_LIBS})
endif()

if(APPLE)
	target_link_libraries(synthLib PRIVATE "-framework CoreAudio")	# hostAudioWorkgroup.cpp
endif()

if(UNIX AND NOT APPLE)
	set(THREADS_PREFER_PTHREAD_FLAG TRUE)
	find_package(Threads REQUIRED)
	target_link_libraries(synthLib PRIVATE Threads::Threads)
endif()

set_property(TARGET synthLib PROPERTY FOLDER "Gearmulator")

target_include_directories(synthLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)

if(BUILD_TESTING)
	add_executable(idleService_test idleService_test.cpp)
	target_link_libraries(idleService_test PRIVATE synthLib)
	add_test(NAME idleService COMMAND idleService_test)

	add_executable(arpeggiator_test arpeggiator_test.cpp)
	target_link_libraries(arpeggiator_test PRIVATE synthLib)
	set_property(TARGET arpeggiator_test PROPERTY FOLDER "Tests")
	add_test(NAME arpeggiator COMMAND arpeggiator_test)

	add_executable(dcFilter_test dcFilter_test.cpp)
	target_link_libraries(dcFilter_test PRIVATE synthLib)
	set_property(TARGET dcFilter_test PROPERTY FOLDER "Tests")
	add_test(NAME dcFilter COMMAND dcFilter_test)

	add_executable(delayLine_test delayLine_test.cpp)
	target_link_libraries(delayLine_test PRIVATE synthLib)
	set_property(TARGET delayLine_test PROPERTY FOLDER "Tests")
	add_test(NAME delayLine COMMAND delayLine_test)

	add_executable(dynamicSamplerate_test dynamicSamplerate_test.cpp)
	target_link_libraries(dynamicSamplerate_test PRIVATE synthLib)
	set_property(TARGET dynamicSamplerate_test PROPERTY FOLDER "Tests")
	add_test(NAME dynamicSamplerate COMMAND dynamicSamplerate_test)

	add_executable(latency_test latency_test.cpp)
	target_link_libraries(latency_test PRIVATE synthLib)
	set_property(TARGET latency_test PROPERTY FOLDER "Tests")
	add_test(NAME latency COMMAND latency_test)

	add_executable(resamplerLatency_test resamplerLatency_test.cpp)
	target_link_libraries(resamplerLatency_test PRIVATE synthLib)
	set_property(TARGET resamplerLatency_test PROPERTY FOLDER "Tests")
	add_test(NAME resamplerLatency COMMAND resamplerLatency_test)

	add_executable(boardThread_test boardThread_test.cpp)
	target_link_libraries(boardThread_test PRIVATE synthLib)
	set_property(TARGET boardThread_test PROPERTY FOLDER "Tests")
	add_test(NAME boardThread COMMAND boardThread_test)

	add_executable(midiRateLimiter_test midiRateLimiter_test.cpp)
	target_link_libraries(midiRateLimiter_test PRIVATE synthLib)
	set_property(TARGET midiRateLimiter_test PROPERTY FOLDER "Tests")
	add_test(NAME midiRateLimiter COMMAND midiRateLimiter_test)

	add_executable(midiBufferParser_test midiBufferParser_test.cpp)
	target_link_libraries(midiBufferParser_test PRIVATE synthLib)
	set_property(TARGET midiBufferParser_test PROPERTY FOLDER "Tests")
	add_test(NAME midiBufferParser COMMAND midiBufferParser_test)

	add_executable(midiControllerThinner_test midiControllerThinner_test.cpp)
	target_link_libraries(midiControllerThinner_test PRIVATE synthLib)
	set_property(TARGET midiControllerThinner_test PROPERTY FOLDER "Tests")
	add_test(NAME midiControllerThinner COMMAND midiControllerThinner_test)

	add_executable(midiInputQueue_test midiInputQueue_test.cpp)
	target_link_libraries(midiInputQueue_test PRIVATE synthLib)
	set_property(TARGET midiInputQueue_test PROPERTY FOLDER "Tests")
	add_test(NAME midiInputQueue COMMAND midiInputQueue_test)
	set_tests_properties(midiInputQueue PROPERTIES TIMEOUT 30)

	add_executable(device_test device_test.cpp)
	target_link_libraries(device_test PRIVATE synthLib)
	set_property(TARGET device_test PROPERTY FOLDER "Tests")
	add_test(NAME device COMMAND device_test)
endif()

if(BUILD_TESTING)
	add_executable(stereoPeakLimiter_test stereoPeakLimiter_test.cpp)
	target_link_libraries(stereoPeakLimiter_test PRIVATE synthLib)
	add_test(NAME stereoPeakLimiter COMMAND stereoPeakLimiter_test)
	if(MSVC)
		target_compile_options(stereoPeakLimiter_test PRIVATE /fp:precise)
	else()
		target_compile_options(stereoPeakLimiter_test PRIVATE -fno-finite-math-only)
	endif()
endif()
