
#pragma once

#include "particle_mesh_system.hh"
#include "space_time.hh"
#include <cmath>

class ParticleMeshSimulator {

public:
  ParticleMeshSimulator();
  void initialize_simulation(const double redshift, const int ntimesteps,
                             const int nbods, const int ngrid,
                             const float gridlength,
                             const InitOptions &options);
  bool advance_single_timestep(bool reverse_time);
  void set_backward(bool backward);
  bool running_backward() const;
  bool at_start() const;
  bool at_end() const;
  std::array<float, 3>* get_positions();
  float* get_mass_density();
  std::vector<float>& get_mass_density_ref();
  double get_redshift();
  int get_num_particles() const;

private:
  std::unique_ptr<ParticleMeshSystem> pm_system;
  SpaceTime space_time;
};
