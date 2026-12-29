# SpacePeanut

SpacePeanut is a toy cosmology simulator that runs in real time on a laptop. It follows millions of particles as gravity pulls a nearly uniform early universe into the filaments, clusters and voids of the cosmic web, from redshift 50 to today.

### [▶ Run it in your browser](https://jbeisman.github.io/SpacePeanut/)

The browser version needs nothing installed, just a browser with WebGPU, such as a current version of Chrome, Edge or Safari. You can also [build the desktop version](#build-the-desktop-version), which adds CPU compute.

![A cube of particles collapsing from a smooth haze into a web of filaments and clusters over 13 billion years](media/evolution_light.avif "16,003,008 particles, 128³ grid, 36 Mpc/h grid length")

![Six stages of the simulation, from a smooth cube at redshift 50 to a web of dark filaments with bright clusters today](media/evolution_stages.webp "32,768,000 particles, 256³ grid, 36 Mpc/h grid length")

The simulation can run on the CPU, using OpenMP or TBB, or on the GPU, using WebGPU compute shaders. It is drawn with WebGPU, through [Dawn](https://dawn.googlesource.com/dawn) on the desktop, with a Dear ImGui interface on top of SDL3.

## Features
- CPU compute (desktop only) or GPU compute
- Zel'dovich or uniform random initial conditions, reproducible from a seed
- Forward and backward playback
- Glow rendering with soft particles and adjustable exposure
- Particles colored by local density, with five color palettes and an optional log scale
- Grids from 32³ to 512³, with particle counts limited by available memory

## Desktop requirements
- macOS or Linux
- Git, CMake 3.25 or newer, and a C++20 compiler
- macOS: [Homebrew](https://brew.sh), which the build uses to install `libomp` and `pkgconf`
- Linux: a working Vulkan driver, and the [packages SDL needs](https://github.com/libsdl-org/SDL/blob/main/docs/README-linux.md) to build with X11 or Wayland support

## Build the desktop version
```
git clone https://github.com/jbeisman/SpacePeanut.git
cd SpacePeanut
cmake --workflow --preset rel-omp
./build/rel-omp/bin/spacepeanut
```

The first build needs network access and takes a while, because it downloads and compiles Dawn and the other dependencies with [vcpkg](https://github.com/microsoft/vcpkg). It uses `$VCPKG_ROOT` if that is set, and otherwise clones vcpkg into `~/.cache/spacepeanut/vcpkg`.

| Preset | Build type | CPU threading |
|---|---|---|
| `rel-omp` | Release | OpenMP |
| `rel-tbb` | Release | TBB |
| `dbg-omp` | Debug | OpenMP |
| `dbg-tbb` | Debug | TBB |

## Browser version
The browser version only has GPU compute. Browsers do not report how much GPU memory there is, so the controls show how much a simulation needs, but cannot warn you if it will not fit. The page pauses briefly while it creates the starting particles.

To build it, install [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) 7.0.5 and Ninja, and set `EMSDK` to the emsdk folder. Then:
```
cmake --workflow --preset web
python3 -m http.server --directory build/web/site
```
Open http://localhost:8000 to run it. Every push to `main` publishes the page through [GitHub Pages](.github/workflows/pages.yml).

## Using it
Press the play button to create a universe and run it, or INITIALIZE to look at the starting state first. Drag to rotate the view, scroll to zoom, and press Escape to quit. To change the inputs of an existing simulation, press RESET and start again.

A good rule of thumb for creating good-looking cosmic webs is to use 2 to 8 times as many particles as grid cells, and to set the grid length close to 1/4 of the grid resolution. Other configurations can be just as interesting, so experiment!

## How it works
The particle-mesh method computes gravity on a grid instead of between pairs of particles. This makes long-range forces very fast to calculate, but smooths out forces at scales near the grid spacing. Each step:

1. Moves the particles with a time-reversible leapfrog (kick-drift-kick) integrator.
2. Spreads their mass onto the grid with cloud-in-cell weighting.
3. Solves Poisson's equation for the gravitational potential, using a Fourier transform and periodic boundaries.
4. Takes the gradient of the potential to get the acceleration on the grid.
5. Interpolates the acceleration back to the particles with the same cloud-in-cell weighting.

The universe expands according to a flat ΛCDM model with Ωm = 0.3158, ΩΛ = 0.6842 and H₀ = 70 km/s/Mpc. Distances are comoving, meaning they expand with the universe, so the box stays the same size while matter clumps inside it. The Zel'dovich initial conditions use a BBKS power spectrum with nₛ = 0.965 and σ₈ = 0.811.

## License
[MIT](LICENSE), except for the bundled code in [third_party](third_party), which keeps its own licenses.
