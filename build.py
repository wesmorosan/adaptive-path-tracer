"""Build the native renderer with a local C++17 compiler (Python standard library)."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / "build"
IS_WINDOWS = os.name == "nt"
def binary_name(system, machine):
    """Reserve the shipped executable names for the platform/ISA they were built for."""
    system, machine = system.lower(), machine.lower()
    if system in ("linux", "windows") and machine in ("x86_64", "amd64", "x64"):
        return "transport.exe" if system == "windows" else "transport"
    extension = ".exe" if system == "windows" else ""
    return f"transport-{system}-{machine}{extension}"


BINARY = BUILD / binary_name(platform.system(), platform.machine())


def runnable(path):
    """Some ZIP extractors drop the executable bit. Also detect incompatible local runtimes."""
    if not path.is_file():
        return False
    try:
        if not IS_WINDOWS and not os.access(path, os.X_OK):
            path.chmod(path.stat().st_mode | 0o100)
        probe = subprocess.run([str(path), "--help"], capture_output=True, timeout=5)
        return probe.returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def visual_studio_env():
    """Use the same variables a VS x64 Native Tools terminal would configure."""
    location = os.environ.get("ProgramFiles(x86)") or os.environ.get("ProgramFiles", "")
    vswhere = Path(location) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.is_file():
        return None
    components = [str(vswhere), "-latest", "-products", "*", "-requires",
                  "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"]
    install = subprocess.check_output(components, text=True, errors="replace").strip()
    if not install:
        return None
    setup = Path(install) / "Common7/Tools/VsDevCmd.bat"
    if not setup.is_file():
        return None
    # The helper is an ordinary cmd file so spaces in the installation path are preserved.
    with tempfile.TemporaryDirectory() as work:
        script = Path(work) / "compiler-env.cmd"
        script.write_text('@echo off\ncall "' + str(setup) + '" -no_logo -arch=x64 >nul\nif errorlevel 1 exit /b 1\nset\n', encoding="mbcs")
        output = subprocess.check_output(["cmd.exe", "/d", "/u", "/c", ".\\compiler-env.cmd"], cwd=work)
    env = os.environ.copy()
    for line in output.decode("utf-16le", errors="replace").splitlines():
        key, separator, value = line.partition("=")
        if key and separator:
            env[key.upper()] = value
    return env


def compiler_and_env():
    """Find a C++17 compiler and the environment it needs."""
    env = os.environ.copy()
    compiler = os.environ.get("CXX")
    if not compiler and IS_WINDOWS:
        compiler = shutil.which("cl")
        if not compiler:
            vs_env = visual_studio_env()
            if vs_env:
                env = vs_env
                compiler = shutil.which("cl", path=env.get("PATH"))
    compiler = compiler or shutil.which("g++") or shutil.which("clang++")
    if not compiler:
        raise RuntimeError("A C++17 compiler is required. On Windows install Visual Studio Build Tools with Desktop development with C++. On macOS install Xcode Command Line Tools. On Linux install g++.")
    return compiler, env


def compile_program(source, target, toolchain=None):
    """Compile one C++17 translation unit. Keep temporary object files beside its target."""
    compiler, env = toolchain or compiler_and_env()
    target = Path(target).resolve()
    src = str(Path(source).resolve())
    if Path(compiler).stem.lower() in {"cl", "clang-cl"}:
        cmd = [compiler, "/nologo", "/std:c++17", "/EHsc", "/O2", "/DNDEBUG", "/utf-8", "/MT", src, "/Fe:" + str(target)]
    else:
        cmd = [compiler, "-std=c++17", "-O3", "-DNDEBUG", "-pthread", src, "-o", str(target)]
        if IS_WINDOWS:
            cmd.append("-static")
    print(f"Compiling {Path(source).name} for {platform.system()} with {Path(compiler).name} ...", flush=True)
    subprocess.run(cmd, check=True, env=env, cwd=target.parent)


def build(force=False):
    """Compile the renderer when its sources have changed and return its path."""
    BUILD.mkdir(exist_ok=True)
    sources = [ROOT / "src/main.cpp", *(ROOT / "src").glob("*.hpp"), *(ROOT / "src").glob("*.h")]
    existing = not force and runnable(BINARY)
    if existing and all(BINARY.stat().st_mtime >= p.stat().st_mtime for p in sources):
        return BINARY
    try:
        toolchain = compiler_and_env()
    except RuntimeError:
        # A supplied binary remains usable when zip timestamps differ and no compiler is installed.
        if existing:
            return BINARY
        raise
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        target = Path(directory) / BINARY.name
        compile_program(sources[0], target, toolchain)
        target.replace(BINARY)
    return BINARY


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--force", action="store_true", help="Recompile even if the native binary is up to date")
    try:
        print(build(parser.parse_args().force))
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        print(str(exc), file=sys.stderr)
        raise SystemExit(1)
