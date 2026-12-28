
#pragma once

#include <complex>
#include "grid_utils.hh"
#include "private_grids.hh"
#include <array>
#include <vector>

/*
These functions compute particle accleration as a 4-step process.
1. compute_grid_mass_distribution() distributes particles masses onto the grid.
2. compute_grid_potential() computes the grid gravitational potential field from
the grid mass distribution.
3. compute_grid_acceleration() calculates the grid acceleration field from the
grid potential field.
4. compute_particle_acceleration() interpolates the grid acceleration field onto
the particles.
*/
int compute_grid_mass_distribution(
    const GridConst &grid, const std::vector<std::array<float, 3>> &pPos,
    std::vector<float> &gMass, PrivateGrids &grids);

float compute_potential_factor(const GridConst &grid, float time_scale);

void compute_grid_potential(
    const GridConst &grid, const float time_scale,
    const std::vector<float> &gMass,
    std::vector<std::complex<float>> &fMass,
    std::vector<float> &gPot);

void compute_grid_acceleration(
    const GridConst &grid,
    const std::vector<float> &gPot,
    std::vector<std::array<float, 3>> &gAcc);

void compute_particle_acceleration(
    const std::vector<std::array<float, 3>> &pPos,
    const std::vector<std::array<float, 3>> &gAcc,
    std::vector<std::array<float, 3>> &pAcc);
