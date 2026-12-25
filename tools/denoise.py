"""Denoise a linear RGB film with Intel Open Image Denoise, then apply the renderer's display transform."""
import argparse
import array
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
DOWNLOADS = "https://github.com/RenderKit/oidn/releases/tag/v2.5.1"


def executable(override=None):
    """Find the denoiser."""
    name = 'oidnDenoise.exe' if os.name == 'nt' else 'oidnDenoise'
    selected = override or os.environ.get('OIDN_DENOISE')
    if selected:
        return shutil.which(str(selected))
    return shutil.which(name) or shutil.which(str(ROOT / 'tools/oidn/bin' / name))


def command(program, source, target, threads):
    """Build its command line."""
    return [program, '-d', 'cpu', '--hdr', str(source), '-o', str(target),
            '--quality', 'high', '--threads', str(threads)]


def display_byte(channel):
    """Apply the renderer's display transform to one channel."""
    if not math.isfinite(channel):
        raise ValueError('Nonfinite radiance in the film')
    x = max(0.0, channel)
    v = min(1.0, x * (2.51 * x + .03) / (x * (2.43 * x + .59) + .14))
    srgb = 12.92 * v if v <= .0031308 else 1.055 * v ** (1 / 2.4) - .055
    return int(255 * srgb + .5)


def preview(pfm, png, exposure=0):
    """PFM rows are bottom-up. Exposure is in stops, before the ACES fit and sRGB OETF."""
    with Path(pfm).open('rb') as f:
        def line():
            while True:
                value = f.readline()
                if not value:
                    raise ValueError('Unexpected PFM header end')
                value = value.split(b'#', 1)[0].strip()
                if value:
                    return value
        if line() != b'PF':
            raise ValueError('Expected a three-channel PF file')
        width, height = map(int, line().split())
        scale = float(line())
        if width < 1 or height < 1 or not scale or not math.isfinite(scale):
            raise ValueError('Invalid PFM dimensions or scale')
        expected = 3 * width * height
        pixels = array.array('f')
        pixels.frombytes(f.read())
        if len(pixels) != expected or pixels.itemsize != 4:
            raise ValueError('PFM payload size does not match dimensions')
        if (scale < 0) != (sys.byteorder == 'little'):
            pixels.byteswap()
    gain = abs(scale) * 2.0 ** exposure
    stride = 3 * width
    scanlines = bytearray()
    for y in range(height - 1, -1, -1):
        scanlines.append(0)
        scanlines.extend(display_byte(v * gain) for v in pixels[y * stride:(y + 1) * stride])
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
    header = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    Path(png).write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + chunk(b'IDAT', zlib.compress(scanlines, 6)) + chunk(b'IEND', b''))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input', type=Path, help='Raw linear RGB film from the renderer, e.g. image.pfm')
    parser.add_argument('--out', type=Path, help='Output prefix. Writes PREFIX.pfm and PREFIX.png; defaults to INPUT_denoised')
    parser.add_argument('--exe', help='Path to the official oidnDenoise executable')
    parser.add_argument('--threads', type=int, default=min(16, os.cpu_count() or 1))
    parser.add_argument('--exposure', type=float, default=0, help='Exposure in stops for display PNG (use the same as the raw render)')
    args = parser.parse_args()
    if args.threads < 1 or not math.isfinite(args.exposure) or not -20 <= args.exposure <= 20:
        parser.error('threads must be positive and exposure must be between -20 and 20')
    program = executable(args.exe)
    if not program:
        parser.error('Locate oidnDenoise with --exe or set OIDN_DENOISE. Official binaries: ' + DOWNLOADS)
    source = args.input.resolve(strict=True)
    prefix = args.out or source.with_name(source.stem + '_denoised')
    output, image = Path(str(prefix) + '.pfm').resolve(), Path(str(prefix) + '.png').resolve()
    if source in (output, image):
        parser.error('Output prefix must differ from the raw input')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        work = Path(temp)
        filtered, png = work/'filtered.pfm', work/'preview.png'
        subprocess.run(command(program, source, filtered, args.threads), check=True)
        preview(filtered, png, args.exposure)
        filtered.replace(output)
        png.replace(image)
    print(output, image, sep='\n')


if __name__ == '__main__':
    main()
