
#include "app.hh"
#include "fftw3f_util.hh"
#include <algorithm>
#include <array>
#include <string>
#include <numbers>

void renderUI(AppState* app) {

  static const auto ngrid_labels = [] {
    std::array<std::string, fft_util::GRID_SIZES.size()> labels;
    for (std::size_t i = 0; i < labels.size(); ++i) {
      labels[i] = std::to_string(fft_util::GRID_SIZES[i]);
    }
    return labels;
  }();
  static const auto ngrid_items = [] {
    std::array<const char*, fft_util::GRID_SIZES.size()> items;
    for (std::size_t i = 0; i < items.size(); ++i) {
      items[i] = ngrid_labels[i].c_str();
    }
    return items;
  }();
  static const char* color_items[] = {"Magma", "BlueOrange", "Viridis", "Plasma", "Rainbow"};
  static const Color::ColorType color_values[] = {
    Color::ColorType::Magma,
    Color::ColorType::BlueOrange,
    Color::ColorType::Viridis,
    Color::ColorType::Plasma,
    Color::ColorType::Rainbow };

  static const char* init_items[] = {"Zel'dovich", "Uniform random"};
  static const InitMethod init_values[] = {InitMethod::Zeldovich, InitMethod::UniformRandom};

  ImGui::Begin("INPUTS AND CONTROLS");

    ImGui::SeparatorText("INPUTS");

      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.4f);

      if (ImGui::Combo("Initial conditions", &app->init_selector, init_items, IM_ARRAYSIZE(init_items))) {
        app->init_method = init_values[app->init_selector];
      }

      if (app->init_method == InitMethod::Zeldovich) {
        ImGui::Checkbox("Add noise", &app->zeldovich_noise);
      }

      if (ImGui::Checkbox("Fixed seed", &app->use_seed) && app->use_seed && app->used_seed) {
        app->seed = *app->used_seed;
      }
      ImGui::SameLine();
      ImGui::BeginDisabled(!app->use_seed);
      ImGui::SetNextItemWidth(std::max(ImGui::GetWindowWidth() * 0.4f - (ImGui::GetCursorPosX() - ImGui::GetCursorStartPos().x), ImGui::GetFontSize() * 4.0f));
      int shown_seed = app->use_seed ? app->seed : app->used_seed.value_or(0);
      const char *seed_format = app->use_seed || app->used_seed ? "%d" : "";
      if (ImGui::InputScalar("##seed", ImGuiDataType_S32, &shown_seed, nullptr, nullptr, seed_format)) {
        app->seed = shown_seed;
      }
      ImGui::EndDisabled();

      const std::size_t budget = memory_budget_bytes();
      const int max_count = max_particle_count(budget, app->ngrid, app->init_method);
      if (app->init_method == InitMethod::Zeldovich) {
        const float button_size = ImGui::GetFrameHeight();
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        ImGui::PushID("lattice_particles");
        ImGui::SetNextItemWidth(std::max(1.0f, ImGui::CalcItemWidth() - 2.0f * (button_size + spacing)));
        ImGui::InputInt("##count", &app->nbods_lattice, 0, 0);
        ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
        ImGui::SameLine(0.0f, spacing);
        if (ImGui::Button("-", ImVec2(button_size, button_size))) {
          app->nbods_lattice = adjacent_lattice_count(app->nbods_lattice, -1);
        }
        ImGui::SameLine(0.0f, spacing);
        const int larger = adjacent_lattice_count(app->nbods_lattice, 1);
        ImGui::BeginDisabled(max_count > 0 && larger > max_count);
        if (ImGui::Button("+", ImVec2(button_size, button_size))) {
          app->nbods_lattice = larger;
        }
        ImGui::EndDisabled();
        ImGui::PopItemFlag();
        ImGui::SameLine(0.0f, spacing);
        ImGui::TextUnformatted("Number of particles");
        ImGui::PopID();
        if (app->nbods_lattice < 1) app->nbods_lattice = 2097152;
        if (max_count > 0 && particle_count(app->nbods_lattice, InitMethod::Zeldovich) > max_count) {
          app->nbods_lattice = max_count;
        }
        const int lattice_count = particle_count(app->nbods_lattice, InitMethod::Zeldovich);
        if (lattice_count != app->nbods_lattice) {
          ImGui::TextDisabled("Rounds to %d", lattice_count);
        }
      } else {
        ImGui::InputInt("Number of particles", &app->nbods);
        if (app->nbods < 1) app->nbods = 2097152;
        if (max_count > 0 && app->nbods > max_count) {
          app->nbods = max_count;
        }
      }
      const int chosen = app->init_method == InitMethod::Zeldovich
          ? particle_count(app->nbods_lattice, InitMethod::Zeldovich)
          : app->nbods;
      if (max_count > 0 && chosen == max_count) {
        ImGui::TextDisabled("At the memory limit for this grid");
      }

      if (ImGui::Combo("Grid resolution", &app->ngrid_selector, ngrid_items.data(), static_cast<int>(ngrid_items.size()))) {
        app->ngrid = fft_util::GRID_SIZES[app->ngrid_selector];
      }

      if (const std::size_t ram = system_ram_bytes(); ram > 0) {
        constexpr double GB = 1024.0 * 1024.0 * 1024.0;
        const std::size_t needed = estimate_init_bytes(chosen, app->ngrid);
        const ImVec4 color = needed > budget ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                                             : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        ImGui::TextColored(color, "Memory: ~%.1f GB of %.1f GB allowed (%.0f GB RAM)",
                           needed / GB, budget / GB, ram / GB);
      }

      ImGui::InputFloat("Grid length", &app->gmax);
      if (!(app->gmax > 0.0f)) app->gmax = 128.0f;
      if (app->gmax > 1.0e6f) app->gmax = 1.0e6f;

      ImGui::InputDouble("Redshift value", &app->rshift);
      if (app->rshift <= 0.0) app->rshift = 50.0;

      ImGui::InputInt("Number of timesteps", &app->nsteps);
      if (app->nsteps < 1) app->nsteps = 1000;

      ImGui::PopItemWidth();

    ImGui::SeparatorText("DISPLAY CONTROLS");

      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.4f);

      ImGui::ColorEdit3("Background color", (float*)&app->clear_color);

      if (ImGui::Combo("Color palette", &app->color_selector, color_items, IM_ARRAYSIZE(color_items))) {
        app->color = color_values[app->color_selector];
        app->change_color_palette = true;
      }

      ImGui::PopItemWidth();

      ImGui::Checkbox("Log color scale", &app->log_scale);
      ImGui::BeginDisabled(app->log_scale);
      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.4f);
      ImGui::SliderFloat("Mass Clipping", &app->clip_factor, 0.000001f, 100.0f, "Value: %.6f", ImGuiSliderFlags_Logarithmic);
      ImGui::PopItemWidth();
      ImGui::EndDisabled();
      if (app->log_scale) app->clip_factor = 1.0f;

    ImGui::SeparatorText("SIMULATION CONTROLS");

      if (ImGui::Button("INITIALIZE")) {
        app->execute_sim_init = true;
      }
      ImGui::SameLine();

      if (ImGui::Button("RUN")) {
        app->pause_state = false;
        app->execute_sim_init = true;
      }
      ImGui::SameLine();

      if (ImGui::Button("PAUSE")) {
        app->pause_state = true;
      }
      ImGui::SameLine();

      if (ImGui::Button("RESET")) {
        if (app->sim_initialized || app->sim_initializing) {
          app->resetSimulation();
        }
      }
      ImGui::SameLine();

      if (ImGui::Button("QUIT")) {
        SDL_Event sdl_quit;
        sdl_quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&sdl_quit);
      }

      ImGui::PushItemWidth(ImGui::GetWindowWidth() * 0.33f);
      ImGui::SliderFloat("System evolution boost", &app->evolution_speed, 1.0f, 2.0f * std::numbers::pi_v<float>, "Value: %.2f");
      ImGui::PopItemWidth();

      ImGui::Checkbox("Cyclical time", &app->reverse_time);

    ImGui::SeparatorText("RUNTIME OUTPUT");

      if (app->measuring_fft_plans) {
        ImGui::Text("Measuring FFT plans for this machine (one time)...");
      } else if (app->sim_initializing) {
        ImGui::Text("Initializing simulation...");
      } else {
        ImGui::Text("Current redshift value %.3f", app->current_redshift);
      }

      if (app->frames_per_second > 0.0f) {
        ImGui::Text("%.3f ms/frame (%.1f FPS)", 1000.0f / app->frames_per_second, app->frames_per_second);
      } else {
        ImGui::Text("-- ms/frame (-- FPS)");
      }

      if (!app->error_message.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Error: %s", app->error_message.c_str());
        ImGui::PopTextWrapPos();
      }

  ImGui::End();
}

