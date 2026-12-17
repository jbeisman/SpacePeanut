#include "app.hh"
#include <algorithm>
#include <utility>
#include <exception>
#include <random>

AppState::AppState() {
	renderer = std::make_unique<Renderer>();
}

void AppState::startWorker() {
	worker = std::make_unique<SimulationWorker>();
}

void AppState::initializeSimulation() {
	const int particles = this->init_method == InitMethod::Zeldovich ? this->nbods_lattice : this->nbods;
	const int init_seed = this->use_seed ? this->seed : static_cast<int>(std::random_device{}() >> 1);
	this->used_seed = init_seed;
	this->error_message.clear();
	this->sim_initializing = true;
	this->sim_generation = this->worker->initialize({this->rshift, this->nsteps, particles, this->ngrid, this->gmax,
		{this->init_method, static_cast<std::uint32_t>(init_seed), this->zeldovich_noise}});
}

void AppState::pollSimulation() {
	this->measuring_fft_plans = this->worker->measuring_fft_plans();
	if (auto error = this->worker->take_error(); error && error->generation == this->sim_generation) {
		this->handleSimulationError(error->message);
		return;
	}

	this->worker->set_controls(!this->pause_state, this->evolution_speed, this->reverse_time);

	try {
		const std::optional<SimulationSnapshot> snapshot = this->worker->take_snapshot(this->sim_generation);
		if (!snapshot) {
			return;
		}
		if (this->sim_initialized) {
			this->new_sim_frame = this->renderer->upload(*snapshot);
		} else {
			this->renderer->init(*snapshot);
			this->new_sim_frame = true;
			this->sim_initialized = true;
			this->sim_initializing = false;
			this->change_color_palette = true;
		}
		this->current_redshift = snapshot->redshift;
		this->running_backward = snapshot->backward;
		if (const std::optional<FrameTarget> target = this->renderer->map_frame_target()) {
			this->worker->provide_frame_target(this->sim_generation, *target);
		}
	} catch (const std::exception &e) {
		this->handleSimulationError(e.what());
	}
}

void AppState::recordFrame() {
	constexpr auto WINDOW = std::chrono::seconds(1);
	constexpr auto REFRESH = std::chrono::milliseconds(500);

	const bool counting_sim = this->sim_initialized && !this->pause_state;
	const bool presented_new = !counting_sim || std::exchange(this->new_sim_frame, false);
	if (counting_sim != this->counting_sim_frames) {
		this->counting_sim_frames = counting_sim;
		this->frame_times.clear();
	}

	const auto now = std::chrono::steady_clock::now();
	if (presented_new) {
		this->frame_times.push_back(now);
	}
	while (this->frame_times.size() > 2 && now - this->frame_times[1] >= WINDOW) {
		this->frame_times.pop_front();
	}

	if (this->frame_times.size() < 2) {
		this->frames_per_second = 0.0f;
		return;
	}

	if (this->frames_per_second > 0.0f && now - this->fps_updated_at < REFRESH) {
		return;
	}
	this->fps_updated_at = now;

	const std::chrono::duration<double> span = this->frame_times.back() - this->frame_times.front();
	const std::chrono::duration<double> since_last = now - this->frame_times.back();
	const double interval = std::max(span.count() / static_cast<double>(this->frame_times.size() - 1), since_last.count());
	this->frames_per_second = interval > 0.0 ? static_cast<float>(1.0 / interval) : 0.0f;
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
	this->sim_initializing = false;
	this->change_color_palette = true;
	this->sim_generation = this->worker->reset();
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
