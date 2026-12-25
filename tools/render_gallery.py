"""Reproduce the high-sample gallery images using the native renderer."""
import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from build import build
from viewer import ppm_to_png


def digest(path):
    """Hash of a file, to record exactly what was rendered."""
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest() if hasattr(hashlib, 'file_digest') else hashlib.sha256(stream.read()).hexdigest()


def render(scene, executable, args):
    """Render one scene and save its settings next to the image."""
    folder = ROOT / 'gallery' / scene.stem
    if args.hero:
        folder = folder / 'hero'
    folder.mkdir(parents=True, exist_ok=True)
    settings = {'mode': 'adaptive', 'width': args.width, 'height': args.height, 'spp': args.spp,
                'depth': args.depth, 'threads': args.threads, 'seed': args.seed, 'exposure': args.exposure,
                'allocation': 1, 'tile': 16, 'pilot': 6, 'candidates': 8, 'photons': 32000, 'photon-every': 12, 'radius': 0}
    # Reuse completed editions when inputs, renderer, settings and image bytes match.
    # This also permits an interrupted multi-scene run to resume.
    dependencies = {}
    for line in scene.read_text(encoding='utf-8').splitlines():
        fields = line.split('#', 1)[0].split()
        if len(fields) >= 3 and fields[0] in ('texture', 'obj'):
            dependencies[fields[2]] = digest(scene.parent / fields[2])
    inputs = {'scene_file_sha256': digest(scene), 'asset_sha256': dependencies,
              'renderer_binary_sha256': digest(executable), 'settings': settings}
    outputs = ('beauty.png', 'beauty_route.png', 'beauty.pfm')
    receipt = folder / 'beauty.json'
    if receipt.is_file() and not args.force:
        try:
            previous = json.loads(receipt.read_text(encoding='utf-8'))
        except (ValueError, OSError):
            previous = {}
        if (all(previous.get(k) == v for k,v in inputs.items())
                and all((folder/n).is_file() and digest(folder/n) == previous.get('output_sha256', {}).get(n) for n in outputs)):
            print(f'Using verified edition for {scene.stem}', flush=True)
            return
    options = ['--scene', scene.relative_to(ROOT).as_posix()]
    for key, value in settings.items():
        options.extend(['--'+key, str(value)])
    with tempfile.TemporaryDirectory(dir=folder) as temp:
        work = Path(temp)
        # Keep the executed bytes stable even if a separate process rebuilds the project.
        if sys.platform == 'win32':
            binary = executable
        else:
            binary = Path(shutil.copy2(executable, work / 'transport'))
        signature = digest(binary)
        opts = ['--out', str(work/'beauty'), *options]
        subprocess.run([str(binary), *opts], check=True, cwd=ROOT)
        for stem in ('beauty', 'beauty_route'):
            ppm_to_png(work/(stem+'.ppm'), work/(stem+'.png'))
        stats = json.loads((work/'beauty.json').read_text(encoding='utf-8'))
        stats.update(inputs)
        if hasattr(os, 'sched_getaffinity'):
            stats['cpu_affinity'] = sorted(os.sched_getaffinity(0))
        stats['output_sha256'] = {name: digest(work/name) for name in outputs}
        stats['scene'] = scene.relative_to(ROOT).as_posix()
        stats['renderer_command'] = [executable.relative_to(ROOT).as_posix(), '--out', (folder/'beauty').relative_to(ROOT).as_posix(), *options]
        stats['scene_file_sha256'] = digest(scene)
        stats['renderer_binary_sha256'] = signature
        stats['display'] = 'Native renderer ACES filmic fit followed by sRGB, no denoising or image retouching.'
        (work/'beauty.json').write_text(json.dumps(stats, separators=(',', ':'))+'\n', encoding='utf-8')
        for name in ('beauty.png', 'beauty_route.png', 'beauty.pfm', 'beauty.json'):
            (work/name).replace(folder/name)
    print(f'{scene.stem}: {stats.get("mean_spp", stats["spp"]):.1f} mean samples/pixel in {stats["seconds"]:.1f} seconds', flush=True)


def main():
    scenes = {p.stem:p for p in (ROOT/'scenes').glob('*.scene')}
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scenes', metavar='scene', nargs='*', help='scene stems; omit to render all scenes')
    parser.add_argument('--force', action='store_true', help='rerender even when a verified edition already exists')
    parser.add_argument('--hero', action='store_true', help='save a separate edition under gallery/SCENE/hero')
    parser.add_argument('--width',type=int,default=640)
    parser.add_argument('--height',type=int,default=400)
    parser.add_argument('--spp',type=int,default=192)
    parser.add_argument('--depth',type=int,default=7)
    parser.add_argument('--threads',type=int,default=4)
    parser.add_argument('--seed',type=int,default=803)
    parser.add_argument('--exposure',type=float,default=0)
    args = parser.parse_args()
    names = args.scenes or sorted(scenes)
    missing = [n for n in names if n not in scenes]
    if missing:
        parser.error('unknown scene: '+', '.join(missing)+'. Available: '+', '.join(sorted(scenes)))
    executable = build()
    for name in names:
        print(f'Rendering {name}', flush=True)
        render(scenes[name], executable, args)


if __name__ == '__main__':
    main()
