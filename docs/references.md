# Reference images and residual noise

Each comparison uses the same fixed scene, camera, linear RGB units, and maximum of seven scattering events. The full-frame reference is the mean of two separately seeded conventional MIS path traces. Each uses the power-weighted finite-light sampler and one BSDF continuation, with no photon map, reservoir reuse, denoising, or clamping. The depth limit defines the comparison target. Any error shared by all camera-path implementations can persist in this reference.

The full-frame images are 160 × 100. Lens Atelier and Prism Court use 1,024 samples per pixel per seed (2,048 combined). Lantern Concourse, NVIDIA Cornell Box, and both Arcade lighting configurations use 384 per seed (768 combined). Each renderer uses the same unaltered geometry and camera for its candidate and its reference. Files are in `results/references/<scene>/reference.pfm`. Their JSON companions record both seeds, sample counts, residual-noise estimates and the original run times.

The two caustic crops have a second reference rendered at 32,768 samples per pixel per seed (65,536 combined). The cropped renderer preserves the full-frame ray, Sobol digital shift, per-pixel index and sample stream. Only the pixel loops are restricted. A regression comparison at 1,024 spp reproduced all 510 Lens crop channel values bit for bit from the full-size image. Use `roi_reference.pfm` for these region measurements. Full-frame scores always use the uniform reference.

| Crop | Top left (included) | Bottom right (excluded) | Width × height |
|---|---|---|---|
| Lens Atelier | (76, 70) | (93, 80) | 17 × 10 |
| Prism Court | (53, 60) | (65, 65) | 12 × 5 |

For two independent reference halves A and B constructed with the same sample count, the squared difference estimates twice the variance of a single half. The variance of their mean is half that single-half variance. Consequently the estimated noise floor of the combined reference is `RMSE(A, B) / 2`, with the RGB mean taken across all included channel values. This is a statistical estimate with its own uncertainty. Each JSON file also includes the difference measured after the renderer's exposure-zero ACES fit and sRGB display transfer. Halving that display-space difference gives an approximation because tone mapping is nonlinear. The linear comparison retains all bright emitter and caustic values.

## Reproduce the reference data

From the project directory, both commands use the same scene names and output folder layout as the supplied reference images. The first builds the native renderer if needed. The second builds the small region-reference driver from its source.

```sh
python tools/reference.py --out outputs/references --threads 4
python tools/reference_roi.py --out outputs/references --threads 3
```

To regenerate just one scene, append `--scene lens_atelier` or another bundled stem. The scripts use the Python standard library. The optional region-reference rebuild needs a C++17 compiler. The larger interactive images have their own native resolution and sampling budgets. Use the fixed 160 × 100 linear images for the numerical comparisons reported by the project.
