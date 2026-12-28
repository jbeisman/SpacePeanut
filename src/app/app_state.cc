#include "app.hh"
#include "cpu_simulation.hh"
#include <algorithm>
#include <exception>
#include <random>

void AppState::createSimulation() {
	this->cpu_simulation = std::make_unique<CPUSimulation>();
	this->simulation = this->cpu_simulation.get();
}

void AppState::selectSimulation() {
	if (this->gpu_compute && !this->gpu_simulation) {
		this->gpu_simulation = this->backend->create_gpu_simulation();
	}
	Simulation *selected = this->gpu_compute && this->gpu_simulation ? this->gpu_simulation.get() : this->cpu_simulation.get();
	if (selected != this->simulation) {
		this->simulation->reset();
		this->simulation = selected;
	}
}

bool AppState::usesGPUCompute() const {
	const bool has_simulation = this->sim_initialized || this->sim_initializing;
	return has_simulation ? this->simulation == this->gpu_simulation.get() : this->gpu_compute;
}

void AppState::initializeSimulation() {
	const int particles = this->init_method == InitMethod::Zeldovich ? this->nbods_lattice : this->nbods;
	const int init_seed = this->use_seed ? this->seed : static_cast<int>(std::random_device{}() >> 1);
	this->used_seed = init_seed;
	this->error_message.clear();
	this->selectSimulation();
	this->sim_initializing = true;
	this->simulation->initialize({this->rshift, this->nsteps, particles, this->ngrid, this->gmax,
		{this->init_method, static_cast<std::uint32_t>(init_seed), this->zeldovich_noise}});
}

void AppState::pollSimulation() {
	try {
		this->simulation->update({!this->pause_state, this->evolution_speed, this->reverse_time}, *this->renderer);
	} catch (const std::exception &e) {
		this->handleSimulationError(e.what());
	}

	const SimulationStatus status = this->simulation->status();
	this->measuring_fft_plans = status.preparing;
	this->current_redshift = status.redshift;
	this->running_backward = status.backward;
	this->at_start = status.at_start;
	this->at_end = status.at_end;
	if (status.initialized && !this->sim_initialized) {
		this->sim_initialized = true;
		this->sim_initializing = false;
		this->change_color_palette = true;
	}
}

void AppState::recordFrame() {
	this->frame_rate.update(true);
	const SimulationStatus status = this->simulation->status();
	if (!this->sim_initialized || this->pause_state || status.finished) {
		this->step_rate = {};
	} else {
		this->step_rate.update(status.new_frame);
	}
}

void RateCounter::update(bool ticked) {
	constexpr auto WINDOW = std::chrono::seconds(1);
	constexpr auto REFRESH = std::chrono::milliseconds(500);

	const auto now = std::chrono::steady_clock::now();
	if (ticked) {
		this->ticks.push_back(now);
	}
	while (this->ticks.size() > 2 && now - this->ticks[1] >= WINDOW) {
		this->ticks.pop_front();
	}

	if (this->ticks.size() < 2 || now - this->updated_at < REFRESH) {
		return;
	}
	this->updated_at = now;

	const std::chrono::duration<float> span = this->ticks.back() - this->ticks.front();
	const std::chrono::duration<float> since_last = now - this->ticks.back();
	this->per_second = 1.0f / std::max(span.count() / static_cast<float>(this->ticks.size() - 1), since_last.count());
}

void AppState::handleSimulationError(const std::string &message) {
	SDL_Log("Simulation error: %s", message.c_str());
	this->resetSimulation();
	this->error_message = message;
}

bool AppState::recoverGraphics() {
	this->resetSimulation();
	this->simulation = this->cpu_simulation.get();
	this->gpu_simulation.reset();
	this->renderer.reset();
	if (!this->backend->recover_device()) {
		return false;
	}
	this->renderer = this->backend->create_renderer();
	this->error_message = "The GPU connection was lost and has been restarted. Any running simulation was reset.";
	return true;
}

void AppState::displaySimulation(int width, int height) {
	try {
		this->renderer->display(width, height, this->display);
	} catch (const std::exception &e) {
		this->handleSimulationError(e.what());
	}
}

void AppState::resetSimulation() {
	this->pause_state = true;
	this->execute_sim_init = false;
	this->sim_initialized = false;
	this->sim_initializing = false;
	this->change_color_palette = true;
	this->simulation->reset();
	this->renderer->clear();
}

void AppState::runSimulation(bool backward) {
	this->pause_state = false;
	this->execute_sim_init = true;
	this->running_backward = backward;
	this->simulation->set_backward(backward);
}

void AppState::changeColors() {
	this->renderer->change_color(this->color);
	this->change_color_palette = false;
}

void AppState::dragStart(const glm::vec2 &mouse_pos) {
	this->renderer->camera.start_drag(mouse_pos);
}

void AppState::dragUpdate(const glm::vec2 &mouse_pos, const glm::vec2 &view_size) {
	this->renderer->camera.update_drag(mouse_pos, view_size);
}

void AppState::dragEnd() {
	this->renderer->camera.end_drag();
}

void AppState::zoomUpdate(float scroll_offset) {
	this->renderer->camera.update_zoom(scroll_offset);
}
