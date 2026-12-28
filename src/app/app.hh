
#pragma once

#include "graphics_backend.hh"
#include "renderer.hh"
#include "simulation.hh"
#include <glm/glm.hpp>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>

struct RateCounter {
  void update(bool ticked);

  float per_second{0.0f};

private:
  std::deque<std::chrono::steady_clock::time_point> ticks;
  std::chrono::steady_clock::time_point updated_at{std::chrono::steady_clock::now()};
};

class FrameRateCounter {
public:
  void update(bool drawn, double refresh_ms);

  float per_second{0.0f};

private:
  struct Frame {
    std::chrono::steady_clock::time_point time;
    bool drawn;
  };
  std::deque<Frame> frames;
  bool drawn_since_update{false};
  std::chrono::steady_clock::time_point updated_at{std::chrono::steady_clock::now()};
};

class AppState {
public:
  void createSimulation();

  // Simulation and rendering control functions
  void initializeSimulation();
  void pollSimulation();
  bool usesGPUCompute() const;
  bool recoverGraphics();
  void displaySimulation(int width, int height);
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
  int ngrid{128};
  int nbods{4096000};
  int nbods_lattice{4096000};
  float gmax{36.0f};
  double rshift{50.0};
  int nsteps{1000};
  InitMethod init_method{InitMethod::Zeldovich};
  bool zeldovich_noise{false};
  bool use_seed{false};
  int seed{1};
  std::optional<int> used_seed;
  bool gpu_compute{false};

  std::unique_ptr<GraphicsBackend> backend;
  std::unique_ptr<Renderer> renderer;
  ImVec4 clear_color{ImVec4(0.0f, 0.0f, 0.0f, 1.0f)};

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
  Color::ColorType color{Color::ColorType::BlueOrange};
  DisplaySettings display;

  // Imgui combo box selectors
  int ngrid_selector{2};
  int color_selector{1};
  int init_selector{0};

  // Simulation redshift for output display
  double current_redshift{0.0};
  bool running_backward{false};
  bool at_start{false};
  bool at_end{false};
  FrameRateCounter frame_rate;
  RateCounter step_rate;
  std::string error_message;
  bool measuring_fft_plans{false};

private:
  void selectSimulation();
  void handleSimulationError(const std::string &message);

  std::unique_ptr<Simulation> cpu_simulation;
  std::unique_ptr<Simulation> gpu_simulation;
  Simulation *simulation{nullptr};
};

void renderUI(AppState* app);

SDL_AppResult SDL_AppInit(void **appstate, int argc, char **argv);

SDL_AppResult SDL_AppIterate(void *appstate);

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event);

void SDL_AppQuit(void *appstate, SDL_AppResult result);
