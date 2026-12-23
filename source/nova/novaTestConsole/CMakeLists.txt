cmake_minimum_required(VERSION 3.10)

project(novaTestConsole)

add_executable(novaTestConsole)

set(SOURCES
	novaTestConsole.cpp
	globalDumpAnalyzer.cpp
	globalDumpAnalyzer.h
)

target_sources(novaTestConsole PRIVATE ${SOURCES})
source_group("source" FILES ${SOURCES})

target_link_libraries(novaTestConsole PUBLIC novaLib hardwareLib)
set_property(TARGET novaTestConsole PROPERTY FOLDER "Nova")

# Shipped to users as the performance measurement tool. The component name has to carry the product
# name because deployment filters the package files by it (copyArtefacts in scripts/rclone.cmake),
# same as VavraPerformanceTest. Only this target is installed - everything below is a dev probe.
tus_installConsole(novaTestConsole COMPONENT BlueGiantPerformanceTest)

# Headless mode-key probe: boot, press held front-panel keys, watch the LCD (isolates the restore mode switch).
add_executable(novaModeKeyTest novaModeKeyTest.cpp)
target_link_libraries(novaModeKeyTest PUBLIC novaLib hardwareLib)
set_property(TARGET novaModeKeyTest PROPERTY FOLDER "Nova")

# Headless end-to-end state-restore check: boots a real nova::Device and feeds it a saved plugin-state .bin.
add_executable(novaRestoreTest novaRestoreTest.cpp)
target_link_libraries(novaRestoreTest PUBLIC novaLib hardwareLib)
set_property(TARGET novaRestoreTest PROPERTY FOLDER "Nova")

# Loop probe for the intermittent "some programs do not load from a saved state" bug: repeats a cold
# plugin load (fresh device -> boot -> setState) and counts firmware packet rejections seen on the LCD.
add_executable(novaRestoreLoopTest novaRestoreLoopTest.cpp)
target_link_libraries(novaRestoreLoopTest PUBLIC novaLib hardwareLib)
set_property(TARGET novaRestoreLoopTest PROPERTY FOLDER "Nova")

# Self-contained State edit-application test (no ROM needed).
add_executable(novaStateTest novaStateTest.cpp)
target_link_libraries(novaStateTest PUBLIC novaLib)
set_property(TARGET novaStateTest PROPERTY FOLDER "Nova")
add_test(NAME novaStateTest COMMAND novaStateTest)

# Sends every parameter edit to the emulated device and lists the program dump bytes it changes, to check the dump
# layout table (needs a ROM file as argv[1]).
add_executable(novaRomMap novaRomMap.cpp)
target_link_libraries(novaRomMap PUBLIC novaLib hardwareLib)
set_property(TARGET novaRomMap PROPERTY FOLDER "Nova")

# Standalone ROM builder: splice an OS image (.mid OS-update or decoded .bin) onto a valid flash image
# (with global + presets) to produce a complete, bootable ROM. No device boot required.
add_executable(novaRomTool novaRomTool.cpp)
target_link_libraries(novaRomTool PUBLIC novaLib)
set_property(TARGET novaRomTool PROPERTY FOLDER "Nova")

# ROM builder: boot an emulated device from an OS-update .mid, play the factory dump .mid files into it
# and save the flash the firmware wrote - the way the hardware was flashed. Needs no donor flash image.
add_executable(novaRomBuild novaRomBuild.cpp)
target_link_libraries(novaRomBuild PUBLIC novaLib)
set_property(TARGET novaRomBuild PROPERTY FOLDER "Nova")

# Probe: does the SN2 firmware honour MIDI running status on receive? Feeds the H8's UART one status
# byte followed by bare note/velocity pairs and renders the result (manual documents running status
# only for the transmit side, so this settles the receive side empirically).
add_executable(novaRunningStatusTest novaRunningStatusTest.cpp)
target_link_libraries(novaRunningStatusTest PUBLIC novaLib hardwareLib)
set_property(TARGET novaRunningStatusTest PROPERTY FOLDER "Nova")

# Headless BUG-10496 check: a mode key of the editor lands even when the firmware misses its press, and what is sent
# behind it waits for the mode - also behind a state restore (needs a ROM, as argv[1] or found like the plugin does).
add_executable(novaModeSwitchTest novaModeSwitchTest.cpp)
target_link_libraries(novaModeSwitchTest PUBLIC novaLib hardwareLib)
set_property(TARGET novaModeSwitchTest PROPERTY FOLDER "Nova")
