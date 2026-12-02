add_library(mb87126_002 STATIC mb87126.cpp mb87126.h)
target_include_directories(mb87126_002 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set_property(TARGET mb87126_002 PROPERTY FOLDER "Ronaldo")
