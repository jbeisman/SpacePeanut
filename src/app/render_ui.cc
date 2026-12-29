
#include "app.hh"
#include "fft_util.hh"
#include "simulation_worker.hh"
#include <algorithm>
#include <limits>
#include <string>

void renderUI(AppState* app) {

  static const char* color_items[] = {"Magma", "BlueOrange", "Viridis", "Plasma", "Rainbow"};
  static const Color::ColorType color_values[] = {
    Color::ColorType::Magma,
    Color::ColorType::BlueOrange,
    Color::ColorType::Viridis,
    Color::ColorType::Plasma,
    Color::ColorType::Rainbow };

  static const char* init_items[] = {"Zel'dovich", "Uniform random"};
  static const InitMethod init_values[] = {InitMethod::Zeldovich, InitMethod::UniformRandom};

  ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f), ImGuiCond_Once);
  ImGui::Begin("INPUTS AND CONTROLS");

    ImGui::SeparatorText("INPUTS");

      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.4f);

      const GPUMemoryLimits gpu_limits = app->backend->gpu_memory_limits();
      int compute = app->gpu_compute ? 1 : 0;
      if (!IS_WEB) {
        if (ImGui::Combo("Compute", &compute, "CPU\0GPU\0")) app->gpu_compute = compute == 1;
        ImGui::SetItemTooltip("Where the simulation runs. Applied when you initialize.");
      }

      if (ImGui::Combo("Initial conditions", &app->init_selector, init_items, IM_ARRAYSIZE(init_items))) {
        app->init_method = init_values[app->init_selector];
      }

      if (app->init_method == InitMethod::Zeldovich) {
        ImGui::Checkbox("Add noise", &app->zeldovich_noise);
        ImGui::SetItemTooltip("Hide the regular lattice pattern in the starting positions");
      }

      if (ImGui::Checkbox("Fixed seed", &app->use_seed) && app->use_seed && app->used_seed) {
        app->seed = *app->used_seed;
      }
      ImGui::SetItemTooltip("Use the same seed each time to get the same starting state");
      ImGui::SameLine();
      ImGui::BeginDisabled(!app->use_seed);
      ImGui::SetNextItemWidth(std::max(ImGui::GetWindowWidth() * 0.4f - (ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x), ImGui::GetFontSize() * 4.0f));
      int shown_seed = app->use_seed ? app->seed : app->used_seed.value_or(0);
      const char *seed_format = app->use_seed || app->used_seed ? "%d" : "";
      if (ImGui::InputScalar("##seed", ImGuiDataType_S32, &shown_seed, nullptr, nullptr, seed_format)) {
        app->seed = shown_seed;
      }
      ImGui::EndDisabled();

      const auto stepper = [](const char* id, const char* label, int value, bool can_decrease, bool can_increase) {
        const float button_size = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        int step = 0;
        ImGui::PushID(id);
        std::string text = std::to_string(value);
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::CalcItemWidth() - 2.0f * (button_size + spacing)));
        ImGui::InputText("##value", text.data(), text.size() + 1, ImGuiInputTextFlags_ReadOnly);
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        ImGui::SameLine(0.0f, spacing);
        ImGui::BeginDisabled(!can_decrease);
        if (ImGui::Button("-", ImVec2(button_size, button_size))) step = -1;
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, spacing);
        ImGui::BeginDisabled(!can_increase);
        if (ImGui::Button("+", ImVec2(button_size, button_size))) step = 1;
        ImGui::EndDisabled();
        ImGui::PopItemFlag();
        ImGui::SameLine(0.0f, spacing);
        ImGui::TextUnformatted(label);
        ImGui::PopID();
        return step;
      };

      const std::size_t budget = memory_budget_bytes();
      const int max_count = app->gpu_compute ? max_gpu_particle_count(gpu_limits, budget, app->ngrid)
                                             : max_particle_count(budget, app->ngrid);
      int &requested = app->init_method == InitMethod::Zeldovich ? app->nbods_lattice : app->nbods;
      if (requested < 1) requested = AppState::DEFAULT_PARTICLES;
      if (max_count > 0 && particle_count(requested, InitMethod::Zeldovich) > max_count) {
        requested = max_count;
      }
      const int current = particle_count(requested, InitMethod::Zeldovich);
      const int smaller = adjacent_lattice_count(requested, -1);
      const int larger = adjacent_lattice_count(requested, 1);
      const int step = stepper("particles", "Number of particles", current,
                               smaller < current, larger > current && !(max_count > 0 && larger > max_count));
      if (step < 0) requested = smaller;
      if (step > 0) requested = larger;
      const int chosen = particle_count(requested, InitMethod::Zeldovich);
      if (max_count > 0 && chosen == max_count) {
        ImGui::TextDisabled("At the memory limit for this grid");
      }

      {
        const int last = static_cast<int>(fft_util::GRID_SIZES.size()) - 1;
        app->ngrid_selector = std::clamp(app->ngrid_selector, 0, last);
        const int step = stepper("grid_resolution", "Grid resolution", fft_util::GRID_SIZES[app->ngrid_selector],
                                 app->ngrid_selector > 0, app->ngrid_selector < last);
        if (step != 0) {
          app->ngrid_selector += step;
          app->ngrid = fft_util::GRID_SIZES[app->ngrid_selector];
        }
      }

      if (app->gpu_compute) {
        const std::string problem = gpu_memory_problem(gpu_limits, budget, chosen, app->ngrid);
        const ImVec4 color = problem.empty() ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : ImVec4(1.0f, 0.4f, 0.4f, 1.0f);
        const std::string needed = gigabytes(gpu_simulation_bytes(chosen, app->ngrid));
        if (gpu_limits.total_bytes == std::numeric_limits<std::uint64_t>::max()) {
          ImGui::TextColored(color, "GPU memory: ~%s", needed.c_str());
        } else {
          ImGui::TextColored(color, "GPU memory: ~%s of %s allowed", needed.c_str(), gigabytes(gpu_limits.total_bytes).c_str());
        }
        if (!problem.empty()) ImGui::SetItemTooltip("%s", problem.c_str());
      } else if (const std::size_t ram = system_ram_bytes(); ram > 0) {
        constexpr double GB = 1024.0 * 1024.0 * 1024.0;
        const std::size_t needed = estimate_init_bytes(chosen, app->ngrid);
        const ImVec4 color = needed > budget ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                                             : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        ImGui::TextColored(color, "Memory: ~%.1f GB of %.1f GB allowed (%.0f GB RAM)",
                           needed / GB, budget / GB, ram / GB);
      }

      ImGui::InputFloat("Grid length", &app->gmax, 0.0f, 0.0f, "%.7g");
      ImGui::SetItemTooltip("Side of the simulated box, in Mpc/h");
      if (!(app->gmax > 0.0f)) app->gmax = 36.0f;
      if (app->gmax > 1.0e6f) app->gmax = 1.0e6f;

      ImGui::InputInt("Number of timesteps", &app->nsteps, 0, 0);
      ImGui::SetItemTooltip("Steps between redshift %g and today", app->rshift);
      if (app->nsteps < 1) app->nsteps = 1000;

      ImGui::PopItemWidth();

    ImGui::SeparatorText("DISPLAY CONTROLS");

      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.4f);

      if (ImGui::Combo("Color palette", &app->color_selector, color_items, IM_ARRAYSIZE(color_items))) {
        app->color = color_values[app->color_selector];
        app->change_color_palette = true;
      }

      ImGui::Checkbox("Glow", &app->display.glow);
      ImGui::SetItemTooltip("Add particles together so dense regions shine");
      ImGui::SameLine();
      ImGui::BeginDisabled(!app->display.glow);
      ImGui::Checkbox("Soft", &app->display.soft);
      ImGui::EndDisabled();
      ImGui::SetItemTooltip("%s", app->display.glow ? "Blur each particle (slower)" : "Turn on Glow to use soft particles");

      ImGui::BeginDisabled(!app->display.glow);
      ImGui::SliderFloat("Exposure", &app->display.exposure, 0.05f, 50.0f, "%.2f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
      ImGui::EndDisabled();

      ImGui::PopItemWidth();

      ImGui::Checkbox("Log color scale", &app->display.log_scale);
      ImGui::SameLine(0.0f, ImGui::GetFontSize());
      if (ImGui::ColorButton("##background", app->clear_color, ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoTooltip)) {
        ImGui::OpenPopup("background_picker");
      }
      ImGui::SetItemTooltip("Change the background color");
      ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
      ImGui::TextUnformatted("Background");
      if (ImGui::BeginPopup("background_picker")) {
        if (ImGui::Button("Black")) app->clear_color = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
        ImGui::SameLine();
        if (ImGui::Button("White")) app->clear_color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        ImGui::ColorPicker3("##picker", &app->clear_color.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoInputs);
        ImGui::EndPopup();
      }

    ImGui::SeparatorText("SIMULATION CONTROLS");

      const ImVec2 button_size(ImGui::CalcTextSize("INITIALIZE").x + 2.0f * ImGui::GetStyle().FramePadding.x, 0.0f);
      const auto button = [button_size](const char *label, bool enabled, const char *tooltip, const char *disabled_tooltip = nullptr) {
        ImGui::BeginDisabled(!enabled);
        const bool pressed = ImGui::Button(label, button_size);
        ImGui::EndDisabled();
        if (const char *text = enabled ? tooltip : disabled_tooltip) ImGui::SetItemTooltip("%s", text);
        return pressed;
      };

      const auto playback_button = [&button](const char *id, int direction, bool enabled, bool active, const char *tooltip) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(active ? ImGuiCol_ButtonActive : ImGuiCol_Button));
        const bool pressed = button(id, enabled, tooltip);
        ImGui::PopStyleColor();
        const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
        const float x = (low.x + high.x) * 0.5f, y = (low.y + high.y) * 0.5f;
        const float r = ImGui::GetFontSize() * 0.4f, d = r * direction;
        const ImU32 color = ImGui::GetColorU32(enabled ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        ImDrawList *draw = ImGui::GetWindowDrawList();
        if (direction != 0) {
          draw->AddTriangleFilled(ImVec2(x + d, y), ImVec2(x - d, y + d), ImVec2(x - d, y - d), color);
        } else {
          draw->AddRectFilled(ImVec2(x - r, y - r), ImVec2(x - r * 0.3f, y + r), color);
          draw->AddRectFilled(ImVec2(x + r * 0.3f, y - r), ImVec2(x + r, y + r), color);
        }
        return pressed;
      };

      const bool has_sim = app->sim_initialized || app->sim_initializing;
      if (button("INITIALIZE", !has_sim, "Create the starting state without running", "Reset first to reinitialize")) {
        app->execute_sim_init = true;
      }
      ImGui::SameLine();
      if (button("RESET", has_sim, "Clear the simulation")) app->resetSimulation();
      if (!IS_WEB) {
        ImGui::SameLine();
        if (button("QUIT", true, nullptr)) {
          SDL_Event sdl_quit;
          sdl_quit.type = SDL_EVENT_QUIT;
          SDL_PushEvent(&sdl_quit);
        }
      }
      ImGui::Spacing();

      const bool can_run_backward = app->sim_initialized && (!app->at_start || app->reverse_time);
      const bool can_run_forward = !app->sim_initialized || !app->at_end || app->reverse_time;
      const bool running = !app->pause_state && (app->running_backward ? can_run_backward : can_run_forward);
      if (playback_button("##backward", -1, can_run_backward, running && app->running_backward, "Run backward")) {
        app->runSimulation(true);
      }
      ImGui::SameLine();
      if (playback_button("##pause", 0, running, false, "Pause")) app->pause_state = true;
      ImGui::SameLine();
      if (playback_button("##forward", 1, can_run_forward, running && !app->running_backward, "Run forward")) {
        app->runSimulation(false);
      }

      ImGui::Checkbox("Cyclical time", &app->reverse_time);
      ImGui::SetItemTooltip("Loop time by reversing direction at end of time series");

    ImGui::SeparatorText("RUNTIME OUTPUT");

      if (app->sim_initializing) {
        ImGui::Text("Initializing simulation...");
      } else {
        ImGui::Text("Current redshift value %.3f", app->current_redshift);
      }

      const auto show_rate = [](const char *label, float rate, const char *unit, const char *item) {
        if (rate > 0.0f) {
          ImGui::Text("%-12s %.1f %s (%.1f ms/%s)", label, rate, unit, 1000.0f / rate, item);
        } else {
          ImGui::Text("%-12s -- %s (-- ms/%s)", label, unit, item);
        }
      };
      show_rate("Rendering:", app->frame_rate.per_second, "FPS", "frame");
      show_rate("Simulation:", app->step_rate.per_second, "steps/s", "step");

      if (!app->error_message.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Error: %s", app->error_message.c_str());
        ImGui::PopTextWrapPos();
      }
      static std::string shown_error;
      static int frames_to_scroll = 0;
      if (shown_error != app->error_message) {
        shown_error = app->error_message;
        frames_to_scroll = 2;
      }
      if (frames_to_scroll > 0) {
        --frames_to_scroll;
        ImGui::SetScrollHereY(1.0f);
      }

  ImGui::End();
}

