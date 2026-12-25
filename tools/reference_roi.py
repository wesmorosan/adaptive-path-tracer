"""Render higher-sample, independent references for the two fixed caustic crops."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import tempfile

from reference import REGIONS, ROOT, combine, region_bounds
from build import compile_program


def build_helper():
    """Compile reference_roi.cpp."""
    source=ROOT/'tools'/'reference_roi.cpp'
    folder=ROOT/'build'
    folder.mkdir(exist_ok=True)
    exe=folder/('reference_roi.exe' if os.name=='nt' else 'reference_roi')
    sources=[source,*(ROOT/'src').glob('*.hpp')]
    if exe.is_file() and all(exe.stat().st_mtime>=p.stat().st_mtime for p in sources):
        return exe
    with tempfile.TemporaryDirectory(dir=folder) as temp:
        target=Path(temp)/exe.name
        compile_program(source,target)
        target.replace(exe)
    return exe


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary',type=Path,help='Existing reference_roi helper; by default build it.')
    parser.add_argument('--scene',action='append',choices=tuple(REGIONS),help='Default: both predetermined scenes.')
    parser.add_argument('--out',type=Path,default=ROOT/'outputs'/'references')
    parser.add_argument('--width',type=int,default=160,help='Width of the full camera film')
    parser.add_argument('--height',type=int,default=100,help='Height of the full camera film')
    parser.add_argument('--depth',type=int,default=7)
    parser.add_argument('--half-spp',type=int,default=32768)
    parser.add_argument('--threads',type=int,default=3)
    parser.add_argument('--seed-a',type=int,default=8407)
    parser.add_argument('--seed-b',type=int,default=9719)
    args=parser.parse_args()
    if args.seed_a==args.seed_b or min(args.width,args.height,args.depth,args.half_spp,args.threads)<=0:
        parser.error('Positive settings and independent half-seeds are required.')
    exe=args.binary.resolve() if args.binary else build_helper()
    for scene in args.scene or REGIONS:
        full=args.out.resolve()/scene
        folder=full/'roi'
        folder.mkdir(parents=True,exist_ok=True)
        left,top,right,bottom=region_bounds(scene,args.width,args.height)
        cw,ch=right-left,bottom-top
        for tag,seed in [('a',args.seed_a),('b',args.seed_b)]:
            print(f'{scene} / crop {tag} / {cw}x{ch} / {args.half_spp} spp',flush=True)
            cmd=[exe,ROOT/'scenes'/(scene+'.scene'),args.width,args.height,args.depth,args.threads,seed,args.half_spp,
                 left,top,right,bottom,folder/(tag+'.pfm')]
            start=time.monotonic()
            subprocess.run(list(map(str,cmd)),check=True)
            meta={'seed':seed,'depth':args.depth,'width':cw,'height':ch,'spp':args.half_spp,'mode':'mis','seconds':time.monotonic()-start}
            (folder/(tag+'.json')).write_text(json.dumps(meta,indent=2)+'\n')
        metrics=combine(folder,cw,ch,args.half_spp,args)
        metrics.update({'scene':scene,'full_width':args.width,'full_height':args.height,
                        'roi_top_left_inclusive_bottom_right_exclusive':[left,top,right,bottom]})
        (full/'roi_reference.json').write_text(json.dumps(metrics,indent=2)+'\n')
        shutil.copyfile(folder/'reference.pfm',full/'roi_reference.pfm')
        print(json.dumps(metrics),flush=True)


if __name__=='__main__':
    main()
