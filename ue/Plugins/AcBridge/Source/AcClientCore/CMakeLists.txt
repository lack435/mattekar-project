# The native client core (ADR 0059) as a plain static library, for builds outside the engine:
# the local x86 differential runner (ADR 0059) adds this directory with add_subdirectory(). The same
# sources build as the AcClientCore UBT module; nothing here includes an engine header.
cmake_minimum_required(VERSION 3.20)
project(AcClientCore LANGUAGES CXX)

file(GLOB AC_CLIENT_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Private/AcCore/*.cpp")
add_library(AcClientCore STATIC ${AC_CLIENT_CORE_SOURCES})
target_include_directories(AcClientCore PUBLIC "${CMAKE_CURRENT_LIST_DIR}/Public")
target_compile_features(AcClientCore PUBLIC cxx_std_17)
if(MSVC)
	target_compile_options(AcClientCore PRIVATE /W4 /WX)
endif()
