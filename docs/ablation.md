# What each adaptive component contributes

The full renderer makes three distinct choices. It selects a direct-lighting method for each image tile using its pilot, replaces eligible camera paths through ideal specular interfaces with a photon-density estimate, and varies the number of pixel samples using a coverage probe. A one-component-at-a-time experiment holds direct-light routing fixed and measures the other two features.

| Variant | Photon gathering | Per-pixel sample counts | Direct-light routing |
|---|---|---|---|
| Full | Enabled for eligible receivers | Adaptive | Same tile pilot |
| No photons | Disabled | Adaptive | Same tile pilot |
| Uniform spp | Enabled for eligible receivers | Uniform | Same tile pilot |

Lens Atelier and Prism Court have refractive or reflective caustic paths, so each uses all three variants. Lantern Concourse has no ideal specular object and uses the two allocation variants. Each variant is rendered anew for seeds 41, 73 and 109. Variant order rotates across seeds after a deterministic shuffle. These are separate timed observations from the main benchmark, so the full renderer's sample counts can differ between the two experiments.

Each trial targets 2.5 seconds at 160 × 100 and depth seven on two CPU threads. Charged work includes scene setup, the pilot, coverage and photon preparation, and camera rendering up through the first completed pass after the deadline. The run log also records process time including startup and file writing. Full-frame RMSE uses the independent 768- or 2,048-spp linear reference. The caustic regions use a dedicated 65,536-spp reference. Display RMSE applies the same exposure-zero ACES fit and sRGB transform to both films before measuring the difference. Each reported error is the arithmetic mean of three per-seed RMSEs. Per-seed sample counts, timings, route counts and error measurements are in `results/ablation.csv`.

## Measured effects

| Scene | Variant | Mean seconds | Mean spp | Full linear RMSE | Full display RMSE | Caustic linear RMSE | Caustic display RMSE |
|---|---|---:|---:|---:|---:|---:|---:|
| Lens Atelier | Full | 2.633 | 7.67 | 0.0992 | 0.0504 | 0.3705 | 0.1176 |
| Lens Atelier | No photons | 2.607 | 13.00 | 0.1366 | 0.0566 | 1.0691 | 0.3546 |
| Lens Atelier | Uniform spp | 2.826 | 10.00 | 0.0941 | 0.0523 | 0.4112 | 0.1238 |
| Prism Court | Full | 2.655 | 8.67 | 0.1150 | 0.0835 | 0.3131 | 0.1538 |
| Prism Court | No photons | 2.567 | 12.67 | 0.1282 | 0.0767 | 1.2815 | 0.4086 |
| Prism Court | Uniform spp | 2.631 | 8.00 | 0.1502 | 0.0890 | 0.3278 | 0.1771 |
| Lantern Concourse | Full | 2.878 | 4.00 | 0.3250 | 0.1509 | — | — |
| Lantern Concourse | Uniform spp | 2.713 | 3.33 | 0.4543 | 0.1548 | — | — |

Switching on photon gathering with adaptive pixel allocation already enabled reduced mean linear error in the caustic crop by 65.3% on Lens and 75.6% on Prism. All three seeds improved in each crop. The photon-enabled runs achieved these reductions despite completing fewer camera samples per pixel on average.

With photon gathering enabled, variable allocation reduced mean crop error by 9.9% on Lens and 4.5% on Prism. Its whole-frame effects depended on the scene and metric. On Lantern, allocation reduced whole-frame linear error by 28.5% and display error by 2.5%. On Lens, allocation increased whole-frame linear error by 5.4%. On Prism, photon gathering increased whole-frame display error by 8.9% while substantially improving the selected caustic region.

Individual renderer timings ranged from 2.511 to 3.381 seconds because the stopping condition is checked after a complete pass. Independent timings give different work totals even for identical settings. The three seeds characterize performance at a common time target. The design measures each switch on top of the full renderer. A complete factorial interaction estimate would require an additional variant with both features disabled.

## Reproduce the component test

From the project directory, `python tools/ablation.py all` runs the 24 trials and scores their output against `results/references/`. An existing executable can be selected with `--binary`. On Linux the recorded trial used logical CPU affinity 0,1. To request the same affinity on a machine that provides these logical CPUs, use `taskset -c 0,1 python tools/ablation.py all`. The recorded output contains the renderer binary SHA-256 for verification. A separate `python tools/ablation.py score` recalculates both CSVs from the existing linear films in `outputs/ablation/`.

To check the shipped component scores without rerendering, unpack `results/ablation_films.zip` into `outputs/shipped_ablation` and run `python tools/ablation.py score --runs outputs/shipped_ablation --results outputs/ablation_rescore`. The archive contains all 24 HDR films, per-run counters, elapsed times and the run manifest.
