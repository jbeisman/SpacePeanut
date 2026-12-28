cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

add_executable(spacepeanut app.cc app_state.cc render_ui.cc camera.cc sprite_shape.cc gl_backend.cc gl_renderer.cc gl_triad.cc triad_mesh.cc color_palette.cc cpu_simulation.cc simulation_worker.cc)
target_link_libraries(spacepeanut PRIVATE SDL3::SDL3 GLEW::GLEW OpenGL::GL glm::glm imgui simulator)

if(SP_WEBGPU)
  target_sources(spacepeanut PRIVATE webgpu_backend.cc webgpu_renderer.cc webgpu_util.cc)
  target_compile_definitions(spacepeanut PRIVATE SP_WEBGPU)
endif()

set_target_properties(spacepeanut PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_custom_target(shaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_BINARY_DIR}/bin/shaders"
)
add_dependencies(spacepeanut shaders)

if(SP_WEBGPU)
  add_library(webgpu_test_util STATIC webgpu_test_util.cc webgpu_util.cc webgpu_fft.cc)
  target_link_libraries(webgpu_test_util PUBLIC SDL3::SDL3 dawn::webgpu_dawn)
  add_executable(webgpu_fft_test webgpu_fft_test.cc)
  target_link_libraries(webgpu_fft_test PRIVATE webgpu_test_util fft_utils)
  add_executable(webgpu_physics_test webgpu_physics_test.cc webgpu_physics.cc)
  target_link_libraries(webgpu_physics_test PRIVATE webgpu_test_util simulator pm_gravity)
  foreach(test webgpu_fft_test webgpu_physics_test)
    target_compile_options(${test} PRIVATE -fno-fast-math)
    set_target_properties(${test} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_dependencies(${test} shaders)
  endforeach()
endif()

add_dependencies(spacepeanut fft_wisdom_gen)

option(SP_GENERATE_FFT_WISDOM "Measure FFTW plans at build time when none exist for this thread count" ON)

if(SP_GENERATE_FFT_WISDOM)
  add_custom_target(fft_wisdom ALL
    COMMAND "${CMAKE_COMMAND}"
            "-DTOOL=$<TARGET_FILE:fft_wisdom_gen>"
            "-DOUTPUT_DIR=${CMAKE_BINARY_DIR}/bin"
            -P "${PROJECT_SOURCE_DIR}/cmake/RunFftWisdomGen.cmake"
    USES_TERMINAL
    VERBATIM
  )
  add_dependencies(fft_wisdom fft_wisdom_gen)
endif()
