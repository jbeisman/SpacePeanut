cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

# List of source files
set(FFT_CC_FILES
	fftw3f_util.cc
)

# List of public header files
set(FFT_PUBLIC_HH_FILES
	fftw3f_allocator.hh
	fftw3f_util.hh
)

add_library(fft_utils SHARED)

target_sources(fft_utils PRIVATE ${FFT_CC_FILES})
target_sources(fft_utils PUBLIC FILE_SET HEADERS FILES ${FFT_PUBLIC_HH_FILES})

target_include_directories(fft_utils PUBLIC ${FFTWF_INCLUDES})
target_link_libraries(fft_utils PUBLIC ${FFTWF_LIBRARIES})

if(USE_OPENMP)
	target_link_libraries(fft_utils PRIVATE OpenMP::OpenMP_CXX)
endif()

add_executable(fft_wisdom_gen fftw3f_wisdom_gen.cc)
target_link_libraries(fft_wisdom_gen PRIVATE fft_utils)
set_target_properties(fft_wisdom_gen PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
