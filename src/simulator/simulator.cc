
#include "simulator.hh"
#include "fftw3f_util.hh"
#include <fstream>
#include <iomanip>
#include <iostream>


ParticleMeshSimulator::ParticleMeshSimulator(const std::filesystem::path &fft_wisdom_file,
                                             const std::filesystem::path &bundled_fft_wisdom_file) {
  fft_util::init_fftw3f(fft_wisdom_file, bundled_fft_wisdom_file);
  this->pm_system = std::make_unique<ParticleMeshSystem>();
}

ParticleMeshSimulator::~ParticleMeshSimulator() {
  this->pm_system.reset();
  fft_util::cleanup_fftw3f();
}

void ParticleMeshSimulator::initialize_simulation(const double redshift,
                                                  const int ntimesteps,
                                                  const int nbods,
                                                  const int ngrid,
                                                  const float gridlength,
                                                  const InitOptions &options) {
  this->pm_system->setup_system(particle_count(nbods, options.method), ngrid,
                                gridlength);
  this->space_time.setup_time(redshift, ntimesteps);
  this->pm_system->initialize_system(
      this->space_time.get_time_scale(), options);
}

bool ParticleMeshSimulator::advance_single_timestep(float evolution_speed, bool reverse_time) {

  if (this->space_time.at_boundary()) {
    if (!reverse_time) return false;
    this->space_time.reverse();
    if (this->space_time.at_boundary()) return false;
  }

  this->pm_system->integrate_timestep(static_cast<float>(this->space_time.get_dt()),
                                      this->space_time.get_time_current(), evolution_speed);
  this->space_time.advance();
  return true;
}

void ParticleMeshSimulator::set_backward(bool backward) {
  if (backward != this->running_backward()) this->space_time.reverse();
}

bool ParticleMeshSimulator::running_backward() const {
  return this->space_time.running_backward();
}

bool ParticleMeshSimulator::at_start() const { return this->space_time.at_start(); }
bool ParticleMeshSimulator::at_end() const { return this->space_time.at_end(); }

std::array<float, 3>*
ParticleMeshSimulator::get_positions() {
  return this->pm_system->pPos.data();
}

float*
ParticleMeshSimulator::get_mass_density() {
  return this->pm_system->gMass.data();
}

std::vector<float, fftwf_allocator<float>>&
ParticleMeshSimulator::get_mass_density_ref() {
  return this->pm_system->gMass;
}

int ParticleMeshSimulator::get_num_particles() const {
  return static_cast<int>(this->pm_system->pPos.size());
}

double ParticleMeshSimulator::get_redshift() {
  return this->space_time.get_redshift_current();
}
