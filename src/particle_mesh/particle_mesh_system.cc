
#include "particle_mesh_system.hh"
#include "acceleration.hh"
#include "grid_utils.hh"
#include "parallel_utils.hh"
#include "periodic_boundary.hh"
#include "utils.hh"
#include "lambdaCDM.hh"
#include "particle_sort.hh"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
constexpr int SORT_INTERVAL = 100;
constexpr std::size_t RESORT_MIN_BYTES = std::size_t{64} << 20;
}

ParticleMeshSystem::ParticleMeshSystem(const int nbods, const int ngrid,
                                       const float gridlength) {
  ParticleMeshSystem::setup_system(nbods, ngrid, gridlength);
}

void ParticleMeshSystem::setup_system(const int nbods, const int ngrid,
                                      const float gridlength) {
  pPos = std::vector<std::array<float, 3>>(nbods);
  pVel = std::vector<std::array<float, 3>>(nbods);
  pAcc = std::vector<std::array<float, 3>>(nbods);
  gAcc = std::vector<std::array<float, 3>>(ngrid * ngrid * ngrid);
  gPot = std::vector<float, fftwf_allocator<float>>(ngrid * ngrid * ngrid);
  gMass = std::vector<float, fftwf_allocator<float>>(ngrid * ngrid * ngrid);
  fMass = std::vector<std::complex<float>, fftwf_allocator<std::complex<float>>>(ngrid * ngrid * (ngrid / 2 + 1));
  grid = GridConst(ngrid, gridlength);
}

void ParticleMeshSystem::initialize_system(const float vmin, const float vmax,
                                           const float time_scale) {
  // Set plans for FFTW3 foward and backward 3D DFTs
  fft_plans = fft_util::create_plans(grid.NGRID, gMass.data(), gPot.data(), reinterpret_cast<fftwf_complex *>(fMass.data()));

  // Initialize grid utilities
  GridCIC::set_grid(grid.NGRID, grid.GMAX);
  GridIDX::set_grid(grid.NGRID);

  // Set random position and velocity perturbation
  initialize_random(pPos, 0.0f, grid.GMAX);
  initialize_random(pVel, vmin, vmax);

  // enforce periodic boundaries and get initial acceleration
  enforce_periodic_boundary_conditions(grid.GMAX, pPos);
  sort_particles();
  get_acceleration(time_scale);

  // scale_velocity
  float time_scale2 = time_scale * time_scale;
  mult_vec3(pVel, time_scale2);
}

void ParticleMeshSystem::integrate_timestep(const float dt, const double time, float speed) {
  const float half_dt = dt / 2;
  float time_scale = std::exp(time);
  float const_factor = speed * half_dt / compute_H(time_scale);

  // Update velocity to time t + dt/2 using time t acceleration
  timer.start("update_particle_velocity");
  update_particle(const_factor, pAcc, pVel);
  timer.end("update_particle_velocity");

  // Update position to time t + dt using time t + dt/2 velocity
  time_scale = std::exp(time + half_dt);
  const_factor = dt / (compute_H(time_scale) * time_scale * time_scale);
  timer.start("update_particle_position");
  update_particle(const_factor, pVel, pPos);
  timer.end("update_particle_position");

  // Enforce periodic boundary conditions
  timer.start("enforce_periodic_boundary_conditions");
  enforce_periodic_boundary_conditions(grid.GMAX, pPos);
  timer.end("enforce_periodic_boundary_conditions");

  if (++steps_since_sort >= SORT_INTERVAL || resort_pending) {
    timer.start("sort_particles");
    sort_particles();
    timer.end("sort_particles");
  }

  // Calculate particle accelerations at time t + dt using positions at time t + dt
  time_scale = std::exp(time + dt);
  timer.start("get_acceleration");
  get_acceleration(time_scale);
  timer.end("get_acceleration");

  // Update velocity to time t + dt using time t + dt acceleration
  const_factor = speed * half_dt / compute_H(time_scale);
  timer.start("update_particle_velocity");
  update_particle(const_factor, pAcc, pVel);
  timer.end("update_particle_velocity");
}

void ParticleMeshSystem::sort_particles() {
  sort_particles_by_cell(grid.GMAX, grid.NGRID, pPos, pVel, pAcc);
  steps_since_sort = 0;
  slab_baseline_pending = true;
  resort_pending = false;
}

void ParticleMeshSystem::get_acceleration(const float time_scale) {
  timer.start("compute_grid_mass_distribution");
  const int slabs = compute_grid_mass_distribution(grid, pPos, gMass);
  timer.end("compute_grid_mass_distribution", false);
  if (slab_baseline_pending) {
    sorted_slabs = slabs;
    slab_baseline_pending = false;
  } else {
    const std::size_t slab_bytes =
        static_cast<std::size_t>(grid.NGRID) * grid.NGRID * sizeof(float);
    const int extra_limit = static_cast<int>(std::max<std::size_t>(
        grid.NGRID / 2, RESORT_MIN_BYTES / slab_bytes));
    if (slabs > sorted_slabs + extra_limit) resort_pending = true;
  }

  timer.start("compute_grid_potential");
  compute_grid_potential(grid, fft_plans.get(), time_scale, fMass, gPot);
  timer.end("compute_grid_potential", false);

  timer.start("compute_grid_acceleration");
  compute_grid_acceleration(grid, gPot, gAcc);
  timer.end("compute_grid_acceleration", false);

  timer.start("compute_particle_acceleration");
  compute_particle_acceleration(pPos, gAcc, pAcc);
  timer.end("compute_particle_acceleration", false);
}
