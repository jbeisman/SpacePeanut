
#pragma once

#include "fftw3f_allocator.hh"
#include "fftw3f_util.hh"
#include <complex>
#include "grid_utils.hh"
#include "initial_conditions.hh"
#include "particle_sort.hh"
#include "private_grids.hh"
#include <array>
#include <atomic>
#include <vector>

struct StepFactors {
  float opening_kick;
  float drift;
  float closing_kick;
  float time_scale;
};

StepFactors compute_step_factors(float dt, double time);

void generate_particles(std::vector<std::array<float, 3>> &positions,
                        std::vector<std::array<float, 3>> &velocities,
                        int count, int ngrid, float grid_length, float time_scale,
                        const InitOptions &options, const std::atomic<bool> &cancelled);

class ParticleMeshSystem {
public:
  ParticleMeshSystem() = default;
  ParticleMeshSystem(const int nbods, const int ngrid, const float gridlength);
  void setup_system(const int nbods, const int ngrid, const float gridlength);
  void initialize_system(const float time_scale, const InitOptions &options);
  void integrate_timestep(const float dt, const double time);

  std::vector<std::array<float, 3>> pPos;           // particle positions
  std::vector<std::array<float, 3>> pVel;           // particle velocities
  std::vector<std::array<float, 3>> pAcc;           // particle accelerations
  std::vector<std::array<float, 3>> gAcc;           // grid acceleration
  std::vector<float, fftwf_allocator<float>> gMass; // grid mass distribution
  bool keep_particle_order = false;
private:
  // Calculate long-range acceleration using the PM method
  void get_acceleration(const float time_scale);
  void sort_particles();

  std::vector<float, fftwf_allocator<float>> gPot;                  // grid gravitational potential
  std::vector<std::complex<float>, fftwf_allocator<std::complex<float>>> fMass; // fftw3 float32 complex type - used in DFTs
  std::unique_ptr<fft_util::Plans> fft_plans;                       // struct containing fftw3 plans
  GridConst grid;                                                   // grid metadata
  SortBuffers sort_buffers;
  PrivateGrids private_grids;
  int steps_since_sort = 0;
  int sorted_slabs = 0;
  bool slab_baseline_pending = true;
  bool resort_pending = false;
};
