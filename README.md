## SpacePeanut

SpacePeanut is a toy cosmology simulator with an Imgui UI and an OpenGL renderer, built on top of SDL3. Shared-memory CPU parallelism utilizing either TBB or OpenMP is used to allow real-time visualization of simulations containing millions of particles on common laptops. A WebGPU renderer, which can also run the simulation on the GPU, is in development.

## Features:
- Arcball camera
- Input and control UI
- Zel'dovich (with optional noise added to the lattice) or uniform random initial conditions, reproducible from a seed
- Built-in renderer that uses grid mass density to color particles
- Dynamic color palette


## Particle-mesh method
The particle-mesh computational technique allows efficient simulation of gravitational forces in a system of many interacting particles. The primary feature of this method is extremely fast calculation of long-range forces. However, the method neglects to represent short range forces (on the scale of the grid resolution). The method can be broken down into 4 coherent steps:

1. Transfer particle mass to the grid. The cloud-in-cell method is used here for particle<->grid transfer.
2. Calculate grid gravitational potential by solving Poisson's equation. Periodic boundary conditions mean we can use the Discrete Fourier Transform to solve.
3. Calculate grid force by taking the gradient of potential.
4. Interpolate grid force onto the particles using the cloud-in-cell method.

## Building
This project uses CMake and git. GLEW, GLM, TBB and FFTW3 are built with [vcpkg](https://github.com/microsoft/vcpkg). The first configure clones it into `~/.cache/spacepeanut/vcpkg`, or uses `$VCPKG_ROOT`, and needs network access. If Ninja is missing, vcpkg downloads it. On macOS it also runs `brew install libomp pkgconf`.

CMake presets are set, so the build is best invoked with one of the following combinations of Release or Debug builds and OpenMP or TBB backends:
```
cmake --workflow --preset rel-omp
cmake --workflow --preset rel-tbb
cmake --workflow --preset dbg-omp
cmake --workflow --preset dbg-tbb
```

Everything is built under `build/`. The program and its shaders are in `build/<preset>/bin/`, for example:
```
./build/rel-omp/bin/spacepeanut
```
The third-party libraries in `build/deps/` are shared by these presets.

A WebGPU renderer is in development. To build with its dependency, [Dawn](https://dawn.googlesource.com/dawn), use the `rel-omp-webgpu` or `dbg-omp-webgpu` preset. They turn on the `SP_WEBGPU` CMake option and keep their libraries in `build/deps-webgpu/`. The first build compiles Dawn, which takes a while. OpenGL is still the default. Choose the renderer when starting the program:
```
./build/rel-omp-webgpu/bin/spacepeanut --renderer=webgpu
```
The WebGPU renderer supports every display mode. Simulations run on the CPU by default with either renderer.

With the WebGPU renderer, the "Compute" setting can run the simulation on the GPU instead. It applies when you press INITIALIZE. The starting particles are still created on the CPU, then the particles and density stay on the GPU. Each step is split into small pieces that are spread over several frames when needed, so large simulations take longer per step instead of freezing the camera. "Gravity boost" only works with CPU compute.

GPU compute needs about 32 bytes of GPU memory per particle, plus 16 bytes per grid cell. The controls show the estimate, and a simulation that would not fit is refused with an explanation. The limit is 80% of the GPU's total memory, so other programs using the GPU can still cause a simulation to fail.

Steps per second and frame rate on an M1 Max with a 120 Hz display, drawing glow at 2560x1600 with a still camera. Each range covers early and late, clustered parts of a run:

| Particles, grid | CPU compute | GPU compute |
|---|---|---|
| 4,096,000, 128^3 | 47-61 steps/s, 118-120 FPS | 83-96 steps/s, 118-120 FPS |
| 16 million, 256^3 | 11 steps/s, 109-118 FPS | 19-20 steps/s, 114-119 FPS |
| 64 million, 256^3 | 3.5-3.7 steps/s, 29-35 FPS | 6-7 steps/s, 97-100 FPS |

Moving the camera redraws the particles every frame, which lowers the frame rate of large GPU runs: about 66-78 FPS at 16 million and 16-19 FPS at 64 million. GPU compute has not been timed on other hardware yet.

"Soft" costs more than plain glow while particles are larger than about 3 pixels on screen. When all of them are smaller, as with 64 million particles in the starting view, both cost about the same with the WebGPU renderer.

WebGPU builds also include `webgpu_fft_test`, which compares the GPU FFT with FFTW at every grid size and prints timings. Pass grid sizes, such as `128 256`, to test only those.

`webgpu_physics_test` compares the GPU physics with the CPU at every grid size. It also takes grid sizes, plus these options:
- `--timing`: time each GPU stage instead of checking results.
- `--full-run`: also compare a complete 1,000-step simulation.
- `--particles=N`: change the number of particles.
- `--workgroup=N`: change how many particles each GPU workgroup handles, from 64 to 256.

`webgpu_simulation_test` runs the same simulations with CPU and GPU compute, and compares the color limits and the images in every display mode. It also checks pause, reverse, cyclical time, reset and the memory limits. Pass `--timing PARTICLES GRID`, such as `--timing 16000000 256`, to time frames with a still and a moving camera instead.

The build also measures FFTW plans for the current thread count and saves them in `build/<preset>/bin/`. If the app starts with a thread count that has no saved plans, it measures them once in the background. If the build step can't finish measuring, for example because the machine runs out of memory, it prints a warning and the build carries on. Pass `-DSP_GENERATE_FFT_WISDOM=OFF` to skip the FFTW plan build step.

## Screenshots

![A screenshot of the program in action 1](media/simulation1.png)

![A screenshot of the program in action 2](media/simulation2.png)

