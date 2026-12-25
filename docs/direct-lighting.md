# Direct lighting and path accounting

The direct-lighting integrators share the BVH, camera, materials, maximum scattering depth, one-sided finite emitters and constant environment. They differ in how the first visible surface estimates the integral over the area of all finite lights. Secondary non-delta vertices use standard MIS in all modes except plain PT. Mirror and smooth dielectric vertices use their specular BSDF continuation. Camera samples use a per-pixel digitally shifted 2-D Sobol pattern. Path sampling and donor generation have separate, per-pass random streams. Tone mapping happens after linear radiance accumulation.

## Conventional reference

Plain PT samples only the BSDF. MIS samples one point on a light and also samples the BSDF. The probability of choosing a light primitive is proportional to its area times its emitted luminance. Conditional on the light, a point is sampled uniformly in area. The area PDF for that point is `q = P(light) / area(light)`. For MIS it is converted to a directional density by multiplying by squared distance and dividing by the light's projected cosine. Complementary power-heuristic weights combine direct sampling and emitter hits after a non-delta BSDF sample. Direct visibility through ideal glass is represented by scattering paths through its interfaces.

## Local and spatial reservoirs

Let `F_x(z)` be the RGB contribution density of light point `z` at receiver `x`, including the BRDF, both cosines, inverse squared distance and emitted radiance. Let `V_x(z)` be binary segment visibility. For presampling, the positive scalar target is `T_x(z) = luminance(F_x(z)) + 0.001 q(z)`. Keeping a small positive target on donor-backfacing points preserves the support needed when reusing the sample at another receiver.

1. Draw `M` candidate points from `q` and stream them into a reservoir with weights `T_x(z) / q(z)`.
2. The selected point `y` has correction `W = sum(weights) / (M T_x(y))`.
3. A local reservoir returns `W F_x(y) V_x(y)`. Only the selected point needs a shadow ray. Under this estimator a direct BSDF hit on a finite emitter receives zero weight, because the whole direct integral has already been estimated.
4. Spatial reuse evaluates fresh reservoirs from a guide pixel and up to three neighbors. A donor carrying `(y_j, W_j, M_j)` enters the destination stream with weight `M_j W_j T_x(y_j)`. The destination multiplicity is the sum of participating `M_j`. After selection, apply the same final correction and test visibility at the destination.

The neighbor test uses material ID, normal alignment and 3D receiver separation. It never uses the sampled emitter or its estimated visibility. Each pass generates fresh independent initial reservoirs. This is a static, single spatial reuse pass. Its relation to ReSTIR DI is the streaming RIS estimator and reservoir combination. The project implements neither temporal reuse nor the RTXDI SDK.

## Caustic partition

When the independent photon pilot activates a diffuse receiver, the gather replaces a specific family of light paths. In camera-to-light order the family starts at that diffuse receiver, takes one or more successive ideal mirror or dielectric events, and ends on a finite emitter. A camera-sampled hit from that family contributes zero on this continuation. Direct illumination, environment hits, and paths passing through another non-delta receiver retain their normal estimator. Both photon records and camera paths obey the same scattering-depth limit. This partition prevents brightening the estimate by counting an ordinary emitter path and a photon estimate of that same path family.

## Analytic regression

The fixture in `tests/scenes/direct_sphere.scene` places an 80% diffuse receiver directly below a sphere of radiance 4 and radius 0.5. Its center is at distance 2, the sphere is fully above the horizon, and the sky is black. The projected solid angle is `pi * radius² / distance²`. The exact outgoing radiance in each channel is `0.8 × 4 × 0.5² / 2² = 0.2`. The C++ test compares each estimator's mean with this value and confirms that the spatial run actually uses all four donor pools. It uses 40,000 independent primary samples per estimator.

From the project directory on Linux or macOS:

```sh
c++ -O3 -std=c++17 tests/direct_estimators.cpp -o direct-test
./direct-test tests/scenes/direct_sphere.scene
```

## References

- Talbot, *Importance Resampling for Global Illumination*, 2005. https://scholarsarchive.byu.edu/etd/663/
- Bitterli et al., *Spatiotemporal Reservoir Resampling for Real-Time Ray Tracing with Dynamic Direct Lighting*, 2020. https://research.nvidia.com/publication/2020-07_spatiotemporal-reservoir-resampling-real-time-ray-tracing-dynamic-direct
- Lin et al., *Generalized Resampled Importance Sampling: Foundations of ReSTIR*, 2022. https://research.nvidia.com/publication/2022-07_generalized-resampled-importance-sampling-foundations-restir
