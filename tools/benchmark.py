"""Run and score the six-scene, equal-wall-time Transport Lab benchmark."""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from build import build
from reference import load_pfm, display

SCENES = ('lens_atelier','prism_court','lantern_concourse',
          'nvidia_cornell','nvidia_arcade','nvidia_arcade_cabinet')
SEEDS = (41,73,109)
REGIONS = {'lens_atelier':(.48,.70,.58,.80),'prism_court':(.335,.60,.405,.645)}


def methods(scene, include_pt):
    """Methods to compare on a scene."""
    arms = ['mis','ris','spatial','adaptive']
    if scene in REGIONS:
        arms.append('hybrid')
    if include_pt:
        arms.append('pt')
    return arms


def plan(args):
    """List all runs of the benchmark."""
    # Fixed schedule independent of rendered images. Change the per-scene arm ordering
    # across seeds to avoid always giving one method the first or the last machine state.
    for seed in SEEDS:
        for k, scene in enumerate(SCENES):
            ordered = methods(scene, args.include_pt)
            random.Random(390007 + k).shuffle(ordered)
            rotate = (2 * SEEDS.index(seed)) % len(ordered)
            for arm in ordered[rotate:] + ordered[:rotate]:
                yield scene, seed, arm


def export_trial_preview(gallery_root, scene, seed, arm, base):
    """Copy the image of one run into the comparison gallery."""
    if seed != SEEDS[0] or arm not in ('mis', 'adaptive'):
        return
    from viewer import ppm_to_png
    gallery = gallery_root / scene
    gallery.mkdir(parents=True, exist_ok=True)
    ppm_to_png(base / (arm + '.ppm'), gallery / (arm + '.png'))
    if arm == 'adaptive':
        ppm_to_png(base / 'adaptive_route.ppm', gallery / 'route.png')


def run(args):
    """Render the trials."""
    folder = args.runs
    folder.mkdir(parents=True,exist_ok=True)
    binary = args.binary.resolve() if args.binary else build()
    frozen = folder / ('transport_snapshot.exe' if os.name=='nt' else 'transport_snapshot')
    fingerprint = hashlib.sha256(binary.read_bytes()).hexdigest()
    config = {'width':160,'height':100,'depth':7,'threads':args.threads,'seconds':args.seconds,
              'sample_cap':2000000,'tile':16,'direct_pilot':6,'candidates':8,'photons_per_batch':32000,
              'photon_every':12,'adaptive_pixel_allocation':1,'radius':'camera auto','seeds':list(SEEDS),'fixed_binary_sha256':fingerprint,
              'logical_cpu_affinity':sorted(os.sched_getaffinity(0)) if hasattr(os,'sched_getaffinity') else None,
              'platform':platform.platform(),'include_pt':args.include_pt,
              'plan':list(plan(args)),'scene_sha256':{s:hashlib.sha256((ROOT/'scenes'/f'{s}.scene').read_bytes()).hexdigest() for s in SCENES}}
    if Path('/proc/cpuinfo').exists():
        info=Path('/proc/cpuinfo').read_text(errors='replace').splitlines()
        config['cpu_model']=next((line.partition(':')[2].strip() for line in info if line.startswith('model name')),None)
    config['asset_sha256']={p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                            for p in sorted((ROOT/'scenes'/'assets').rglob('*')) if p.is_file()}
    manifest=folder/'manifest.json'
    if manifest.exists():
        if json.loads(manifest.read_text()) != json.loads(json.dumps(config)):
            raise ValueError('This directory contains a different experiment. Use --runs to choose a new directory.')
    else:
        manifest.write_text(json.dumps(config,indent=2)+'\n')
    if not frozen.exists():
        shutil.copy2(binary,frozen)
    if hashlib.sha256(frozen.read_bytes()).hexdigest() != fingerprint:
        raise ValueError('Benchmark binary changed')
    for index,(scene,seed,arm) in enumerate(plan(args),1):
        directory=folder/scene/str(seed)
        directory.mkdir(parents=True,exist_ok=True)
        prefix=directory/arm
        receipt=prefix.with_suffix('.timing.json')
        if receipt.is_file() and all((directory/(arm+suffix)).is_file() for suffix in ('.pfm','.ppm','_route.ppm','.json')):
            continue
        cmd=[frozen,'--scene',ROOT/'scenes'/(scene+'.scene'),'--mode',arm,'--out',prefix,'--width','160','--height','100',
             '--depth','7','--threads',str(args.threads),'--spp','2000000','--seconds',str(args.seconds),'--seed',str(seed),
             '--pilot','6','--candidates','8','--photons','32000','--photon-every','12','--tile','16','--allocation','1','--radius','0']
        with prefix.with_suffix('.log').open('w') as log:
            start=time.perf_counter()
            subprocess.run(list(map(str,cmd)),stdout=log,check=True)
            actual=time.perf_counter()-start
        meta=json.loads(prefix.with_suffix('.json').read_text())
        receipt.write_text(json.dumps({'order':index,'process_seconds':actual,'render_seconds':meta['seconds'],'passes':meta['spp'],'mean_spp':meta.get('mean_spp',meta['spp'])})+'\n')
        export_trial_preview(args.gallery, scene, seed, arm, directory)
        print(f'{index:02} {scene} {seed} {arm}: {meta.get("mean_spp",meta["spp"]):.1f} mean spp, {meta["seconds"]:.3f}s',flush=True)


def options():
    """Parse the command line."""
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['run','score','all'])
    parser.add_argument('--runs',type=Path,default=ROOT/'outputs'/'bench')
    parser.add_argument('--refs',type=Path,default=ROOT/'results'/'references')
    parser.add_argument('--results',type=Path,default=ROOT/'results')
    parser.add_argument('--gallery',type=Path,default=ROOT/'gallery')
    parser.add_argument('--binary',type=Path)
    parser.add_argument('--seconds',type=float,default=2.5)
    parser.add_argument('--threads',type=int,default=2)
    parser.add_argument('--include-pt',action='store_true')
    a=parser.parse_args()
    if a.threads < 1 or a.seconds <= 0 or not math.isfinite(a.seconds):
        parser.error('Time and thread count must be positive finite values')
    for key in ('runs','refs','results','gallery'):
        setattr(a,key,getattr(a,key).resolve())
    return a


def squared_errors(a,b):
    """Root mean square error between two images."""
    if len(a)!=len(b) or not a:
        raise ValueError('Mismatched or empty images')
    return math.sqrt(sum((x-y)**2 for x,y in zip(a,b))/len(a))


def crop(pixels,width,height,region):
    """Cut a region out of an image."""
    left, top, right, bottom = region
    # PFM scans run from bottom to top. Preserve that order in the cropped array.
    result = []
    for y in range(bottom - 1, top - 1, -1):
        start = ((height - 1 - y) * width + left) * 3
        result.extend(pixels[start:start + (right - left) * 3])
    return result


def map_display(pixels):
    """Convert linear values to display values."""
    # Match the slideshow's exposure-zero ACES fit + sRGB; retain full precision for metrics.
    return [display(x) for x in pixels]


def write_rows(path,rows):
    """Write a list of dictionaries as CSV."""
    with path.open('w',newline='',encoding='utf-8') as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def score(args):
    """Compare the trials with the references and write the tables."""
    import zipfile
    manifest=json.loads((args.runs/'manifest.json').read_text())
    rows=[]
    refs={}
    for scene in SCENES:
        rf=args.refs/scene
        w,h,img=load_pfm(rf/'reference.pfm')
        if (w,h) != (160,100):
            raise ValueError('Benchmark expects 160 × 100 references')
        reference_meta=json.loads((rf/'reference.json').read_text())
        ref={'width':w,'height':h,'rgb':img,'display':map_display(img),'meta':reference_meta}
        if scene in REGIONS:
            x0,y0,x1,y1=REGIONS[scene]
            region=[math.floor(x0*w),math.floor(y0*h),math.ceil(x1*w),math.ceil(y1*h)]
            rw,rh,roi=load_pfm(rf/'roi_reference.pfm')
            if (rw,rh)!=(region[2]-region[0],region[3]-region[1]):
                raise ValueError(f'Unexpected dimensions for {scene} crop')
            ref.update({'region':region,'roi':roi,'roi_display':map_display(roi)})
        refs[scene]=ref
    args.results.mkdir(parents=True,exist_ok=True)
    agg=[]
    temporary_archive = args.results / '.trial_films.tmp.zip'
    with zipfile.ZipFile(temporary_archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=5) as archive:
        archive.write(args.runs/'manifest.json','manifest.json')
        for scene,seed,arm in manifest['plan']:
            ref = refs[scene]
            base = args.runs / scene / str(seed)
            prefix = base / arm
            timing = json.loads(prefix.with_suffix('.timing.json').read_text())
            m = json.loads(prefix.with_suffix('.json').read_text())
            w,h,image=load_pfm(prefix.with_suffix('.pfm'))
            if (w,h,m['seed'],m['mode'],m['width'],m['height'],m['depth'])!=(160,100,seed,arm,160,100,7) or m['spp']<1:
                raise ValueError(f'Mismatched trial settings for {scene}/{seed}/{arm}')
            srgb=map_display(image)
            row={'scene':scene,'seed':seed,'method':arm,'order':timing['order'],'budget_s':manifest['seconds'],
                 'render_s':m['seconds'],'process_s':timing['process_seconds'],'passes':m['spp'],
                 'mean_spp':m.get('mean_spp',m['spp']),'min_spp':m.get('min_spp',m['spp']),'max_spp':m.get('max_spp',m['spp']),
                 'linear_rmse':squared_errors(image,ref['rgb']),'display_rmse':squared_errors(srgb,ref['display']),
                 'roi_linear_rmse':None,'roi_display_rmse':None,'setup_and_pilot_s':m['setup_and_pilot_seconds'],
                 'photon_build_s':m['photon_build_seconds'],'photon_emissions':m['photon_emissions'],
                 'primary_photon_activations':m['primary_photon_activations'],'pilot_rays':m['pilot_rays'],
                 'coverage_probe_rays':m.get('coverage_probe_rays',0),
                 'path_rays':m['path_rays'],'shadow_rays':m['shadow_rays'],'photon_rays':m['photon_rays'],
                 'candidates':m['candidates'],'reservoir_merges':m['merges'],'tiles_mis':m['routes'].count('mis'),
                 'tiles_ris':m['routes'].count('ris'),'tiles_spatial':m['routes'].count('spatial')}
            if scene in REGIONS:
                row['roi_linear_rmse']=squared_errors(crop(image,w,h,ref['region']),ref['roi'])
                row['roi_display_rmse']=squared_errors(crop(srgb,w,h,ref['region']),ref['roi_display'])
            rows.append(row)
            for ext in ('.pfm','.ppm','_route.ppm','.json','.timing.json','.log'):
                f=base/(arm+ext)
                archive.write(f,f.relative_to(args.runs).as_posix())
            export_trial_preview(args.gallery, scene, seed, arm, base)
    temporary_archive.replace(args.results / 'trial_films.zip')
    for scene in SCENES:
        for arm in sorted({r['method'] for r in rows if r['scene']==scene}):
            subset=[r for r in rows if r['scene']==scene and r['method']==arm]
            a={'scene':scene,'method':arm,'n_seeds':len(subset)}
            for k in ('mean_spp','render_s','linear_rmse','display_rmse','roi_linear_rmse','roi_display_rmse'):
                values=[s[k] for s in subset if s[k] is not None]
                a[k]=statistics.mean(values) if values else None
                if k in ('linear_rmse','display_rmse'):
                    a[k+'_min'] = min(values)
                    a[k+'_max'] = max(values)
            agg.append(a)
    comparisons={}
    for scene in SCENES:
        methods={a['method']:a for a in agg if a['scene']==scene}
        a = methods['adaptive']
        base = methods['mis']
        comparisons[scene]={'best_mean_linear_rmse':min(methods,key=lambda k:methods[k]['linear_rmse']),
                            'best_mean_display_rmse':min(methods,key=lambda k:methods[k]['display_rmse'])}
        for metric in ('linear_rmse','display_rmse','roi_linear_rmse','roi_display_rmse'):
            if base[metric] is not None and base[metric]>0:
                comparisons[scene][metric+'_reduction_vs_mis_percent']=100*(1-a[metric]/base[metric])
                paired=[]
                for seed in SEEDS:
                    per_seed={r['method']:r[metric] for r in rows if r['scene']==scene and r['seed']==seed}
                    paired.append(100*(1-per_seed['adaptive']/per_seed['mis']))
                comparisons[scene][metric+'_paired_reductions_percent']=paired
    summary={'configuration':manifest,'metrics':{'linear_rmse':'Unclipped linear RGB, RMS over every channel and pixel.',
             'display_rmse':'Continuous ACES filmic fit + sRGB channels in [0,1], exposure 0; before 8-bit encoding.',
             'aggregate':'Arithmetic mean of three per-seed RMSEs. Positive reduction is lower error than MIS.',
             'roi':'Top-left inclusive to bottom-right exclusive. ROI reference uses independent high-sample cropped MIS.',
             'budget':'Charged scene loading, BVH, pilot, all donors, photon builds/gathers and rendering. Stopping checked after each full pass. Process time in CSV also includes launch and output writing.'},
             'regions_pixels':{s:refs[s]['region'] for s in REGIONS},'render_s_range':[min(r['render_s'] for r in rows),max(r['render_s'] for r in rows)],
             'reference_spp':{s:refs[s]['meta']['combined_spp'] for s in SCENES},'methods':agg,'comparison':comparisons}
    write_rows(args.results/'benchmark.csv',rows)
    write_rows(args.results/'method_means.csv',agg)
    (args.results/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(json.dumps({'trials':len(rows),'render_s_range':summary['render_s_range'],'comparisons':comparisons},indent=2))

if __name__=='__main__':
    args=options()
    if args.action in ('run', 'all'):
        run(args)
    if args.action in ('score', 'all'):
        score(args)
