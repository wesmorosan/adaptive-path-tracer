"""Measure photon-gather and pixel-allocation contributions at equal wall time."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import random
import statistics
import subprocess
import time

from benchmark import ROOT, SEEDS, crop, load_pfm, map_display, squared_errors, write_rows
from reference import REGIONS, region_bounds
from build import build

SCENES = ('lens_atelier', 'prism_court', 'lantern_concourse')
SETTINGS = {'full': (32000, 1), 'no_photons': (0, 1), 'uniform_spp': (32000, 0)}
METRICS = ('render_s', 'process_s', 'mean_spp', 'linear_rmse', 'display_rmse', 'roi_linear_rmse', 'roi_display_rmse')


def plan():
    """List all runs of the experiment."""
    for index,seed in enumerate(SEEDS):
        for k,scene in enumerate(SCENES):
            variants = list(SETTINGS) if scene in REGIONS else ['full','uniform_spp']
            random.Random(1271+k).shuffle(variants)
            offset = index % len(variants)
            for variant in variants[offset:]+variants[:offset]:
                yield scene,seed,variant


def render(args):
    """Render the runs."""
    binary = args.binary.resolve() if args.binary else build()
    fingerprint = hashlib.sha256(binary.read_bytes()).hexdigest()
    affinity = sorted(os.sched_getaffinity(0)) if hasattr(os,'sched_getaffinity') else None
    args.runs.mkdir(parents=True,exist_ok=True)
    settings = {'sha256':fingerprint, 'affinity':affinity, 'seconds':args.seconds, 'threads':args.threads,
                'variants':SETTINGS, 'width':160,'height':100,'depth':7,'order':list(plan()),
                'scene_sha256':{s:hashlib.sha256((ROOT/'scenes'/(s+'.scene')).read_bytes()).hexdigest() for s in SCENES}}
    manifest = args.runs/'manifest.json'
    if manifest.exists() and json.loads(manifest.read_text()) != json.loads(json.dumps(settings)):
        raise ValueError('This directory contains a different experiment; choose an empty --runs path.')
    manifest.write_text(json.dumps(settings,indent=2)+'\n')
    for i,(scene,seed,variant) in enumerate(plan(),1):
        prefix=args.runs/scene/str(seed)/variant
        prefix.parent.mkdir(parents=True,exist_ok=True)
        receipt=prefix.with_suffix('.timing.json')
        if receipt.is_file() and prefix.with_suffix('.pfm').is_file() and prefix.with_suffix('.json').is_file():
            continue
        photons,allocate = SETTINGS[variant]
        cmd=[binary,'--scene',ROOT/'scenes'/(scene+'.scene'),'--mode','adaptive','--out',prefix,
             '--width',160,'--height',100,'--depth',7,'--threads',args.threads,'--spp',2000000,'--seconds',args.seconds,
             '--seed',seed,'--pilot',6,'--candidates',8,'--photons',photons,'--photon-every',12,'--tile',16,
             '--allocation',allocate,'--radius',0]
        start=time.perf_counter()
        with prefix.with_suffix('.log').open('w') as log:
            subprocess.run(list(map(str,cmd)),check=True,stdout=log)
        elapsed=time.perf_counter()-start
        receipt.write_text(json.dumps({'order':i,'process_s':elapsed})+'\n')
        print(f'{i:02}/24 {scene} seed {seed} {variant} {elapsed:.3f}s',flush=True)


def score(args):
    """Compare the films with the references and write the tables."""
    manifest=json.loads((args.runs/'manifest.json').read_text())
    rows=[]
    for scene in SCENES:
        folder=args.refs/scene
        w,h,ref=load_pfm(folder/'reference.pfm')
        if (w,h) != (160,100): raise ValueError(f'Unexpected reference size for {scene}')
        srgb_ref=map_display(ref)
        if scene in REGIONS:
            region=region_bounds(scene,w,h)
            cw,ch,roi_ref=load_pfm(folder/'roi_reference.pfm')
            if (cw,ch) != (region[2]-region[0],region[3]-region[1]): raise ValueError('Crop size mismatch')
            roi_srgb_ref=map_display(roi_ref)
        for s,seed,variant in manifest['order']:
            if s!=scene: continue
            prefix=args.runs/scene/str(seed)/variant
            m=json.loads(prefix.with_suffix('.json').read_text())
            if (m['seed'],m['mode'],m['depth'],m['threads'])!=(seed,'adaptive',7,manifest['threads']):
                raise ValueError(f'Wrong run parameters in {prefix}')
            iw,ih,img=load_pfm(prefix.with_suffix('.pfm'))
            if (w,h)!=(iw,ih): raise ValueError(f'Wrong dimensions in {prefix}')
            timing=json.loads(prefix.with_suffix('.timing.json').read_text())
            srgb=map_display(img)
            photons,allocation=SETTINGS[variant]
            if not photons and (m['photon_emissions'] or m['photon_activations']):
                raise ValueError(f'Photon work present in disabled variant {prefix}')
            if not allocation and (m['min_spp']!=m['max_spp'] or m['coverage_probe_rays']):
                raise ValueError(f'Allocation work present in uniform variant {prefix}')
            row={'scene':scene,'seed':seed,'variant':variant,'photon_budget_per_batch':photons,
                 'pixel_allocation':allocation,'budget_s':manifest['seconds'],'render_s':m['seconds'],
                 'process_s':timing['process_s'],'order':timing['order'],'passes':m['spp'],
                 'mean_spp':m['mean_spp'],'min_spp':m['min_spp'],'max_spp':m['max_spp'],
                 'linear_rmse':squared_errors(img,ref),'display_rmse':squared_errors(srgb,srgb_ref),
                 'roi_linear_rmse':None,'roi_display_rmse':None,'photon_emissions':m['photon_emissions'],
                 'photon_activations':m['photon_activations'],'coverage_probe_rays':m['coverage_probe_rays'],
                 'tiles_mis':m['routes'].count('mis'),'tiles_ris':m['routes'].count('ris'),
                 'tiles_spatial':m['routes'].count('spatial'),'binary_sha256':manifest['sha256']}
            if scene in REGIONS:
                row['roi_linear_rmse']=squared_errors(crop(img,w,h,region),roi_ref)
                row['roi_display_rmse']=squared_errors(crop(srgb,w,h,region),roi_srgb_ref)
            rows.append(row)
    for scene in SCENES:
        for seed in SEEDS:
            group=[r for r in rows if r['scene']==scene and r['seed']==seed]
            if len({(r['tiles_mis'],r['tiles_ris'],r['tiles_spatial']) for r in group})!=1:
                raise ValueError('Direct-light routing changed between ablation variants.')
    means=[]
    for scene in SCENES:
        for variant in SETTINGS:
            subset=[r for r in rows if r['scene']==scene and r['variant']==variant]
            if not subset: continue
            mean={'scene':scene,'variant':variant,'seeds':len(subset)}
            for metric in METRICS:
                values=[s[metric] for s in subset if s[metric] is not None]
                mean[metric]=statistics.mean(values) if values else None
            means.append(mean)
    args.results.mkdir(parents=True,exist_ok=True)
    write_rows(args.results/'ablation.csv',sorted(rows,key=lambda r:r['order']))
    write_rows(args.results/'ablation_means.csv',means)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['run','score','all'])
    parser.add_argument('--binary',type=Path)
    parser.add_argument('--runs',type=Path,default=ROOT/'outputs'/'ablation')
    parser.add_argument('--refs',type=Path,default=ROOT/'results'/'references')
    parser.add_argument('--results',type=Path,default=ROOT/'results')
    parser.add_argument('--seconds',type=float,default=2.5)
    parser.add_argument('--threads',type=int,default=2)
    args=parser.parse_args()
    if args.seconds<=0 or args.threads<1: parser.error('Positive time and thread count required.')
    if args.action in ('run','all'): render(args)
    if args.action in ('score','all'): score(args)
