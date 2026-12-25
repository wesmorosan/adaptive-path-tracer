"""Compile in a temporary directory, then run TransportLab's analytical and CLI regressions."""
from __future__ import annotations

import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from build import IS_WINDOWS, compile_program, compiler_and_env


def run(program, *args, want_success=True):
    """Run a program and check whether it succeeds or fails as expected."""
    cmd = [str(program), *map(str, args)]
    result = subprocess.run(cmd, cwd=ROOT, text=True, capture_output=True)
    if (result.returncode == 0) != want_success:
        raise RuntimeError(f"Unexpected exit code {result.returncode} for {cmd}\n{result.stdout}{result.stderr}")
    return result


def verify_pfm(path, width, height):
    """Check the size of a film and that all its values are finite."""
    with path.open("rb") as f:
        assert f.readline().strip() == b"PF"
        assert f.readline().split() == [str(width).encode(), str(height).encode()]
        scale = float(f.readline())
        assert abs(scale) == 1
        data = struct.unpack(("<" if scale < 0 else ">") + f"{3*width*height}f", f.read())
    if min(data) < 0 or not all(math.isfinite(x) for x in data) or max(data) <= 0:
        raise ValueError(f"{path.name} contains invalid radiance or is all black")


def cli_tests(exe, scratch):
    """Test the command line, including inputs that have to be rejected."""
    # These separate renders exercise both the adaptive pilot+photon path and
    # a forced spatial pass even when the pilot chooses the simpler direct arm.
    base = ["--scene", ROOT/"tests/fixtures/virtual_light.scene", "--width", 25, "--height", 19,
            "--tile", 8, "--spp", 4, "--depth", 4, "--seed", 2026, "--pilot", 3,
            "--candidates", 4, "--photons", 1500, "--photon-every", 2, "--radius", .2]
    for mode in ("adaptive", "spatial"):
        prefixes = [scratch / f"{mode}-{t}" for t in (1, 3)]
        for t, prefix in zip((1, 3), prefixes):
            run(exe, *base, "--mode", mode, "--threads", t, "--out", prefix)
            verify_pfm(prefix.with_suffix(".pfm"), 25, 19)
        for suffix in (".pfm", ".ppm", "_route.ppm"):
            if Path(str(prefixes[0])+suffix).read_bytes() != Path(str(prefixes[1])+suffix).read_bytes():
                raise RuntimeError(f"{mode} changed {suffix} when thread count changed")
        meta = [json.loads(p.with_suffix(".json").read_text()) for p in prefixes]
        for m in meta:
            assert m["spp"] == 4 and len(m["routes"]) == 12 and len(m["pilot_scores"]) == 12
            if mode == "adaptive":
                assert m["pilot_rays"] > 0 and m["photon_emissions"] == 3000
            else:
                assert set(m["routes"]) == {"spatial"} and m["merges"] > 0
            for key in ("seconds", "threads", "setup_and_pilot_seconds", "photon_build_seconds"):
                m.pop(key)
        if meta[0] != meta[1]:
            raise RuntimeError(f"{mode} counters changed with thread count")
        print(f"PASS {mode}: identical 1- and 3-thread film, display, route and work counts")
    if list(scratch.glob("*_preview_*.ppm")):
        raise RuntimeError("Progress images must be opt-in on the CLI")
    snap = scratch/"progress"
    p = run(exe, *base, "--mode", "adaptive", "--threads", 1, "--out", snap, "--preview", 1)
    if "PREVIEW 1" not in p.stdout or not (scratch/"progress_preview_1.ppm").is_file():
        raise RuntimeError("Missing complete first-pass snapshot")
    for suffix in (".pfm", ".ppm", "_route.ppm"):
        if (scratch/("adaptive-1"+suffix)).read_bytes() != Path(str(snap)+suffix).read_bytes():
            raise RuntimeError("Progress snapshots altered the final render")
    print("PASS opt-in progressive snapshot and invariant final output")
    for args in (["--unknown", "a"], ["--width", "0"], ["--height", "nan"],
                 ["--mode", "invalid"], ["--scene"], ["--scene", scratch/"missing.scene"]):
        err = run(exe, *args, want_success=False)
        if not err.stderr.strip():
            raise RuntimeError(f"Missing diagnostic for invalid arguments {args}")
    print("PASS invalid CLI arguments and scene file diagnostics")


def main():
    if not __debug__:
        raise RuntimeError("Run the tests without Python's -O flag.")
    toolchain = compiler_and_env()
    with tempfile.TemporaryDirectory(prefix="transport-lab-test-") as tmp:
        scratch = Path(tmp)
        ext = ".exe" if IS_WINDOWS else ""
        for name, args in (
            ("geometry", [ROOT/"tests/fixtures/geometry.scene"]),
            ("direct_estimators", [ROOT/"tests/scenes/direct_sphere.scene"]),
            ("photon_energy", [ROOT/"tests/fixtures"]),
        ):
            target = scratch/(name+ext)
            compile_program(ROOT/"tests"/(name+".cpp"), target, toolchain)
            result = run(target, *args)
            print(result.stdout.strip(), flush=True)
        exe = scratch/("transport"+ext)
        compile_program(ROOT/"src/main.cpp", exe, toolchain)
        cli_tests(exe, scratch)
    print("All renderer tests passed.")


if __name__ == "__main__":
    main()
