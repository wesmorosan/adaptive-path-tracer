"""Render higher-resolution, equal-time MIS/adaptive pairs for the image gallery.

Example: python tools/visual_comparison.py lens_atelier nvidia_arcade lantern_concourse
Defaults stop at the first finished pass reaching 12 seconds, including the pilot.
"""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from render_gallery import ROOT, build, digest, ppm_to_png

DEFAULT_SCENES = ("lens_atelier", "nvidia_arcade", "lantern_concourse")


def compare(scene, binary, dest, args):
    """Render one scene with both methods in the same time."""
    scene_path = ROOT / "scenes" / (scene + ".scene")
    if not scene_path.is_file():
        raise ValueError(f"No such scene: {scene}")
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest) as scratch:
        scratch = Path(scratch)
        executable = Path(shutil.copy2(binary, scratch / binary.name))
        renderer_hash = digest(executable)
        # Alternate order across scenes so MIS is not always first; run each pair
        # serially on the same cores. No data are published until both runs finish.
        modes = ("adaptive", "mis") if scene == "nvidia_arcade" else ("mis", "adaptive")
        files = []
        for mode in modes:
            stem = "comparison_" + mode
            prefix = scratch / stem
            options = {
                "mode": mode,
                "width": args.width,
                "height": args.height,
                "seconds": args.seconds,
                "spp": 2000000,
                "depth": 7,
                "threads": args.threads,
                "seed": args.seed,
                "exposure": 0,
                "tile": 16,
                "pilot": 6,
                "candidates": 8,
                "photons": 32000,
                "photon-every": 12,
                "radius": 0,
                "allocation": 1,
            }
            command = [
                str(executable),
                "--scene",
                str(scene_path),
                "--out",
                str(prefix),
            ]
            for key, value in options.items():
                command.extend(["--" + key, str(value)])
            subprocess.run(command, cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
            ppm_to_png(prefix.with_suffix(".ppm"), prefix.with_suffix(".png"))
            stats = json.loads(prefix.with_suffix(".json").read_text(encoding="utf-8"))
            stats.update(
                settings=options,
                scene=scene_path.relative_to(ROOT).as_posix(),
                renderer_binary_sha256=renderer_hash,
                scene_file_sha256=digest(scene_path),
                display="Native ACES filmic fit, then sRGB. No denoising or retouching.",
            )
            if stats["seconds"] < args.seconds:
                raise RuntimeError(f"{scene}/{mode} ended before the requested time")
            prefix.with_suffix(".json").write_text(
                json.dumps(stats, separators=(",", ":")) + "\n", encoding="utf-8"
            )
            files.extend(prefix.with_suffix(ext) for ext in (".pfm", ".png", ".json"))
            if mode == "adaptive":
                route = scratch / "comparison_route.png"
                ppm_to_png(scratch / (stem + "_route.ppm"), route)
                files.append(route)
            print(
                f"{scene} {mode}: {stats['seconds']:.3f} s, {stats['spp']} passes, "
                f"{stats['mean_spp']:.2f} mean samples/pixel",
                flush=True,
            )
        for file in files:
            file.replace(dest / file.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenes", nargs="*")
    parser.add_argument("--width", type=int, default=512)
    parser.add_argument("--height", type=int, default=320)
    parser.add_argument("--seconds", type=float, default=12.0)
    parser.add_argument("--threads", type=int, default=2)
    parser.add_argument("--seed", type=int, default=317)
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--gallery", type=Path, default=ROOT / "gallery")
    args = parser.parse_args()
    if args.seconds <= 0:
        parser.error("--seconds must be positive")
    binary = args.binary.resolve() if args.binary else build()
    for name in args.scenes or DEFAULT_SCENES:
        if Path(name).name != name:
            parser.error("pass a scene name without path components")
        compare(name, binary, args.gallery.resolve() / name, args)


if __name__ == "__main__":
    main()
