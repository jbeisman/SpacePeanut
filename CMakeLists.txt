cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

project(SpacePeanut CXX)

# Set the C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

## Add user options
## These are provided here as defaults, but should be set in CMakePresets.json
option(USE_OPENMP "Enable OpenMP parallelization" OFF)
option(USE_STD_PARALLEL "Enable C++ std::execution parallelization" OFF)

# IMPORTANT -- this needs to stay toward the top of CMake tree
# Ensure that only one of USE_OPENMP or USE_STD_PARALLEL is set to true
if (USE_OPENMP AND NOT USE_STD_PARALLEL)
    message(STATUS "USE_OPENMP is true, building with OpenMP parallel support")
elseif (USE_STD_PARALLEL AND NOT USE_OPENMP)
    message(STATUS "USE_STD_PARALLEL is true, building with std::execution parallel support")
else()
    message(FATAL_ERROR "ERROR: Incorrect configuration -- Please set only one of USE_STD_PARALLEL or USE_OPENMP to true")
endif()

# Set compiler definitions
if (USE_STD_PARALLEL)
  add_compile_definitions (USE_STD_PARALLEL)
endif()

if (USE_OPENMP)
  add_compile_definitions (USE_OPENMP)
endif()

if(USE_STD_PARALLEL AND CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
  add_compile_options(-fexperimental-library)
  add_link_options(-fexperimental-library)
endif()

# Location of user-provided CMake modules
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Find external libraries
find_package(GLEW REQUIRED)
find_package(OpenGL REQUIRED)
find_package(glm REQUIRED)
find_package(FFTWF REQUIRED)

if (USE_OPENMP)
    find_package(OpenMP REQUIRED)
endif()

if (USE_STD_PARALLEL)
    find_package(TBB REQUIRED)
endif()

# Add FFTW libraries to support threading backend 
if (USE_STD_PARALLEL AND FFTWF_THREADS_LIB)
    list(APPEND FFTWF_LIBRARIES ${FFTWF_THREADS_LIB})
endif()

if (USE_OPENMP)
    # Order matters: the OpenMP library must link before fftw3f
    list(PREPEND FFTWF_LIBRARIES ${FFTWF_OMP_LIB})
endif()


find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
# Update submodules as needed
    option(GIT_SUBMODULE "Check submodules during build" ON)
    if(GIT_SUBMODULE)
        message(STATUS "Submodule update")
        execute_process(COMMAND ${GIT_EXECUTABLE} submodule update --init --recursive
                        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                        RESULT_VARIABLE GIT_SUBMOD_RESULT)
        if(NOT GIT_SUBMOD_RESULT EQUAL "0")
            message(FATAL_ERROR "git submodule update --init --recursive failed with ${GIT_SUBMOD_RESULT}, please checkout submodules")
        endif()
    endif()
endif()

if(NOT EXISTS "${PROJECT_SOURCE_DIR}/third_party/SDL/CMakeLists.txt")
    message(FATAL_ERROR "The submodules were not downloaded! GIT_SUBMODULE was turned off or failed. Please update submodules and try again.")
endif()


# Build the project
add_subdirectory(third_party)
add_subdirectory(src)
