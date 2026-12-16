
#include "app.hh"
#include <exception>
#include <new>
#include <random>

AppState::AppState() {
	renderer = std::make_unique<Renderer>();
}

void AppState::initializeSimulation() {
	const int particles = this->init_method == InitMethod::Zeldovich ? this->nbods_lattice : this->nbods;
	const int init_seed = this->use_seed ? this->seed : static_cast<int>(std::random_device{}() >> 1);
	this->used_seed = init_seed;
	try {
		this->renderer->init(this->rshift, this->nsteps, particles, this->ngrid, this->gmax,
			{this->init_method, static_cast<std::uint32_t>(init_seed)});
	} catch (const std::bad_alloc &) {
		this->handleSimulationError("Not enough memory for this many particles or this grid size.");
		return;
	} catch (const std::exception &e) {
		this->handleSimulationError(e.what());
		return;
	}
	this->error_message.clear();
	this->active_particles = this->renderer->num_particles();
	this->sim_initialized = true;
	this->current_redshift = this->renderer->current_redshift;
}

void AppState::updateSimulation() {
	if (this->pause_state == false) {
		try {
			this->renderer->update(this->evolution_speed, this->reverse_time);
		} catch (const std::bad_alloc &) {
			this->handleSimulationError("Ran out of memory while running the simulation.");
			return;
		} catch (const std::exception &e) {
			this->handleSimulationError(e.what());
			return;
		}
		this->current_redshift = this->renderer->current_redshift;
	}
}

void AppState::handleSimulationError(const std::string &message) {
	SDL_Log("Simulation error: %s", message.c_str());
	this->resetSimulation();
	this->error_message = message;
}

void AppState::displaySimulation(float aspect_ratio) {
	this->renderer->display(aspect_ratio, this->clip_factor, this->log_scale);
}

void AppState::resetSimulation() {
	this->pause_state = true;
	this->execute_sim_init = false;
	this->sim_initialized = false;
	this->change_color_palette = true;
	this->renderer->reset_simulator();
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