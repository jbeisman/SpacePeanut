cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

add_executable(spacepeanut app.cc app_state.cc render_ui.cc camera.cc sprite_shape.cc triad_mesh.cc color_palette.cc cpu_simulation.cc simulation_worker.cc gpu_memory.cc webgpu_backend.cc webgpu_renderer.cc webgpu_util.cc webgpu_fft.cc webgpu_physics.cc webgpu_frame_output.cc webgpu_simulation.cc webgpu_timer.cc particle_generator.cc)
target_link_libraries(spacepeanut PRIVATE SDL3::SDL3 glm::glm imgui simulator par_utils)

if(EMSCRIPTEN)
  set(SITE_DIR "${CMAKE_BINARY_DIR}/site")
  set_target_properties(spacepeanut PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SITE_DIR}" SUFFIX ".js")
  target_link_options(spacepeanut PRIVATE
    -sALLOW_MEMORY_GROWTH=1
    -sMAXIMUM_MEMORY=4GB
    -sSTACK_SIZE=1MB
    -sENVIRONMENT=web
    --embed-file "${CMAKE_CURRENT_SOURCE_DIR}/shaders@/shaders"
  )
  file(GLOB SHADER_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.wgsl")
  set_target_properties(spacepeanut PROPERTIES LINK_DEPENDS "${SHADER_FILES}")
  add_custom_target(site ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/web/index.html" "${SITE_DIR}/index.html"
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "-DGLM_DIR=${glm_SOURCE_DIR}"
            "-DEMSCRIPTEN_DIR=${EMSCRIPTEN_ROOT_PATH}"
            "-DCACHE_DIR=${EMSCRIPTEN_ROOT_PATH}/cache"
            "-DOUTPUT=${SITE_DIR}/licenses.txt"
            -P "${PROJECT_SOURCE_DIR}/cmake/WebLicenses.cmake"
    VERBATIM
  )
  add_dependencies(site spacepeanut)
  return()
endif()

set_target_properties(spacepeanut PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_custom_target(shaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_BINARY_DIR}/bin/shaders"
)
add_dependencies(spacepeanut shaders)

add_library(webgpu_test_util STATIC webgpu_test_util.cc webgpu_util.cc webgpu_fft.cc)
target_link_libraries(webgpu_test_util PUBLIC SDL3::SDL3 dawn::webgpu_dawn par_utils)
add_executable(webgpu_fft_test webgpu_fft_test.cc)
target_link_libraries(webgpu_fft_test PRIVATE webgpu_test_util fft_utils)
add_executable(webgpu_physics_test webgpu_physics_test.cc webgpu_physics.cc)
target_link_libraries(webgpu_physics_test PRIVATE webgpu_test_util simulator pm_gravity)
add_executable(webgpu_simulation_test webgpu_simulation_test.cc webgpu_simulation.cc webgpu_frame_output.cc webgpu_timer.cc webgpu_physics.cc webgpu_renderer.cc particle_generator.cc cpu_simulation.cc simulation_worker.cc gpu_memory.cc camera.cc sprite_shape.cc triad_mesh.cc color_palette.cc)
target_link_libraries(webgpu_simulation_test PRIVATE webgpu_test_util simulator pm_gravity glm::glm)
foreach(test webgpu_fft_test webgpu_physics_test webgpu_simulation_test)
  target_compile_options(${test} PRIVATE -fno-fast-math)
  set_target_properties(${test} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  add_dependencies(${test} shaders)
endforeach()
