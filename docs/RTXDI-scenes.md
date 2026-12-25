# NVIDIA RTXDI scene provenance

The project includes two genuine assets distributed with the NVIDIA RTXDI SDK. The baseline, adaptive renderer, and independent reference receive identical geometry, materials, lights, and cameras within each scene. NVIDIA's SDK renderer was not used for these images.

| Scene | Geometry and lighting |
| --- | --- |
| `nvidia_cornell.scene` | The upstream CornellBox meshes, with both transformed boxes, five room faces and one ceiling emitter. The 36 source triangles include two emitter triangles. The glTF emission color is `(17, 12, 4)` in linear RGB. The four material colors, room coordinates and transforms come from the upstream file. The view uses the sample's camera position and direction with a project-selected 53° vertical field of view. |
| `nvidia_arcade_cabinet.scene` | All 7,798 source triangles from Arcade, covering the enclosure, two chairs, poster and cabinet. The cabinet's original emissive texture is the only light source. Conversion subdivides surfaces while retaining their shape, for 9,838 triangles including 2,022 emitting patches. This capture represents a dim room after its ceiling lights are switched off. |
| `nvidia_arcade.scene` | The same converted Arcade geometry and materials, with 36 added ceiling panels arranged in a 6 × 6 grid. Each fixture consists of two triangles, yielding 9,910 primitives and 2,094 emitting triangles in total. The panels vary mildly in color and brightness and were authored for this experiment. Most of the emissive triangles belong to the game cabinet. |

## What the original arcade lighting reaches

The original cabinet lights the room weakly. At benchmark exposure, the screen and marquee are the most visible features. Increasing exposure by nine stops (a factor of 512 in linear radiance before tone mapping) reveals red light reaching the tiles, wall, chairs and poster. Both views below use the very same 768-spp reference image. All numerical scores use the benchmark exposure or raw linear radiance as labeled.

| Benchmark exposure | +9 EV lighting diagnostic |
|---|---|
| ![Cabinet-lit room, exposure zero](../gallery/nvidia_arcade_cabinet/reference.png) | ![Cabinet illumination on tiles, chairs and walls after increasing exposure](arcade-cabinet-plus9ev.png) |

## Attribution and license

The source is `NVIDIA-RTX/RTXDI-Assets`, commit `1da7b749ef0e3fb606ab46dde8e5bfbacd078a02`, directories `CornellBox` and `Arcade`. The repository supplies its MIT license with copyright © 2023 NVIDIA GameWorks. The two asset directories at the pinned revision contain the source meshes, image files and no separate license files. The full upstream notice ships in `scenes/assets/rtxdi/LICENSE.txt`. [Source repository at the pinned revision](https://github.com/NVIDIA-RTX/RTXDI-Assets/tree/1da7b749ef0e3fb606ab46dde8e5bfbacd078a02) · [License](https://github.com/NVIDIA-RTX/RTXDI-Assets/blob/1da7b749ef0e3fb606ab46dde8e5bfbacd078a02/LICENSE)

The orientation of each camera comes from the NVIDIA RTXDI sample. The Arcade view also uses the Minimal Sample's 60° vertical field of view. [Camera settings in the Full Sample](https://github.com/NVIDIA-RTX/RTXDI/blob/fdbd9b36dc55827b67a03f926e78cfad9b1c1c57/Samples/FullSample/Source/App/SceneRenderer.cpp) · [Minimal Sample](https://github.com/NVIDIA-RTX/RTXDI/blob/fdbd9b36dc55827b67a03f926e78cfad9b1c1c57/Samples/MinimalSample/Source/main.cpp)

## Material conversion

The Arcade conversion preserves positions, source vertex normals and UV seams. Its six base-color textures are downsampled to 512 × 512 texels, with 768 × 768 for the cabinet. The renderer decodes sRGB to linear light before bilinear filtering. Its diffuse BSDF uses the base-color map and glTF factor. Upstream normal and metallic-roughness textures are omitted. These differences affect close-up highlights and fine surface detail.

To emit photons and sample the same cabinet surface in every integrator, the converter subdivides triangles overlapping the emissive texture and assigns small patches their footprint's estimated linear RGB emission. It averages three interior samples per final patch, quantizes color to 32 perceptual levels per channel, and treats sufficiently dark patches as reflective cabinet material. The result approximates the bright marquee and screen. The physical outline of the cabinet remains the source mesh. Camera-visible light and all sampled illumination use the same emitting triangles. Ceiling panels exist only in the explicitly relit variant.

## Rebuild the conversion

The distributed scenes run offline. To regenerate their files, install NumPy and Pillow, then run `python tools/convert_rtxdi.py --cache rtxdi-cache` from the project directory. The script downloads the named source assets at the pinned commit, verifies each against its upstream Git LFS digest and length, and regenerates the scene files, mesh and textures. The cache houses the original glTF, buffers and source PNGs.

The larger ORCA Amazon Lumberyard Bistro is another published NVIDIA test scene. It was reviewed as a candidate. Its full meshes, environment, material maps and SDK performance are outside the comparisons in this package. [NVIDIA ORCA](https://developer.nvidia.com/orca/) · [Amazon Lumberyard Bistro](https://developer.nvidia.com/orca/amazon-lumberyard-bistro)
