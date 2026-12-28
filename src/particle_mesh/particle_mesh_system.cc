
#include "particle_mesh_system.hh"
#include "acceleration.hh"
#include "grid_utils.hh"
#include "parallel_utils.hh"
#include "periodic_boundary.hh"
#include "lambdaCDM.hh"
#include "particle_sort.hh"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {
constexpr int SORT_INTERVAL = 100;
constexpr std::size_t RESORT_MIN_BYTES = std::size_t{64} << 20;
}

StepFactors compute_step_factors(const float dt, const double time) {
  const float half_dt = dt / 2;
  const float start_scale = std::exp(time);
  const float middle_scale = std::exp(time + half_dt);
  const float end_scale = std::exp(time + dt);
  return {half_dt / compute_H(start_scale),
          dt / (compute_H(middle_scale) * middle_scale * middle_scale),
          half_dt / compute_H(end_scale),
          end_scale};
}

void generate_particles(std::vector<std::array<float, 3>> &positions,
                        std::vector<std::array<float, 3>> &velocities,
                        const int count, const int ngrid, const float grid_length,
                        const float time_scale, const InitOptions &options,
                        const std::atomic<bool> &cancelled) {
  positions.resize(count);
  if (cancelled) return;
  velocities.resize(count);
  if (cancelled) return;
  initialize_particles(positions, velocities, grid_length, time_scale, options, &cancelled);
  if (cancelled) return;
  enforce_periodic_boundary_conditions(grid_length, positions);
  if (cancelled) return;
  std::vector<std::array<float, 3>> accelerations;
  SortBuffers buffers;
  sort_particles_by_cell(grid_length, ngrid, positions, velocities, accelerations, buffers);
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
  const std::size_t ng = static_cast<std::size_t>(ngrid);
  const std::size_t ncell = ng * ng * ng;
  gAcc = std::vector<std::array<float, 3>>(ncell);
  gPot = std::vector<float, fftwf_allocator<float>>(ncell);
  gMass = std::vector<float, fftwf_allocator<float>>(ncell);
  fMass = std::vector<std::complex<float>, fftwf_allocator<std::complex<float>>>(ng * ng * (ng / 2 + 1));
  grid = GridConst(ngrid, gridlength);
  sort_buffers = SortBuffers{};
  private_grids = PrivateGrids{};
}

void ParticleMeshSystem::initialize_system(const float time_scale,
                                           const InitOptions &options) {
  // Set plans for FFTW3 foward and backward 3D DFTs
  fft_plans = fft_util::create_plans(grid.NGRID, gMass.data(), gPot.data(), reinterpret_cast<fftwf_complex *>(fMass.data()));

  // Initialize grid utilities
  GridCIC::set_grid(grid.NGRID, grid.GMAX);
  GridIDX::set_grid(grid.NGRID);

  initialize_particles(pPos, pVel, grid.GMAX, time_scale, options);

  // enforce periodic boundaries and get initial acceleration
  enforce_periodic_boundary_conditions(grid.GMAX, pPos);
  sort_particles();
  get_acceleration(time_scale);
}

void ParticleMeshSystem::integrate_timestep(const float dt, const double time) {
  const StepFactors factors = compute_step_factors(dt, time);

  // Update velocity to time t + dt/2 using time t acceleration
  update_particle(factors.opening_kick, pAcc, pVel);

  // Update position to time t + dt using time t + dt/2 velocity
  update_particle(factors.drift, pVel, pPos);

  // Enforce periodic boundary conditions
  enforce_periodic_boundary_conditions(grid.GMAX, pPos);

  ++steps_since_sort;
  if (!keep_particle_order && (steps_since_sort >= SORT_INTERVAL || resort_pending)) {
    sort_particles();
  }

  // Calculate particle accelerations at time t + dt using positions at time t + dt
  get_acceleration(factors.time_scale);

  // Update velocity to time t + dt using time t + dt acceleration
  update_particle(factors.closing_kick, pAcc, pVel);
}

void ParticleMeshSystem::sort_particles() {
  sort_particles_by_cell(grid.GMAX, grid.NGRID, pPos, pVel, pAcc, sort_buffers);
  steps_since_sort = 0;
  slab_baseline_pending = true;
  resort_pending = false;
}

void ParticleMeshSystem::get_acceleration(const float time_scale) {
  const int slabs = compute_grid_mass_distribution(grid, pPos, gMass, private_grids);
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

  compute_grid_potential(grid, fft_plans.get(), time_scale, fMass, gPot);

  compute_grid_acceleration(grid, gPot, gAcc);

  compute_particle_acceleration(pPos, gAcc, pAcc);
}
