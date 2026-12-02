cmake_minimum_required(VERSION 3.10)

project(v55)

# Cached threaded-code NEC V55-PI / V25 core with the on-chip peripheral
# block on the shared event scheduler. Same architecture as cpu/h8500.
file(GLOB SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.hpp)

add_library(v55 STATIC ${SOURCES})
source_group("source" FILES ${SOURCES})
set_property(TARGET v55 PROPERTY FOLDER "cpu")

target_compile_features(v55 PUBLIC cxx_std_20)
target_link_libraries(v55 PUBLIC emucommon)

if(BUILD_TESTING)
	foreach(t cpu periph)
		add_executable(v55_test_${t} tests/test_${t}.cpp)
		set_property(TARGET v55_test_${t} PROPERTY FOLDER "cpu/tests")
		target_link_libraries(v55_test_${t} PRIVATE v55)
		set_property(TARGET v55_test_${t} PROPERTY EXCLUDE_FROM_ALL FALSE)
		add_test(NAME v55_${t} COMMAND v55_test_${t})
	endforeach()
endif()
