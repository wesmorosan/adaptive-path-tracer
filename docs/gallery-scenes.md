# Scenes and camera framing

The three original fixtures use a 16:10 camera. Both sides of every comparison use the same camera, geometry, material parameters and emitted radiance. Each luminous rectangular panel becomes two emissive triangles in the renderer. The scene generator is `tools/make_scenes.py`. Editing the generated `.scene` files is sufficient to try a different camera, material or light arrangement.

| Scene | Geometry and lighting | What to examine |
| --- | --- | --- |
| Lens atelier | A polished glass sphere on a matte circular plinth, GGX brass hoop, clay, fluted plaster, one compact key and one broad fill. Two physical panels. | The camera can see a bright part of the floor in the glass shadow. Sharp refraction creates paths that a camera ray from the diffuse floor must discover through two dielectric interfaces. Direct illumination remains useful on the surrounding plinth. |
| Lantern concourse | Eight elliptical vaults, 64 overhead slats, 32 wall sconces, stone paving and staggered benches. The 96 panels use four emission colors. | Individual fixtures serve different sections of the corridor. Near the benches, geometry blocks some plausible light directions. The scene has no ideal specular material, so photon emission can be skipped entirely. |
| Prism court | A smooth glass sphere and a triangular glass prism on a limestone display, a separate brass hoop and pewter sphere, a wall of 45 luminous cells, a compact key and a broad fill. 47 physical panels. | Look directly below the large glass sphere for focused illumination, at the central prism for refraction through planar faces, and at the right half for the bright wall reflected on metal. The thin fins between cells cause spatially varying occlusion. |

## Receiver regions

The following regions were selected from the camera, glass-sphere geometry and key-light position before the timing and error runs. They contain the projected footprint of light that enters the sphere, exits it and hits the matte display. Coordinates use fractions of the viewport, with the origin at top left. The region also includes surrounding pixels and is separate from the renderer's actual photon-confidence mask.

| Scene | Left | Top | Right | Bottom |
| --- | ---: | ---: | ---: | ---: |
| Lens atelier | 0.480 | 0.700 | 0.580 | 0.800 |
| Prism court | 0.335 | 0.600 | 0.405 | 0.645 |

The native render records each emitter, path ray, shadow ray, photon batch and receiver activation in its JSON output. The gallery PNG uses the renderer's standard tone map. Its corresponding PFM stores unclamped linear radiance.

## Reproduce the display renders

From the project directory, these commands rebuild the six raw gallery editions and the larger Lens cover. The benchmark uses its own seeds, resolution and time budget. These longer gallery renders are for visual inspection. Each edition includes a linear PFM, the native tone-mapped PNG, a routing PNG and a JSON receipt. The receipt includes measured sample counts, elapsed time and the native command. The sample target is an image-wide average because the adaptive policy distributes different numbers of paths to different pixels.

```sh
python tools/render_gallery.py --width 640 --height 400 --spp 160 --threads 4 lens_atelier lantern_concourse prism_court nvidia_arcade
python tools/render_gallery.py --width 480 --height 300 --spp 96 --threads 4 nvidia_cornell nvidia_arcade_cabinet
python tools/render_gallery.py --hero --width 1280 --height 800 --spp 144 --threads 5 lens_atelier
```
