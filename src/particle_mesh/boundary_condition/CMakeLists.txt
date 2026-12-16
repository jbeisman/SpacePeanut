cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

# List of source files
set(BC_CC_FILES
	periodic_boundary.cc
)

# List of public header files
set(BC_PUBLIC_HH_FILES
	periodic_boundary.hh
)

add_library(boundary_cond SHARED)

target_sources(boundary_cond PRIVATE ${BC_CC_FILES})
target_sources(boundary_cond PUBLIC FILE_SET HEADERS FILES ${BC_PUBLIC_HH_FILES})

target_link_libraries(boundary_cond PRIVATE par_utils)
