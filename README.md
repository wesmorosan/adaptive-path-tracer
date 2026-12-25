# Adaptive Path Tracer

**Author:** [Wes Morosan](https://github.com/WesMorosan) · **Built with:** C++17, Python

An offline path tracer that looks at a scene before rendering it. Short pilot passes measure the lighting, choose one of three sampling methods for every image tile, and find the surfaces where light focused by glass and mirrors lands. At equal render time it had a lower error than a fixed method in five of six test scenes, and 86.5% less error on the focused light in Lens atelier.

The baseline is a path tracer with power-weighted light sampling and multiple importance sampling (MIS). Both sides use the same geometry, camera, materials, bounce limit and display transform. Error is the root mean square error (RMSE) in linear RGB, measured over the whole frame and over two caustic regions that were chosen before the runs. [Results report](docs/results.pdf)

| Conventional MIS, 20 s | Adaptive, 20 s | Method chosen by each tile |
| --- | --- | --- |
| ![MIS](docs/lens_atelier-mis-20.webp) | ![Adaptive](docs/lens_atelier-adaptive-20.webp) | ![Routing map](docs/lens_atelier-route-20.webp) |

- **Routing from measured transport.** A pilot evaluates three direct samplers for each tile. A second pilot tests where light focused by glass and mirrors lands.
- **Sparse and dense lighting.** Six configurations range from a one-panel Cornell box to a hall with 96 fixtures.
- **Measured results.** Linear HDR films, three seeds per condition, and two independent 65,536-sample references for the caustic regions.

## Open the project

1. Clone or download the repository.
2. Open **Gallery.html** for the finished renders. Select a scene, then **Compare** and drag the divider between conventional MIS and adaptive transport. **Routing map** shows the direct sampler chosen by each tile plus the observed frequency of photon gathering on primary surfaces.
3. On 64-bit Windows 10/11, double-click **Run_Transport_Lab.cmd** to start the live renderer and open a local browser tab. The viewer uses Python 3 (3.9 or newer recommended). The renderer is compiled on the first start, which needs Visual Studio C++ Build Tools, GCC or Clang. Open **Render**, choose a scene, and click **Start render**. On Linux or macOS run `python3 viewer.py`.
4. The image updates as passes accumulate. New renders are written to **renders/**. The PNG is display-ready, the PFM preserves scene-linear HDR, and JSON contains timings, sample counts, routing choices, and transport counters. Render the same settings/seed again for the same fixed-pass result.

## A short walkthrough

- **Lens atelier**. Follow the compact lamp through the glass sphere to the bright patch on the plinth. Switch between the raw beauty and the map. Pink marks diffuse receiver samples where the photon pilot activated. On the glass itself, the path follows reflection or refraction.
- **Lantern concourse**. Inspect the floor between the benches under 96 fixtures. A single fixed light distribution must cover the whole hall. Local RIS samples multiple candidates and traces one final shadow ray. Spatial reuse imports candidate reservoirs from compatible neighboring surfaces.
- **Prism court** combines both problems in one view. The sphere and prism sit among diffuse stone, rough metals and 47 light panels. The two selectors operate independently. A diffuse surface can use a direct sampler and receive caustic light simultaneously.
- **RTXDI Arcade** has both the cabinet-only lighting configuration and an explicitly relit variant with 36 added ceiling panels. These share the same imported geometry and textures. **RTXDI Cornell box** is a one-panel diffuse control. See [asset provenance](docs/RTXDI-scenes.md).

## Render from a terminal

From this project directory on Windows:

```powershell
.\build\transport.exe --scene scenes/lens_atelier.scene --mode adaptive --width 960 --height 600 --spp 128 --depth 7 --threads 8 --seed 42 --out renders/lens
.\build\transport.exe --scene scenes/lens_atelier.scene --mode mis --width 960 --height 600 --spp 128 --depth 7 --threads 8 --seed 42 --out renders/lens_mis
```

On Linux the binary is `./build/transport`. To compile from source, run `python build.py --force` with Visual Studio C++ Build Tools, GCC or Clang. Use the executable path printed by the builder. The CLI accepts `--help`. For an equal-time run set, for example, `--seconds 20 --spp 2000000`; rendering ends after the first complete pass that reaches the wall-time budget. The maximum pass count also applies. Timings include scene loading, BVH construction, pilots, allocation, photon tracing and accumulation. Final file encoding is timed separately by the benchmark harness through process completion.

| CLI mode | Direct transport | Caustic transport and pixel allocation |
| --- | --- | --- |
| pt | BSDF continuation | Camera paths, uniform pixel allocation |
| mis | Light sampling + BSDF, power-heuristic MIS | Camera paths, uniform |
| ris | Local weighted reservoir at the primary non-delta hit, conventional MIS deeper | Camera paths, uniform |
| spatial | Spatial reservoir reuse at the primary non-delta hit, conventional MIS deeper | Camera paths, uniform |
| hybrid | Fixed conventional MIS | Independently gated caustic photon gathering, uniform |
| adaptive | Pilot-selected MIS, local RIS or spatial reuse at the primary hit, conventional MIS deeper | Independently gated photon gathering plus variable per-pixel allocation |

On benchmark seed 41, the same code assigned conventional MIS to 64 of 70 tiles in the one-panel Cornell box. In the relit Arcade it chose local RIS in 51 tiles, spatial reuse in eight, and MIS in eleven. Neither scene emitted caustic photons. In Lens atelier, the independent photon pilot activated 6,844 primary camera samples during the matching trial.

**What the maps show.** Blue denotes MIS, gold denotes local RIS, and teal denotes spatial reuse. These are tile policies. A ray hitting a mirror, glass, sky or emitter takes its corresponding transport path directly. Pink blends into the map in proportion to actual primary photon activations. Deep-bounce activations are counted separately in JSON. Pixel allocation controls the number of camera samples; `spp` is the number of global passes. Inspect `mean_spp`, `min_spp` and `max_spp` for actual counts. `--allocation 0` disables variable allocation, and `--photons 0` disables the photon component for ablations.

## Study and reproduction

- **results/benchmark.csv** contains the individual trial measurements. **results/summary.json** summarizes the paired comparisons. The report names the reference noise estimates and the limitations of three seeds per condition.
- **results/references/** contains the independent HDR reference for each scene, split-reference diagnostics and higher-sample references for the two caustic crops. **results/trial_films.zip** contains the measured trial films.
- **tools/reference.py** renders independent full-frame MIS reference halves. **tools/reference_roi.py** renders just the predefined camera pixels at higher sample counts. **tools/benchmark.py** executes fixed-time runs and scores the HDR films. From the project directory:

```console
python tools/reference.py --out outputs/references
python tools/reference_roi.py --out outputs/references
python tools/benchmark.py all --runs outputs/bench --refs outputs/references --results outputs/summary --gallery outputs/comparison --seconds 2.5 --threads 2
python tools/test.py
```

- **results/ablation_means.csv** summarizes another 24 runs separating the effects of photons and per-pixel allocation. Read [component experiment](docs/ablation.md) for the controls and reproduction command.
- **tools/render_gallery.py** reproduces the high-sample stills. The capture settings, scene digest, render time and transport counters accompany each beauty image. The raw film measurements are independent of any optional image denoising. The gallery also includes Intel Open Image Denoise finishes for each raw beauty. [Using OIDN on new renders](docs/denoising.md)
- To try your own scene, add a `.scene` file to **scenes/** and reopen the viewer. Provide a camera, lights, geometry and material properties. The selection logic reads the scene at runtime. It uses no scene names, hand-painted caustic masks or precomputed reference values. [Scene syntax and OBJ support](docs/scene-format.md)

## Implementation

| File | Responsibility |
| --- | --- |
| src/world.hpp and src/texture.hpp | Binned BVH, rays and intersections, OBJ/UV import, finite emitters, diffuse, GGX visible-normal metal, mirror, Fresnel dielectric |
| src/integrator.hpp | MIS, local RIS, spatial reservoir construction/combination, visibility and path-class accounting |
| src/caustics.hpp | Importance-guided light emission, independent pilot and flux maps, surface compatibility and finite-radius density estimation |
| src/policy.hpp | Seeded sample streams, Sobol camera jitter with per-pixel digital shifts, disjoint pilots, routing and variable per-pixel sample allocation |
| src/main.cpp | Pass scheduling, photon batches, accumulation, diagnostics and linear/display output |
| viewer.py, Gallery.html, view/ | Local render UI and offline comparison gallery |

The tested renderer reduced whole-frame linear RMSE against MIS on five of six configurations. It led the full group of tested methods on four. Fixed MIS with caustic photons led on Prism court, and ordinary MIS led in the cabinet-only Arcade. For the two predefined caustic receiver crops, adaptive reduced error by 86.5% and 76.1% against ordinary MIS. These are three-seed means at one budget.

## Technical scope

The reservoir implementation uses streaming weighted resampling and one spatial reuse pass over independently constructed reservoirs. Each pool carries its normalization and candidate multiplicity; destination visibility is evaluated on the selected light sample. The renderer targets still images. NVIDIA's complete RTXDI pipeline, temporal reuse and ReSTIR BDPT are outside this implementation. The photon estimator targets one or more successive ideal reflections/refractions from finite lights to diffuse receivers. Finite kernels can blur narrow caustics; rough-glossy caustics, nested dielectric media, participating media and animated light history do not have specialized estimators here.

Read [how the selection policy works](docs/policy.md), [direct lighting and path partition](docs/direct-lighting.md), [caustic derivation and tests](docs/caustics.md), [scene layouts and receiver definitions](docs/gallery-scenes.md), and [RTXDI asset conversions](docs/RTXDI-scenes.md) for the numerical and asset details.

## Third-party assets

The Cornell box and Arcade scenes are converted from NVIDIA's [RTXDI-Assets](https://github.com/NVIDIA-RTX/RTXDI-Assets) (MIT License, see `scenes/assets/rtxdi/LICENSE.txt`). All other scenes are original.

## References

1. E. Veach. *Robust Monte Carlo Methods for Light Transport Simulation*. PhD thesis, Stanford University, 1997
2. J. Talbot, D. Cline, P. Egbert. [Importance Resampling for Global Illumination](https://diglib.eg.org/items/7b8d7c38-ee96-4415-acdd-3dd164fa8fad). Eurographics Symposium on Rendering, 2005
3. B. Bitterli et al. [Spatiotemporal Reservoir Resampling for Real-Time Ray Tracing with Dynamic Direct Lighting](https://research.nvidia.com/labs/rtr/publication/bitterli2020spatiotemporal/). SIGGRAPH 2020
4. D. Lin et al. [Generalized Resampled Importance Sampling: Foundations of ReSTIR](https://research.nvidia.com/labs/rtr/publication/lin2022generalized/). SIGGRAPH 2022
5. H. W. Jensen. *Realistic Image Synthesis Using Photon Mapping*. A K Peters, 2001
6. E. Heitz. [Sampling the GGX Distribution of Visible Normals](https://jcgt.org/published/0007/04/01/). Journal of Computer Graphics Techniques 7(4), 2018
