
// This must be defined in exactly one source file
#define SDL_MAIN_USE_CALLBACKS

#include "app.hh"

#include <SDL3/SDL_main.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

SDL_AppResult SDL_AppInit(void **appstate, int, char **) {
  *appstate = new AppState;
  auto *app = static_cast<AppState *>(*appstate);

  app->backend = std::make_unique<WebGPUBackend>();

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("Couldn't initialize SDL: %s", SDL_GetError());
    return SDL_APP_FAILURE;
  }

  if (!app->backend->create_window("SpacePeanut", 1280, 800)) {
    return SDL_APP_FAILURE;
  }

  SDL_Window *window = app->backend->window();
  SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED,
                        SDL_WINDOWPOS_CENTERED);
  SDL_ShowWindow(window);

  // Setup Dear ImGui context
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.ConfigFlags |=
      ImGuiConfigFlags_NavEnableKeyboard; // Enable Keyboard Controls
  io.ConfigFlags |=
      ImGuiConfigFlags_NavEnableGamepad; // Enable Gamepad Controls

  // Setup Dear ImGui style
  ImGui::StyleColorsDark();
  // ImGui::StyleColorsLight();

  // Setup scaling
  ImGuiStyle &style = ImGui::GetStyle();
  float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  style.ScaleAllSizes(
      main_scale); // Bake a fixed style scale. (until we have a solution for
                   // dynamic style scaling, changing this requires resetting
                   // Style + calling this again)
  style.FontScaleDpi =
      main_scale; // Set initial font scale. (using io.ConfigDpiScaleFonts=true
                  // makes this unnecessary. We leave both here for
                  // documentation purpose)

  return SDL_APP_CONTINUE;
}

// This function runs when a new event (mouse input, keypresses, etc) occurs.
SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *ev) {
  auto *app = static_cast<AppState *>(appstate);

  if (app->renderer) {
    ImGui_ImplSDL3_ProcessEvent(ev);
  }

  // Quit if escape key pressed, window is closed, or termination signal is
  // received
  if ((!IS_WEB && ev->type == SDL_EVENT_KEY_DOWN && ev->key.key == SDLK_ESCAPE &&
       !ImGui::GetIO().WantCaptureKeyboard) ||
      (ev->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
       ev->window.windowID == SDL_GetWindowID(app->backend->window())) ||
      (ev->type == SDL_EVENT_QUIT)) {

    // Stop and exit
    return SDL_APP_SUCCESS;
  }

  if (!app->renderer) {
    return SDL_APP_CONTINUE;
  }

  ImGuiIO &io = ImGui::GetIO();

  // Handle mouse inputs
  switch (ev->type) {

  case SDL_EVENT_MOUSE_BUTTON_DOWN:
    if (ev->button.button == SDL_BUTTON_LEFT) {
      app->mouse_dragging = true;

      if (!io.WantCaptureMouse) {
        app->dragStart(glm::vec2(ev->button.x, ev->button.y));
      }
    }
    break;

  case SDL_EVENT_MOUSE_MOTION:
    if (app->mouse_dragging) {

      if (!io.WantCaptureMouse) {
        int w, h;
        SDL_GetWindowSize(app->backend->window(), &w, &h);
        app->dragUpdate(glm::vec2(ev->motion.x, ev->motion.y), glm::vec2(w, h));
      }
    }
    break;

  case SDL_EVENT_MOUSE_BUTTON_UP:
    if (ev->button.button == SDL_BUTTON_LEFT) {
      app->mouse_dragging = false;

      if (!io.WantCaptureMouse) {
        app->dragEnd();
      }
    }
    break;

  case SDL_EVENT_MOUSE_WHEEL:
    if (!io.WantCaptureMouse) {
      app->zoomUpdate(ev->wheel.y);
    }
    break;

  }


  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *appstate) {
  auto *app = static_cast<AppState *>(appstate);

  if (!IS_WEB && (SDL_GetWindowFlags(app->backend->window()) & SDL_WINDOW_MINIMIZED)) {
    SDL_Delay(10);
  }

  if (app->renderer && app->backend->device_lost()) {
    app->recoverGraphics();
  }
  if (!app->renderer) {
    const WebGPUBackend::DeviceState state = app->backend->poll_device();
    if (state == WebGPUBackend::DeviceState::Pending) {
      return SDL_APP_CONTINUE;
    }
    if (state == WebGPUBackend::DeviceState::Failed || !app->backend->init_imgui()) {
      return SDL_APP_FAILURE;
    }
    app->renderer = app->backend->create_renderer();
    app->createSimulation();
#ifdef __EMSCRIPTEN__
    emscripten_run_script("hideMessage()");
#endif
  }

  // Start the Dear ImGui frame
  app->backend->new_imgui_frame();
  ImGui::NewFrame();

  // Draw user inputs and controls
  renderUI(app);

  // Rendering
  ImGui::Render();

  int w, h;
  SDL_GetWindowSizeInPixels(app->backend->window(), &w, &h);

  const ImVec4 &clear = app->clear_color;
  app->backend->begin_frame(w, h, {clear.x * clear.w, clear.y * clear.w,
                                   clear.z * clear.w, clear.w});

  if (app->execute_sim_init && !app->sim_initialized && !app->sim_initializing) {
    app->initializeSimulation();
  }

  app->pollSimulation();

  if (app->sim_initialized && app->change_color_palette) {
    app->changeColors();
  }

  if (app->sim_initialized) {
    app->displaySimulation(w, h);
  }

  app->backend->draw_imgui();
  app->backend->end_frame();
  app->recordFrame();

  return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult) {
  auto *app = static_cast<AppState *>(appstate);
  if (ImGui::GetCurrentContext()) {
    app->backend->shutdown_imgui();
    ImGui::DestroyContext();
  }
  delete app;
#ifdef __EMSCRIPTEN__
  emscripten_run_script("showFailure()");
#endif
}
