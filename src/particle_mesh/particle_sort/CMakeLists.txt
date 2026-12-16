cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

# List of source files
set(PS_CC_FILES
	particle_sort.cc
)

# List of public header files
set(PS_PUBLIC_HH_FILES
	particle_sort.hh
)

if(USE_STD_PARALLEL)
    list(APPEND PS_CC_FILES particle_sort_std.cc)
endif()

if(USE_OPENMP)
    list(APPEND PS_CC_FILES particle_sort_omp.cc)
endif()

add_library(particle_sort SHARED)

target_sources(particle_sort PRIVATE ${PS_CC_FILES})
target_sources(particle_sort PUBLIC FILE_SET HEADERS FILES ${PS_PUBLIC_HH_FILES})

if(USE_STD_PARALLEL)
	target_link_libraries(particle_sort PRIVATE TBB::tbb)
endif()

if(USE_OPENMP)
	target_link_libraries(particle_sort PRIVATE OpenMP::OpenMP_CXX)
endif()

target_link_libraries(particle_sort PRIVATE par_utils)
