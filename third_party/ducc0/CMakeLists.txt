cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

find_package(Threads REQUIRED)

add_library(ducc0_fft STATIC
	infra/mav.cc
	infra/string_utils.cc
	infra/system.cc
	infra/threading.cc
)

set_target_properties(ducc0_fft PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ducc0_fft SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_options(ducc0_fft PRIVATE $<$<CONFIG:Debug>:-O2>)
target_link_libraries(ducc0_fft PUBLIC Threads::Threads)
