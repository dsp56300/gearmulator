add_library(digiSpaceLib STATIC analogIo.cpp analogIo.h board.cpp board.h device.cpp device.h firmware.cpp firmware.h panelInput.h patch.cpp patch.h rom.cpp rom.h)
target_compile_features(digiSpaceLib PUBLIC cxx_std_20)
# candyVerbLib supplies the lane ROM lookup the two boards share.
target_link_libraries(digiSpaceLib PUBLIC mcs96 mb87126_002 candyVerbLib baseLib synthLib)
target_include_directories(digiSpaceLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_include_directories(digiSpaceLib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set_property(TARGET digiSpaceLib PROPERTY FOLDER "Ronaldo/digispace")
