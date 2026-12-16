cmake_minimum_required(VERSION 3.23 FATAL_ERROR)

add_executable(spacepeanut app.cc app_state.cc render_ui.cc camera.cc renderer.cc triad_renderer.cc color_palette.cc simulation_worker.cc)
target_link_libraries(spacepeanut PRIVATE SDL3::SDL3 GLEW::GLEW OpenGL::GL glm::glm imgui simulator)

set_target_properties(spacepeanut PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_custom_target(shaders
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${CMAKE_BINARY_DIR}/bin/shaders"
)
add_dependencies(spacepeanut shaders)
