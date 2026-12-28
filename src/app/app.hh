
#pragma once

#include "renderer.hh"
#include <GL/glew.h>
#include <glm/glm.hpp>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>

#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#if defined(IMGUI_IMPL_OPENGL_ES2)
#include <SDL3/SDL_opengles2.h>
#else
#include <SDL3/SDL_opengl.h>
#endif

struct RateCounter {
  void update(bool ticked);

  float per_second{0.0f};

private:
  std::deque<std::chrono::steady_clock::time_point> ticks;
  std::chrono::steady_clock::time_point updated_at{std::chrono::steady_clock::now()};
};

class AppState {
public:
  AppState();
  ~AppState() = default;

  void startWorker();

  // Simulation and rendering control functions
  void initializeSimulation();
  void pollSimulation();
  void displaySimulation(float aspect_ratio);
  void resetSimulation();
  void runSimulation(bool backward);
  void changeColors();
  void recordFrame();

  // Input callback functions
  void dragStart(const glm::vec2 &mouse_pos);
  void dragUpdate(const glm::vec2 &mouse_pos, const glm::vec2 &view_size);
  void dragEnd();
  void zoomUpdate(float scroll_offset);

  // Simulation input parameters
  int ngrid{64};
  int nbods{2097152};
  int nbods_lattice{2097152};
  float gmax{128.0f};
  double rshift{50.0};
  int nsteps{1000};
  InitMethod init_method{InitMethod::Zeldovich};
  bool zeldovich_noise{true};
  bool use_seed{false};
  int seed{1};
  std::optional<int> used_seed;

  SDL_Window *window_ptr{nullptr};
  SDL_GLContext context_ptr{nullptr};
  ImVec4 clear_color{ImVec4(0.45f, 0.55f, 0.60f, 1.00f)};

  // Program controls
  bool sim_initialized{false};
  bool sim_initializing{false};
  bool execute_sim_init{false};
  bool pause_state{true};
  bool mouse_dragging{false};
  bool change_color_palette{true};
  bool reverse_time{false};
  float evolution_speed{1.0f};

  // Display controls
  Color::ColorType color{Color::ColorType::Magma};
  float clip_factor{1.0f};
  bool log_scale{true};

  // Imgui combo box selectors
  int ngrid_selector{1};
  int color_selector{0};
  int init_selector{0};

  // Simulation redshift for output display
  double current_redshift{0.0};
  bool running_backward{false};
  bool at_start{false};
  bool at_end{false};
  RateCounter frame_rate;
  RateCounter step_rate;
  std::string error_message;
  bool measuring_fft_plans{false};

private:
  void handleSimulationError(const std::string &message);

  bool new_sim_frame{false};

  std::uint64_t sim_generation{0};
  std::unique_ptr<Renderer> renderer;
  std::unique_ptr<SimulationWorker> worker;
};

void renderUI(AppState* app);

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv);

SDL_AppResult SDL_AppIterate(void *appstate);

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event);

void SDL_AppQuit(void *appstate, SDL_AppResult result);
