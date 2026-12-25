"""Rebuild the two bundled NVIDIA RTXDI scene conversions. See docs/RTXDI-scenes.md.

Uses Python 3, NumPy and Pillow. Offline runtime rendering needs none of these modules.
"""

from pathlib import Path
import argparse
import hashlib
import json
import math
import urllib.request

import numpy as np
from PIL import Image

REVISION = "1da7b749ef0e3fb606ab46dde8e5bfbacd078a02"
REPO = "NVIDIA-RTX/RTXDI-Assets"
SCENES = Path(__file__).resolve().parents[1] / "scenes"
ASSET = SCENES / "assets" / "rtxdi"


def acquire(cache, relative):
    """Verify Git LFS content against its upstream pointer, even for cached files."""
    url = f"https://raw.githubusercontent.com/{REPO}/{REVISION}/{relative}"
    target = cache / relative
    pointer = target.with_suffix(target.suffix + ".pointer")
    target.parent.mkdir(parents=True, exist_ok=True)
    if not pointer.exists():
        pointer.write_bytes(urllib.request.urlopen(url, timeout=60).read())
    lines = pointer.read_text().splitlines()
    digest = next(
        line.split(":", 1)[1] for line in lines if line.startswith("oid sha256:")
    )
    size = int(next(line.split()[1] for line in lines if line.startswith("size ")))
    if not target.exists():
        media = (
            f"https://media.githubusercontent.com/media/{REPO}/{REVISION}/{relative}"
        )
        data = urllib.request.urlopen(media, timeout=120).read()
        if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"Corrupt download: {relative}")
        target.write_bytes(data)
    if (
        target.stat().st_size != size
        or hashlib.sha256(target.read_bytes()).hexdigest() != digest
    ):
        raise ValueError(f"Cached file differs from its upstream pointer: {relative}")
    return target


def number_string(values):
    """Format numbers compactly for text files."""
    return " ".join(f"{v:.9g}" if abs(v) > 1e-10 else "0" for v in values)


class Model:
    """Minimal glTF reader for the two scenes."""
    def __init__(self, cache, name):
        self.g = json.loads(acquire(cache, f"{name}/{name}.gltf").read_bytes())
        self.data = acquire(cache, f"{name}/{name}.bin").read_bytes()

    def array(self, index):
        a = self.g["accessors"][index]
        v = self.g["bufferViews"][a["bufferView"]]
        dtype = np.dtype(
            {5121: "u1", 5123: "<u2", 5125: "<u4", 5126: "<f4"}[a["componentType"]]
        )
        n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        return np.ndarray(
            (a["count"], n),
            dtype,
            self.data,
            offset=v.get("byteOffset", 0) + a.get("byteOffset", 0),
            strides=(v.get("byteStride", n * dtype.itemsize), dtype.itemsize),
        )

    def primitives(self):
        def visit(i, inherited):
            node = self.g["nodes"][i]
            x, y, z, w = node.get("rotation", [0, 0, 0, 1])
            q = np.array([x, y, z])
            skew = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
            rotation = np.eye(3) + 2 * (w * skew + skew @ skew) / (q @ q + w * w)
            transform = np.eye(4)
            transform[:3, :3] = rotation @ np.diag(node.get("scale", [1, 1, 1]))
            transform[:3, 3] = node.get("translation", [0, 0, 0])
            transform = inherited @ transform
            if "mesh" in node:
                for prim in self.g["meshes"][node["mesh"]]["primitives"]:
                    attr = prim["attributes"]
                    p = (
                        self.array(attr["POSITION"]) @ transform[:3, :3].T
                        + transform[:3, 3]
                    )
                    n = self.array(attr["NORMAL"]) @ np.linalg.inv(transform[:3, :3])
                    n /= np.linalg.norm(n, axis=1)[:, None]
                    uv = self.array(attr["TEXCOORD_0"])
                    faces = self.array(prim["indices"]).reshape(-1, 3)
                    yield (
                        node["name"],
                        self.g["materials"][prim["material"]],
                        p,
                        n,
                        uv,
                        faces,
                    )
            for child in node.get("children", []):
                yield from visit(child, transform)

        for root in self.g["scenes"][self.g.get("scene", 0)]["nodes"]:
            yield from visit(root, np.eye(4))


def cornell(model):
    """Convert the Cornell box."""
    header = [
        "# NVIDIA RTXDI CornellBox. See docs/RTXDI-scenes.md.",
        "camera 0 5 -15 0 5 0 53",
        "sky 0 0 0",
    ]
    for mat in model.g["materials"]:
        if "emissiveFactor" in mat:
            kind, color = "emit", mat["emissiveFactor"]
        else:
            kind, color = "diffuse", mat["pbrMetallicRoughness"]["baseColorFactor"][:3]
        header.append(f"mat {mat['name']} {kind} {number_string(color)}")
    for name, mat, p, _, _, faces in model.primitives():
        header.append("# " + name)
        for f in faces:
            header.append(f"tri {mat['name']} {number_string(p[f].ravel())}")
    (SCENES / "nvidia_cornell.scene").write_text("\n".join(header) + "\n")


def texture_file(cache, name, size):
    """Convert a texture to PPM."""
    input_path = acquire(cache, "Arcade/" + name + "_BaseColor.png")
    destination = ASSET / (name.lower() + ".ppm")
    with Image.open(input_path) as source:
        source.convert("RGB").resize((size, size), Image.Resampling.LANCZOS).save(
            destination
        )
    return "assets/rtxdi/" + destination.name


class CabinetEmission:
    """Approximate the cabinet light atlas with constant-radiance triangles.

    This step preserves finite-area light sampling, including for direct and
    photon paths. All three estimators use the same converted emitting surface.
    Material tiles are averaged in linear radiance, not in sRGB.
    """

    def __init__(self, path):
        data = np.asarray(
            Image.open(path).convert("RGB").resize((256, 256), Image.Resampling.BOX)
        )
        val = np.arange(256) / 255.0
        self.linear = np.where(
            val <= 0.04045, val / 12.92, ((val + 0.055) / 1.055) ** 2.4
        )
        self.atlas = self.linear[data]
        self.mask = self.atlas.max(axis=2)
        self.colors = {}

    def subdivide(self, vertices, level=0):
        # Each vertex stores a position, normal, and the original glTF UV pair.
        coords = vertices[:, 6:] * 256
        lo = np.clip(np.floor(coords.min(axis=0)).astype(int), 0, 255)
        hi = np.clip(np.floor(coords.max(axis=0)).astype(int) + 1, 1, 256)
        occupied = self.mask[lo[1] : hi[1], lo[0] : hi[0]]
        if occupied.size == 0 or occupied.max() < 0.003:
            yield "Cabinet", vertices
            return
        if max(hi - lo) > 4 and level < 6:
            a, b, c = vertices
            ab, bc, ca = (a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5
            for child in ((a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)):
                yield from self.subdivide(np.array(child), level + 1)
            return
        sites = ((coords.sum(axis=0) + coords) / 4.0).astype(int).clip(0, 255)
        rgb = self.atlas[sites[:, 1], sites[:, 0]].mean(axis=0)
        if max(rgb) < 0.003:
            yield "Cabinet", vertices
            return
        # 32 levels in perceptual coordinates, with the stored value in linear RGB.
        code = tuple(np.clip(np.round(np.sqrt(rgb) * 31), 0, 31).astype(int))
        name = "Screen_" + "_".join(map(str, code))
        self.colors[name] = (np.array(code) / 31.0) ** 2
        yield name, vertices


def write_obj(model, emission):
    """Write the geometry as an OBJ file."""
    destination = ASSET / "arcade.obj"
    with destination.open("w", newline="\n") as obj:
        obj.write("# Converted from NVIDIA RTXDI Arcade. See docs/RTXDI-scenes.md.\n")
        index = 0
        for name, material, points, normals, uv, faces in model.primitives():
            mat = material["name"]
            obj.write(f"o {name}_{mat}\n")
            vertices = np.column_stack((points, normals, uv))
            # Keep source topology for all uncut faces, and deduplicate only
            # within the source primitive (hard edges/UV seam records persist).
            indices, batch = {}, {}
            for face in faces:
                v = vertices[face]
                chunks = emission.subdivide(v) if mat == "Cabinet" else [(mat, v)]
                for which, tri in chunks:
                    dst = []
                    for vert in tri:
                        key = vert.tobytes()
                        if key not in indices:
                            index += 1
                            indices[key] = index
                            obj.write(f"v {number_string(vert[:3])}\n")
                            obj.write(f"vt {number_string((vert[6], 1 - vert[7]))}\n")
                            obj.write(
                                f"vn {number_string(vert[3:6] / np.linalg.norm(vert[3:6]))}\n"
                            )
                        dst.append(indices[key])
                    batch.setdefault(which, []).append(dst)
            for which, triangles in batch.items():
                obj.write(f"usemtl {which}\n")
                for f in triangles:
                    obj.write("f " + " ".join(f"{v}/{v}/{v}" for v in f) + "\n")


def arcade(model, cache):
    """Convert the arcade."""
    emission = CabinetEmission(acquire(cache, "Arcade/Cabinet_Emissive.png"))
    write_obj(model, emission)
    common = [
        "# NVIDIA RTXDI Arcade. See docs/RTXDI-scenes.md.",
        "camera -1.658 1.577 1.69 -0.964479 1.26719 1.03958 60",
        "sky 0 0 0",
    ]
    for mat in model.g["materials"]:
        name = mat["name"]
        texture = texture_file(cache, name, 768 if name == "Cabinet" else 512)
        common.append(
            f"mat {name} diffuse {number_string(mat['pbrMetallicRoughness']['baseColorFactor'][:3])}"
        )
        common.append(f"texture {name} {texture}")
    for name, color in sorted(emission.colors.items()):
        common.append(f"mat {name} emit {number_string(color)}")
    common.append("obj Cabinet assets/rtxdi/arcade.obj")
    (SCENES / "nvidia_arcade_cabinet.scene").write_text("\n".join(common) + "\n")
    # Deliberately independent of the sampler. These fixed 36 sources expose
    # surfaces to different source distributions around the cabinet and chairs.
    rig = ["# Experimental 6 by 6 ceiling rig added to the converted asset."]
    for row in range(6):
        for col in range(6):
            x, z = -2.35 + col * 0.545, -0.85 + row * 0.54
            side = col / 5
            rgb = np.array([14 + 12 * side, 16.0, 28 - 15 * side])
            rgb *= 0.85 + 0.25 * math.cos(0.8 * col - 0.67 * row)
            name = f"Ceiling_{row}_{col}"
            rig.append(f"mat {name} emit {number_string(rgb)}")
            rig.append(f"quad {name} {x:.4f} 2.48 {z:.4f} .245 0 0 0 0 .120")
    (SCENES / "nvidia_arcade.scene").write_text("\n".join(common + rig) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, default=Path("rtxdi-cache"))
    args = parser.parse_args()
    ASSET.mkdir(parents=True, exist_ok=True)
    cornell(Model(args.cache, "CornellBox"))
    arcade(Model(args.cache, "Arcade"), args.cache)


if __name__ == "__main__":
    main()
