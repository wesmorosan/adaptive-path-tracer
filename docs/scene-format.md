# TransportLab scene format

A scene is a UTF-8 text file. Coordinates are right-handed, colors are **linear RGB**, distances use any consistent unit, and emission is RGB radiance. Each statement occupies one line. A hash starts a comment. Define a material before referencing it. Quote paths that contain spaces. Relative OBJ and texture paths resolve against the scene file’s directory.

| Statement | Meaning |
| --- | --- |
| `camera ex ey ez tx ty tz vfov` | Perspective camera at E aimed at T, with vertical field of view in degrees. Default eye is (0,1,5), target (0,1,0), and vertical FOV 40°. |
| `up x y z` | Camera up reference vector, default +Y. |
| `sky R G B` | Constant radiance on escape, default black. |
| `mat NAME diffuse R G B` | Lambertian RGB reflectance in [0,1]. |
| `mat NAME mirror R G B` | Perfect specular reflection about the geometric normal with per-channel reflectance. |
| `mat NAME glass R G B IOR` | Smooth dielectric. IOR exceeds 1, reflection uses exact dielectric Fresnel, RGB tints each transmission. Assumes exterior air and closed, consistently wound boundaries. |
| `mat NAME metal R G B roughness` | Isotropic microfacet reflection, RGB normal-incidence reflectance, roughness in (0,1]. Uses GGX with visible-normal sampling, Schlick Fresnel, separable Smith masking and shadowing. |
| `mat NAME emit R G B` | One-sided diffuse area light. RGB radiance can exceed 1. |
| `checker NAME R G B frequency` | Alternating second diffuse color, world X/Z plane, frequency in checks per scene unit. |
| `texture NAME path.ppm` | Multiply diffuse color or metal reflectance by a binary P6 RGB map. Source image is sRGB, decoded to linear before bilinear sampling with repeat addressing. Declare before geometry. |
| `sphere NAME cx cy cz radius` | Analytic sphere. Positive radius. |
| `tri NAME ax ay az bx by bz cx cy cz` | Absolute A, B and C positions. Counterclockwise winding defines the front. |
| `quad NAME ax ay az ux uy uz vx vy vz` | Corner A and two **edge vectors** U and V. Front normal is U × V. Split into two area-sampled triangles. |
| `box NAME xmin ymin zmin xmax ymax zmax` | Closed axis-aligned box with outward-facing faces. |
| `obj NAME path.obj [scale tx ty tz]` | Wavefront geometry. Optional positive uniform scale followed by translation. Named OBJ materials match scene materials by `usemtl`; otherwise the named fallback material applies. |

The OBJ reader supports positions, smooth normals, UVs and negative indices. Non-delta lobes use interpolated normals. Perfect mirrors and dielectrics use the geometric interface normal so that camera and photon transport agree on each specular event. It triangulates polygons as a fan, so triangulate concave faces before export. OBJ texture V=0 is the bottom edge. Analytic spheres use longitude/latitude UVs. Quads map both edges to [0,1]. For textured triangles with authored coordinates, use an OBJ. External MTL files, normal maps, alpha masking, glass absorption by thickness, nested dielectric media and spectral dispersion are outside the format.

## Example

A ceiling light must face its receiver. These two light edges point toward +X and +Z, so their cross product points down.

```text
camera 2 2 5 0 0.8 0 40
sky 0.015 0.02 0.03
mat ground diffuse 0.7 0.67 0.54
mat lens glass 1 1 1 1.5
mat lamp emit 14 12 9
quad ground -4 0 4 8 0 0 0 0 -8
sphere lens 0 0.75 0 0.75
quad lamp -0.5 3 -0.5 1 0 0 0 0 1
```

## Traversal and scattering

A binned surface-area heuristic builds a BVH over spheres and triangle bounds. Traversal orders children by closest box entry, bounds finite shadow segments, and returns both the oriented shading normal and outward geometric normal. Light selection uses a discrete CDF with mass proportional to primitive area times emitted luminance. Conditional samples are uniform over primitive area. Camera and photon transport share Fresnel decisions; only camera transmission receives the squared incident/transmitted IOR factor.

The isotropic GGX visible-normal sampler uses the construction described by Eric Heitz in *Sampling the GGX Distribution of Visible Normals* (JCGT, 2018). https://jcgt.org/published/0007/04/01/
