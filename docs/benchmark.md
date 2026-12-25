# Reproducing the image-error benchmark

The primary question is whether scene-aware rendering produces a lower linear RGB RMSE than usual power-weighted, next-event path tracing with BSDF/light MIS for the same elapsed rendering budget. Every method sees the same camera, geometry, emissions, maximum depth, and display transform. The benchmark includes all six fixtures. It uses 160 × 100 pixels so the independent references and 78 timing trials are practical to reproduce on a CPU.

## Experimental protocol

- Three held-out camera/path seeds per scene: 41, 73, and 109. The independently seeded reference uses conventional MIS. Lens atelier and Prism court use 2,048 samples per pixel across the full frame. Each of the other four scenes uses 768. Separate caustic crops use 65,536 samples per pixel. Each reference is the mean of two separately seeded halves. See the accompanying metadata for split-half noise estimates.
- Equal target of 2.5 seconds per method with two CPU worker threads and maximum scattering depth seven. The supplied Linux run pinned the timer process and its workers to logical CPUs 0 and 1 on a shared host reporting an AMD EPYC 9V74 CPU. Scene loading, BVH construction, independent pilot, allocation probes, donor and photon builds, and sample accumulation are on the renderer's timer. The CSV also records subprocess time including startup, writing PFMs/PPMs, and metrics serialization.
- The renderer stops after the first complete pass that reaches its target. This creates small time differences. Read `render_s` for each trial, alongside `passes` and `mean_spp`. Spatially adaptive allocation gives different pixels different sample counts, available in `min_spp` and `max_spp`.
- The methods are fixed MIS, fresh-camera RIS, spatial reservoir reuse, and adaptive routing with pixel allocation and gated caustic merging. Two scenes also get fixed MIS + caustic merging (`hybrid`). For the other four scenes it is identical to MIS because they have no smooth specular primitive. A per-scene pseudorandom order is rotated across seeds. All benchmark runs share one native executable snapshot.
- Full-frame linear RMSE uses unclipped RGB radiance, including visible emitters and difficult transport paths. The display RMSE measures floating-point values after the renderer's ACES filmic fit and sRGB transfer at exposure 0. Both are computed per RGB channel and averaged over all RGB samples before taking a square root. No denoising is applied.
- The independent lens and prism ROI references use extra sampling only within two predefined rectangles. At 160 × 100 they are `[76,70,93,80)` and `[53,60,65,65)`, respectively, in top-left pixel coordinates. These close-ups give the localized caustic its own score even when most of the full image is dominated by direct lighting. Full-image scores use the uniform reference everywhere.
- Each table value in `method_means.csv` is the arithmetic mean of the three per-image error values for the same scene/method. `benchmark.csv` holds individual trials. The summary gives each method's observations and the observed lowest mean. Three seeds and finite-sample references permit descriptive comparisons; small differences should be checked against per-seed variation and reference noise.

## Measured results

These full-frame values are the arithmetic mean of three linear RGB RMSEs. Lower is better. The actual elapsed times across all 78 trials ranged from 2.501 to 3.169 seconds; the highest value belonged to the cabinet-only adaptive seed 73. The fixed baseline is the ordinary MIS path tracer. Fixed MIS + photons uses the same confidence-gated caustic merging as adaptive, with the direct-lighting method and per-pixel allocation held fixed.

| Scene | Ordinary MIS | Adaptive | Lowest-error tested method |
| --- | ---: | ---: | --- |
| Lens atelier | 0.149186 | 0.067469 | Adaptive |
| Prism court | 0.102095 | 0.088063 | Fixed MIS + photons (0.077649) |
| Lantern concourse | 0.319107 | 0.184237 | Adaptive |
| NVIDIA Cornell | 0.014581 | 0.011744 | Adaptive |
| NVIDIA Arcade, relit | 0.051612 | 0.025276 | Adaptive |
| NVIDIA Arcade, cabinet only | 0.001923 | 0.002075 | Ordinary MIS |

Adaptive reduced error on the two predefined caustic crops by 86.5% for Lens atelier and 76.1% for Prism court against the ordinary MIS baseline. The display-transformed image gives a different ranking in several scenes. For example, Prism court's adaptive full-image display RMSE was 7.7% higher than MIS while its full-image linear RMSE was 13.7% lower. The cabinet-only source emits little light, so both full-image errors there are small in absolute units. Its individual seeds favored adaptive once and MIS twice. The CSVs provide individual samples, elapsed times, region errors, and every fixed-method comparison.

## Repeat or rescore

Run from the project directory with Python 3 and the supplied native renderer or a C++17 compiler. All benchmark and evaluation tools use the Python standard library.

```
python tools/benchmark.py all
```

This records new images and timing receipts in `outputs/bench`. Results and first-seed comparisons are written into `results` and `gallery`. To keep the shipped score tables and comparisons when measuring a different machine, use fresh destinations:

```
python tools/benchmark.py all --runs outputs/my_trials --results outputs/my_results --gallery outputs/my_gallery
```

On Linux, use `taskset -c 0,1` before the command to reproduce the affinity on a system where those logical CPUs are available. To measure a longer budget, append `--seconds 10`. If you want the BSDF-only control in addition to the scored methods, add `--include-pt` and use a new `--runs` directory. Timing variability changes the number of completed paths on different runs or systems.

To verify the reported errors without spending any rendering time, unpack `results/trial_films.zip` into a fresh directory, for example `outputs/shipped_trials`, and run:

```
python tools/benchmark.py score --runs outputs/shipped_trials --results outputs/rescore --gallery outputs/rescore_gallery
```

The archive contains each raw linear PFM, display/route PPM, render counters, and subprocess timings. Full-frame and crop reference PFMs live in `results/references/`. An image editor can open the PFMs directly; their on-disk scanlines run bottom-to-top. Gallery PNGs are the first benchmark seed (41). Higher-resolution gallery beauty frames have their own settings and are excluded from all timing/error metrics.
