#include "gl_backend.hh"
#include "gl_renderer.hh"

#include <GL/glew.h>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"

GLBackend::~GLBackend() {
  if (this->context) {
    SDL_GL_DestroyContext(this->context);
  }
  if (this->window_ptr) {
    SDL_DestroyWindow(this->window_ptr);
  }
}

bool GLBackend::create_window(const char *title, int width, int height) {
  // Decide GL+GLSL versions
#if defined(IMGUI_IMPL_OPENGL_ES2)
  // GL ES 2.0 + GLSL 100 (WebGL 1.0)
  this->glsl_version = "#version 100";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#elif defined(IMGUI_IMPL_OPENGL_ES3)
  // GL ES 3.0 + GLSL 300 es (WebGL 2.0)
  this->glsl_version = "#version 300 es";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#elif defined(__APPLE__)
  // GL 3.2 Core + GLSL 150
  this->glsl_version = "#version 150";
  SDL_GL_SetAttribute(
      SDL_GL_CONTEXT_FLAGS,
      SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG); // Always required on Mac
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
#else
  // GL 3.3 Core + GLSL 330
  this->glsl_version = "#version 330 core";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif

  // Create window with graphics context
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

  SDL_WindowFlags window_flags =
      SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;

  this->window_ptr = SDL_CreateWindow(title, width, height, window_flags);
  if (this->window_ptr == nullptr) {
    SDL_Log("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
    return false;
  }

  this->context = SDL_GL_CreateContext(this->window_ptr);
  if (this->context == nullptr) {
    SDL_Log("Error: SDL_GL_CreateContext(): %s\n", SDL_GetError());
    return false;
  }

  SDL_GL_MakeCurrent(this->window_ptr, this->context);
  if (!SDL_GL_SetSwapInterval(-1) && !SDL_GL_SetSwapInterval(1)) {
    SDL_Log("Could not enable vsync: %s", SDL_GetError());
  }

  // Initialize OpenGL extensions
  GLenum glew_status = glewInit();
  if (glew_status != GLEW_OK && glew_status != GLEW_ERROR_NO_GLX_DISPLAY) {
    SDL_Log("Error: glewInit(): %s\n", glewGetErrorString(glew_status));
    return false;
  }
  return true;
}

bool GLBackend::init_imgui() {
  this->imgui_platform_ready =
      ImGui_ImplSDL3_InitForOpenGL(this->window_ptr, this->context);
  this->imgui_renderer_ready =
      this->imgui_platform_ready && ImGui_ImplOpenGL3_Init(this->glsl_version);
  if (!this->imgui_renderer_ready) {
    SDL_Log("Error: could not initialize the ImGui OpenGL backend");
  }
  return this->imgui_renderer_ready;
}

void GLBackend::shutdown_imgui() {
  if (this->imgui_renderer_ready) {
    ImGui_ImplOpenGL3_Shutdown();
    this->imgui_renderer_ready = false;
  }
  if (this->imgui_platform_ready) {
    ImGui_ImplSDL3_Shutdown();
    this->imgui_platform_ready = false;
  }
}

std::unique_ptr<Renderer> GLBackend::create_renderer() {
  return std::make_unique<GLRenderer>();
}

void GLBackend::new_imgui_frame() {
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
}

void GLBackend::begin_frame(int width, int height, const glm::vec4 &clear_color) {
  glViewport(0, 0, width, height);
  glClearColor(clear_color.r, clear_color.g, clear_color.b, clear_color.a);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GLBackend::draw_imgui() {
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void GLBackend::end_frame() { SDL_GL_SwapWindow(this->window_ptr); }
