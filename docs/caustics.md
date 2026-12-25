# Caustics at a diffuse receiver

A camera ray can hit the floor and miss the small patch of directions that transmits through a glass object to the light. The caustic map follows this light transport in the opposite direction. It shoots photons from one-sided, finite area emitters, follows Fresnel reflection and transmission at smooth glass and reflection at ideal mirrors, and records flux at the first diffuse hit following at least one such event. Ordinary diffuse bounces terminate the light path. The current estimator handles focused light from finite emitters on Lambertian surfaces.

## Emission and gathering

An emitter primitive is selected with probability proportional to area times emitted luminance. Its emission point is uniform in area. The direction proposal is 20% cosine hemisphere and 80% uniform solid-angle cones subtended by bounding spheres around specular geometry. The implementation evaluates the mixture density of **all** cones, including overlapping ones. Directions below the emitter and paths that miss are counted as emission attempts. A shot's initial flux is

`Le * emitter_area * cos(emission) / (number_of_attempts * light_probability * direction_pdf)`.

At each specular event the flux is multiplied by the sampled importance-transport BSDF weight. The receiver uses a normalized Epanechnikov disk kernel `2 * (1 - distance² / radius²) / (pi * radius²)`. Multiplying incident flux density by the local Lambertian BSDF `albedo / pi` gives outgoing radiance. The incident geometric cosine is already present in the photon density. On smooth-shaded receivers a projected-area ratio converts it to the shading-normal convention used by the camera BSDF. Practical surface checks prevent merging across opposite faces, different materials, or nearby parallel layers. A finite radius smooths features and can underestimate illumination near edges and material boundaries.

## Local choice and double counting

One fifth of emitted paths form a pilot map and the rest form a separately seeded production map. A diffuse receiver switches when three compatible pilot photons lie within its radius and scattering-depth limit. This is a local support test, not a proof of minimum error at that point. Only the production map contributes energy. If the gate activates, the camera path sampler excludes only finite-emitter hits reached by passing directly from this receiver through a chain of ideal specular events. Ordinary direct lighting, diffuse interreflection, sky, and camera-visible specular transport still run. A later non-delta hit starts its own decision.

The snapshot radius is in scene units. A wide radius gives a smooth but softened highlight. A narrow radius may show grain or give the ordinary tracer more work when the pilot sees too few photons. The project uses independent photon batches; the actual radius schedule and path counts for a run are encoded in its settings and implementation. This is a surface-density estimator, not a claim to implement the full SPPM or VCM algorithms.

## Normalization check

`tests/photon_energy.cpp` compares the gather against two independent area integrals. A perfectly planar mirror is equivalent to a virtual rectangular lamp. A 40 cm glass slab with IOR 1.5 maps incident angle θ to an offset on the lamp plane given by `1.6 tan(θ) + 0.4 tan(asin(sin(θ)/1.5))`. Integrating the Fresnel transmissions and solid-angle Jacobian gives the expected radiance for precisely two transmission events. This tests flux transport, path-depth partitioning, and normalization for both reflection and refraction. Both fixtures use four seeds, 180,000 shots per seed, 20 receiving points per seed, and a 0.12-unit radius. Reducing the remaining depth budget below the required specular count must disable the corresponding gathers.

| Fixture | Independent quadrature | Measured mean | Relative difference |
| --- | ---: | ---: | ---: |
| Mirror / one reflection | 0.123420 | 0.123347 | −0.06% |
| Glass / two transmissions | 0.306291 | 0.309546 | +1.06% |

Reproduce from the project directory with `c++ -std=c++17 -O3 tests/photon_energy.cpp -o photon_energy` and `./photon_energy`. The test fails above a 7.5% difference.

[Realistic Image Synthesis Using Photon Mapping — Henrik Wann Jensen](https://lightfield.stanford.edu/papers/jensen_book/)  
[Progressive Photon Mapping — Hachisuka, Ogaki, and Jensen](https://graphics.ucsd.edu/~henrik/papers/progressive_photon_mapping/)
