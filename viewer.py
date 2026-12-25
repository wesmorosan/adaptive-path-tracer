"""Open the image gallery and render workbench in your browser. Uses only Python's standard library."""
import argparse
import hmac
import json
import mimetypes
import os
from pathlib import Path
import secrets
import shutil
import struct
import subprocess
import sys
import threading
import time
import uuid
import webbrowser
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote, urlsplit

from build import ROOT, build
from tools import denoise

MODES = {"adaptive", "mis", "ris", "spatial", "pt", "hybrid"}
TOKEN = secrets.token_urlsafe(32)
RUNS = ROOT / "renders"
LOCK = threading.Lock()
JOB = {"state": "idle"}
PROCESS = None
VALID_FILES = {"Gallery.html", "results/gallery-data.js", "view/lab.js", "view/lab.css"}


def scenes():
    """List the available scene files."""
    return {p.stem: p for p in sorted((ROOT / "scenes").glob("*.scene"))}


def index_gallery():
    """Collect the finished renders for the gallery."""
    manifest = ROOT / "results/gallery.json"
    if manifest.exists():
        entries = json.loads(manifest.read_text(encoding="utf-8"))
    else:
        entries = []
        for folder in sorted((ROOT / "gallery").glob("*")):
            if not folder.is_dir():
                continue
            item = {"scene": folder.name, "title": folder.name.replace("_", " ").title()}
            for key in ("adaptive", "mis", "route", "reference", "beauty", "denoised"):
                image = folder / (key + ".png")
                if image.is_file():
                    item["baseline" if key == "mis" else key] = image.relative_to(ROOT).as_posix()
            if any(k in item for k in ("adaptive", "beauty")):
                entries.append(item)
    if not isinstance(entries, list):
        raise ValueError("results/gallery.json must be a list of scenes")
    for item in entries:
        for key in ("adaptive", "baseline", "reference", "beauty", "route", "denoised", "shadowDetail"):
            if key in item and item[key] and not (ROOT / item[key]).is_file():
                raise ValueError(f"Missing gallery image {item[key]}")
        if item.get("route"):
            # Keep the diagnostic paired with the exact render that produced the displayed mask.
            mask = ROOT / item["route"]
            known = {"beauty_route.png": "beauty.json", "comparison_route.png": "comparison_adaptive.json"}
            stats_path = ROOT / item["routingStats"] if item.get("routingStats") else mask.with_name(known[mask.name]) if mask.name in known else None
            if stats_path and stats_path.is_file():
                record = json.loads(stats_path.read_text(encoding="utf-8"))
                fields = ("width", "height", "tile", "tile_cols", "tile_rows", "routes", "pilot_scores", "pilot_rays")
                if all(key in record for key in fields):
                    # Layer dimensions must match even when a scene also has a benchmark-sized route image.
                    with mask.open("rb") as f:
                        header = f.read(24)
                    if len(header) == 24 and struct.unpack(">II", header[16:24]) == (record["width"], record["height"]):
                        item["routingData"] = {key: record[key] for key in fields}
    data = ROOT / "results/gallery-data.js"
    data.parent.mkdir(parents=True, exist_ok=True)
    content = "window.TRANSPORT_GALLERY = " + json.dumps(entries, separators=(",", ":"), ensure_ascii=True) + ";\n"
    if not data.exists() or data.read_text(encoding="utf-8") != content:
        data.write_text(content, encoding="utf-8")
    return entries


def ppm_to_png(source, target):
    """Convert the renderer's binary P6/255 output to RGB PNG without third-party packages."""
    content = source.read_bytes()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while content[pos:pos + 1].isspace():
            pos += 1
        if content[pos:pos + 1] == b"#":
            pos = content.index(b"\n", pos) + 1
            continue
        start = pos
        while pos < len(content) and not content[pos:pos + 1].isspace():
            pos += 1
        if pos == start:
            raise ValueError("Incomplete PPM header")
        tokens.append(content[start:pos])
    if tokens[0] != b"P6" or tokens[3] != b"255":
        raise ValueError("The renderer produced an unsupported PPM file")
    width, height = map(int, tokens[1:3])
    pos += 2 if content[pos:pos + 2] == b"\r\n" else 1
    row = 3 * width
    if width <= 0 or height <= 0 or len(content) - pos != row * height:
        raise ValueError("Incomplete renderer image")
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))
    scanlines = b"".join(b"\x00" + content[i:i + row] for i in range(pos, len(content), row))
    target.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                       + chunk(b"IDAT", zlib.compress(scanlines, 4)) + chunk(b"IEND", b""))


def change(**fields):
    """Update the state that the page polls."""
    with LOCK:
        JOB.update(fields)


def run_job(settings):
    """Run the renderer and publish its progress."""
    global PROCESS
    directory = RUNS / (time.strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8])
    complete = False
    try:
        executable = build()
        directory.mkdir(parents=True)
        prefix = directory / "image"
        args = [str(executable), "--scene", str(scenes()[settings["scene"]].relative_to(ROOT)), "--out", str(prefix.relative_to(ROOT)), "--preview", "1"]
        for key in ("mode", "width", "height", "spp", "seed", "threads", "depth"):
            args += ["--" + key, str(settings[key])]
        if settings.get("seconds"):
            args += ["--seconds", str(settings["seconds"])]
        with LOCK:
            if JOB.get("cancel"):
                JOB.update(state="cancelled")
                return
            PROCESS = subprocess.Popen(args, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                       text=True, encoding="utf-8", errors="replace", bufsize=1)
            process = PROCESS
            JOB.update(state="running", started=time.time())
        messages = []
        for line in process.stdout:
            fields = line.strip().split()
            if len(fields) >= 4 and fields[0] == "PASS":
                change(spp=int(fields[1]), target=int(fields[2]), elapsed=float(fields[3]))
            elif len(fields) == 2 and fields[0] == "PREVIEW" and fields[1].isdigit():
                snapshot_pass = int(fields[1])
                source = directory / f"image_preview_{snapshot_pass}.ppm"
                png = directory / "image_preview.png"
                staging = directory / ".image_preview.tmp"
                try:
                    ppm_to_png(source, staging)
                    # On Windows a reader may briefly hold the previous PNG open.
                    for attempt in range(4):
                        try:
                            staging.replace(png)
                            change(preview=png.relative_to(ROOT).as_posix(), preview_pass=snapshot_pass)
                            break
                        except PermissionError:
                            if attempt < 3:
                                time.sleep(.025)
                except (OSError, ValueError) as exc:
                    messages = (messages + [f"Preview pass {snapshot_pass}: {exc}"])[-8:]
                finally:
                    for transient in (staging, source):
                        try:
                            transient.unlink(missing_ok=True)
                        except OSError:
                            pass
            elif line.strip():
                messages = (messages + [line.strip()])[-8:]
        process.wait()
        with LOCK:
            if JOB.get("cancel"):
                JOB.update(state="cancelled")
                return
        if process.returncode:
            raise RuntimeError("\n".join(messages) or f"Renderer exited with status {process.returncode}")
        links = {}
        for key, name in (("beauty", "image"), ("route", "image_route")):
            ppm, png = directory / (name + ".ppm"), directory / (name + ".png")
            if ppm.is_file():
                ppm_to_png(ppm, png)
                links[key] = png.relative_to(ROOT).as_posix()
        if "beauty" not in links:
            raise RuntimeError("Renderer exited without writing its image")
        for key, suffix in (("linear", ".pfm"), ("metrics", ".json")):
            path = prefix.with_suffix(suffix)
            if path.exists():
                links[key] = path.relative_to(ROOT).as_posix()
        warning = ""
        if settings.get("denoise"):
            # Keep the raw film and its render statistics even if the optional filter fails.
            filtered = directory / "image_denoised.pfm"
            filtered_png = filtered.with_suffix(".png")
            try:
                with LOCK:
                    if JOB.get("cancel"):
                        JOB.update(state="cancelled")
                        return
                    JOB.update(state="denoising")
                    PROCESS = subprocess.Popen(denoise.command(denoise.executable(), prefix.with_suffix(".pfm"), filtered, settings["threads"]),
                                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
                    filter_process = PROCESS
                log, _ = filter_process.communicate()
                if filter_process.returncode:
                    raise RuntimeError(log.strip()[-450:] or "The denoiser exited without an image.")
                denoise.preview(filtered, filtered_png)
                links["denoised"] = filtered_png.relative_to(ROOT).as_posix()
            except (OSError, ValueError, RuntimeError) as exc:
                warning = "Optional denoising did not finish. Raw files are available. " + str(exc)
                filtered.unlink(missing_ok=True)
                filtered_png.unlink(missing_ok=True)
        (directory / "request.json").write_text(json.dumps(settings, indent=2), encoding="utf-8")
        complete = True
        change(state="done", files=links, folder=directory.relative_to(ROOT).as_posix(), warning=warning)
    except Exception as exc:
        change(state="error", message=str(exc))
    finally:
        with LOCK:
            PROCESS = None
        if not complete and directory.is_dir():
            shutil.rmtree(directory, ignore_errors=True)


def validate(data):
    """Check the settings sent by the page before they reach the command line."""
    if not isinstance(data, dict):
        raise ValueError("Invalid render options")
    if data.get("scene") not in scenes() or data.get("mode") not in MODES:
        raise ValueError("Choose a scene and render method")
    bounds = {"width": (16, 1920), "height": (16, 1080), "spp": (1, 8192), "depth": (1, 32),
              "threads": (1, 128), "seed": (0, 2147483647), "seconds": (0, 86400)}
    apply_filter = data.get("denoise", False)
    if type(apply_filter) is not bool or (apply_filter and not denoise.executable()):
        raise ValueError("Set OIDN_DENOISE to an installed oidnDenoise executable to use this option")
    row = {"scene": data["scene"], "mode": data["mode"], "denoise": apply_filter}
    for key, (low, high) in bounds.items():
        value = data.get(key, 0)
        if type(value) is not int or not low <= value <= high:
            raise ValueError(f"{key} must be a whole number between {low} and {high}")
        row[key] = value
    return row


class Handler(BaseHTTPRequestHandler):
    """Serves the page, its files and the render controls."""
    def reply(self, status, data, mime="application/json"):
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.headers.get("Host") != self.server.authority:
            return self.reply(403, {"error": "Local server only"})
        path = unquote(urlsplit(self.path).path).lstrip("/") or "Gallery.html"
        if path == "api/setup":
            return self.reply(200, {"scenes": list(scenes()), "token": TOKEN, "denoiser": bool(denoise.executable()), "threads": min(16, os.cpu_count() or 1)})
        if path == "api/status":
            with LOCK:
                state = JOB.copy()
            return self.reply(200, state)
        file = (ROOT / path).resolve()
        try:
            relative = file.relative_to(ROOT).as_posix()
        except ValueError:
            return self.reply(404, {"error": "Unknown file"})
        allowed_image = relative.startswith(("gallery/", "results/")) and file.suffix == ".png"
        allowed_run = relative.startswith("renders/") and file.suffix in {".png", ".pfm", ".json"}
        if not (relative in VALID_FILES or allowed_image or allowed_run) or not file.is_file():
            return self.reply(404, {"error": "Unknown file"})
        mime = mimetypes.guess_type(str(file))[0] or "application/octet-stream"
        return self.reply(200, file.read_bytes(), mime)

    def do_POST(self):
        if (self.headers.get("Host") != self.server.authority or
            not hmac.compare_digest(self.headers.get("X-Transport-Token", ""), TOKEN)):
            return self.reply(403, {"error": "Local session token required"})
        if self.path == "/api/cancel":
            with LOCK:
                if JOB.get("state") in ("building", "running", "denoising"):
                    JOB["cancel"] = True
                    if PROCESS and PROCESS.poll() is None:
                        PROCESS.terminate()
            return self.reply(200, {"ok": True})
        if self.path != "/api/render":
            return self.reply(404, {"error": "Unknown request"})
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length < 8192:
                raise ValueError("Invalid request length")
            settings = validate(json.loads(self.rfile.read(length)))
        except (ValueError, KeyError, TypeError) as exc:
            return self.reply(400, {"error": str(exc)})
        with LOCK:
            if JOB.get("state") in ("building", "running", "denoising") or PROCESS is not None:
                return self.reply(409, {"error": "A render is already running"})
            JOB.clear()
            JOB.update(state="building", spp=0, target=settings["spp"], elapsed=0, settings=settings)
        threading.Thread(target=run_job, args=(settings,), daemon=True).start()
        return self.reply(202, {"ok": True})

    def log_message(self, fmt, *args):
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--index", action="store_true", help="Refresh the standalone gallery index and exit")
    parser.add_argument("--no-browser", action="store_true", help="Print the URL without opening a browser")
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    index_gallery()
    if args.index:
        return
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.authority = f"127.0.0.1:{server.server_port}"
    url = f"http://{server.authority}/"
    print(f"Adaptive Transport Lab is available at {url}\nKeep this window open. Press Ctrl+C to stop.", flush=True)
    if not args.no_browser:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        with LOCK:
            JOB["cancel"] = True
            if PROCESS and PROCESS.poll() is None:
                PROCESS.terminate()
        server.server_close()


if __name__ == "__main__":
    main()
