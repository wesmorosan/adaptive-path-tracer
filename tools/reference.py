"""Render independent high-sample MIS reference halves and quantify residual noise."""
import argparse
from array import array
import json
from math import ceil, floor, sqrt
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from build import build


def load_pfm(path):
    """Read a color PFM image."""
    with path.open('rb') as f:
        if f.readline().strip() != b'PF':
            raise ValueError(f'Expected RGB PFM: {path}')
        width, height = map(int, f.readline().split())
        scale = float(f.readline())
        if abs(scale) != 1:
            raise ValueError(f'Unexpected scale {scale} in {path}')
        pixels = array('f')
        pixels.frombytes(f.read())
        if len(pixels) != 3 * width * height:
            raise ValueError(f'Incomplete data in {path}')
        if (scale < 0) != (sys.byteorder == 'little'):
            pixels.byteswap()
    return width, height, pixels


def display(x):
    """Convert a linear value to a display value."""
    x = max(0.0, x)
    t = min(1.0, x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14))
    return 12.92 * t if t <= 0.0031308 else 1.055 * t ** (1 / 2.4) - 0.055


def save_preview(width,height,pixels,destination):
    """Write an image for viewing."""
    from viewer import ppm_to_png
    with tempfile.TemporaryDirectory() as work:
        ppm=Path(work)/'preview.ppm'
        with ppm.open('wb') as f:
            f.write(f'P6\n{width} {height}\n255\n'.encode('ascii'))
            for y in range(height-1,-1,-1):
                start=3*y*width
                f.write(bytes(int(display(v)*255+.5) for v in pixels[start:start+3*width]))
        ppm_to_png(ppm,destination)


REGIONS = {'lens_atelier':(.48,.70,.58,.80), 'prism_court':(.335,.60,.405,.645)}


def region_bounds(scene,width,height):
    """Pixel bounds of the caustic regions of a scene."""
    x0,y0,x1,y1=REGIONS[scene]
    return floor(x0*width),floor(y0*height),ceil(x1*width),ceil(y1*height)


def combine(folder, width, height, spp, args):
    """Average the two halves and estimate the noise that is left."""
    wa, ha, a = load_pfm(folder / 'a.pfm')
    wb, hb, b = load_pfm(folder / 'b.pfm')
    if (wa,ha) != (wb,hb) or (wa,ha) != (width,height):
        raise ValueError('PFM dimension mismatch')
    mean = array('f', ((i + j) / 2 for i, j in zip(a,b)))
    # The mean of equal-sized iid estimates has one quarter of their squared
    # difference in expectation. This estimates variance, not systematic bias.
    split = sqrt(sum((i-j)**2 for i,j in zip(a,b)) / len(a))
    display_split = sqrt(sum((display(i)-display(j))**2 for i,j in zip(a,b))/len(a))
    signal = sqrt(sum(i*i for i in mean)/len(a))
    metrics = {
        'scene': folder.name, 'width': width, 'height': height, 'depth': args.depth,
        'estimator': 'power-sampled light + BSDF MIS', 'half_spp': spp,
        'combined_spp': 2*spp, 'seed_a': args.seed_a, 'seed_b': args.seed_b,
        'linear_rgb_split_rmse': split, 'linear_rgb_reference_noise_estimate': split / 2,
        'rms_linear_rgb_reference': signal,
        'linear_noise_fraction_of_rms_signal': (split / (2*signal) if signal else None),
        'display_rgb_split_rmse': display_split, 'display_rgb_reference_noise_approx': display_split/2,
    }
    if folder.name in REGIONS:
        left,top,right,bottom = region_bounds(folder.name,width,height)
        subset = [3*((height-1-y)*width+x)+c for y in range(top,bottom)
                  for x in range(left,right) for c in range(3)]
        crop_linear = sqrt(sum((a[i]-b[i])**2 for i in subset) / len(subset))
        crop_display = sqrt(sum((display(a[i])-display(b[i]))**2 for i in subset) / len(subset))
        metrics.update({'roi_top_left_inclusive_bottom_right_exclusive':[left,top,right,bottom],
                        'roi_linear_split_rmse':crop_linear, 'roi_linear_reference_noise_estimate':crop_linear/2,
                        'roi_display_split_rmse':crop_display,'roi_display_reference_noise_approx':crop_display/2})
    for tag in ('a','b'):
        meta = json.loads((folder / f'{tag}.json').read_text())
        if (meta['mode'], meta['spp'], meta['depth'], meta['seed']) != ('mis', spp, args.depth, args.seed_a if tag=='a' else args.seed_b):
            raise ValueError(f'The {tag} half has incompatible settings')
        metrics[f'seconds_{tag}'] = meta['seconds']
    with (folder / 'reference.pfm').open('wb') as f:
        scale = -1 if sys.byteorder == 'little' else 1
        f.write(f'PF\n{width} {height}\n{scale}.0\n'.encode('ascii'))
        mean.tofile(f)
    save_preview(width,height,mean,folder/'reference.png')
    (folder / 'reference.json').write_text(json.dumps(metrics,indent=2)+'\n')
    return metrics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scene', action='append', metavar='NAME', help='Scene stem or file path; repeatable. Default: every supplied scene.')
    parser.add_argument('--binary',type=Path, help='Use a precompiled renderer; by default call build.py.')
    parser.add_argument('--combine-only', action='store_true', help='Recompute noise diagnostics using existing matching halves in the output directory.')
    parser.add_argument('--out',type=Path,default=ROOT / 'outputs' / 'references')
    parser.add_argument('--width',type=int,default=160)
    parser.add_argument('--height',type=int,default=100)
    parser.add_argument('--depth',type=int,default=7)
    parser.add_argument('--half-spp',type=int,default=384,help='Samples per pixel in EACH independent half.')
    parser.add_argument('--caustic-half-spp',type=int,default=1024,help='Samples in each half when the scene declares a mirror or glass material.')
    parser.add_argument('--threads',type=int,default=4)
    parser.add_argument('--seed-a',type=int,default=8407)
    parser.add_argument('--seed-b',type=int,default=9719)
    args = parser.parse_args()
    if args.seed_a == args.seed_b or min(args.width,args.height,args.depth,args.half_spp,args.caustic_half_spp,args.threads)<=0:
        parser.error('Use different seeds and positive render settings.')
    files = sorted((ROOT/'scenes').glob('*.scene'))
    if args.scene:
        files = [Path(s) if Path(s).is_file() else ROOT / 'scenes' / (s if s.endswith('.scene') else s+'.scene') for s in args.scene]
    binary = None if args.combine_only else (args.binary.resolve() if args.binary else build())
    for scene in files:
        folder=args.out.resolve() / scene.stem
        folder.mkdir(parents=True,exist_ok=True)
        has_delta = any(len(row)>=3 and row[0]=='mat' and row[2] in ('mirror','glass')
                        for row in (line.split() for line in scene.read_text().splitlines()))
        spp = args.caustic_half_spp if has_delta else args.half_spp
        halves = [] if args.combine_only else [('a',args.seed_a),('b',args.seed_b)]
        for tag,seed in halves:
            print(f'{scene.stem} / half {tag} / {spp} spp', flush=True)
            cmd = [binary,'--scene',scene,'--mode','mis','--out',folder/tag,
                   '--spp',str(spp),'--seed',str(seed),'--width',str(args.width),
                   '--height',str(args.height),'--depth',str(args.depth),'--threads',str(args.threads)]
            with (folder / f'{tag}.log').open('w') as log:
                subprocess.run(list(map(str,cmd)),stdout=log,check=True)
        print(json.dumps(combine(folder,args.width,args.height,spp,args)),flush=True)


if __name__ == '__main__':
    main()
