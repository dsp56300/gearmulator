add_library(candyVerbLib STATIC analogIo.cpp analogIo.h board.cpp board.h device.cpp device.h firmware.cpp firmware.h
	hostLink.h panelInput.h
	laneRom.cpp laneRom.h patch.cpp patch.h rom.cpp rom.h sysex.cpp sysex.h)
target_compile_features(candyVerbLib PUBLIC cxx_std_20)
target_link_libraries(candyVerbLib PUBLIC mcs96 mb87126_002 baseLib synthLib)
target_include_directories(candyVerbLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_include_directories(candyVerbLib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set_property(TARGET candyVerbLib PROPERTY FOLDER "Ronaldo/candyverb")
