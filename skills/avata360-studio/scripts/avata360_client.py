#!/usr/bin/env python3
"""Zero-dependency CLI client for the Avata360 Studio Local HTTP+JSON API.

Automatically ensures `avata360-studio --serve` is reachable on 127.0.0.1:8765,
dispatches probe / scout / snap / save-project / render / compose requests,
and polls async GPU render jobs to completion with live status output.
"""

import argparse
import atexit
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request

DEFAULT_HOST = os.environ.get("AVATA360_HOST", "127.0.0.1")
DEFAULT_PORT = int(os.environ.get("AVATA360_PORT", "8765"))


def find_binary() -> str:
    env_bin = os.environ.get("AVATA360_BIN")
    if env_bin and os.path.isfile(env_bin):
        return env_bin
    which = shutil.which("avata360-studio")
    if which:
        return which
    candidates = [
        "/opt/homebrew/bin/avata360-studio",
        "/usr/local/bin/avata360-studio",
        os.path.expanduser("~/.local/bin/avata360-studio"),
        os.path.expanduser("~/avata360-studio/build/avata360-studio"),
        os.path.abspath(os.path.join(os.path.dirname(__file__), "../../../build/avata360-studio")),
    ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    raise FileNotFoundError(
        "avata360-studio binary not found. Install it or set AVATA360_BIN=/path/to/avata360-studio."
    )


def http_json(base: str, method: str, path: str, payload=None, timeout: int = 120):
    data = json.dumps(payload).encode("utf-8") if payload is not None else None
    headers = {"Content-Type": "application/json"} if data is not None else {}
    req = urllib.request.Request(base + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        body = e.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"HTTP {e.code} on {method} {path}: {body}") from None


def ensure_server(host: str, port: int, keep_alive: bool = False):
    base = f"http://{host}:{port}"
    try:
        http_json(base, "GET", "/api/health", timeout=2)
        return base, None
    except Exception:
        pass

    bin_path = find_binary()
    proc = subprocess.Popen(
        [bin_path, "--serve", "--port", str(port), "--host", host],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if not keep_alive:
        atexit.register(lambda: (proc.terminate(), proc.wait(timeout=5)) if proc.poll() is None else None)

    for _ in range(40):
        try:
            http_json(base, "GET", "/api/health", timeout=2)
            return base, proc
        except Exception:
            time.sleep(0.15)
    proc.terminate()
    raise RuntimeError(f"Failed to start avata360-studio --serve on {base}")


def wait_job(base: str, job_id: str, quiet: bool = False):
    t0 = time.time()
    last_msg = ""
    while True:
        st = http_json(base, "GET", f"/api/jobs/{job_id}")
        if not quiet:
            msg = f"[{st.get('percent', 0):3d}%] {st.get('message', '')} ({st.get('fps', 0):.1f} fps, ETA {st.get('etaSec', 0):.0f}s)"
            if msg != last_msg:
                print(msg, file=sys.stderr)
                last_msg = msg
        if st["status"] in ("done", "error", "cancelled"):
            st["elapsedSec"] = round(time.time() - t0, 2)
            if st["status"] != "done":
                raise RuntimeError(f"Job {job_id} {st['status']}: {st.get('message')}")
            return st
        time.sleep(0.5)


def load_json_arg(path_or_json: str):
    if path_or_json == "-":
        return json.load(sys.stdin)
    if path_or_json.lstrip().startswith("{"):
        return json.loads(path_or_json)
    with open(path_or_json, "r", encoding="utf-8") as f:
        return json.load(f)


def main():
    p = argparse.ArgumentParser(description="Avata360 Studio Local API Helper")
    p.add_argument("--host", default=DEFAULT_HOST)
    p.add_argument("--port", type=int, default=DEFAULT_PORT)
    p.add_argument("--quiet", action="store_true")
    sub = p.add_subparsers(dest="cmd", required=True)

    sub.add_parser("health", help="Check server health")
    sub.add_parser("schema", help="Print full API JSON schema")

    sp = sub.add_parser("probe", help="Inspect .OSV / .LRF metadata and calibration")
    sp.add_argument("input", help="Path to .OSV or .LRF file")

    sc = sub.add_parser("scout", help="Generate a timestamped 360°/reframe contact sheet")
    sc.add_argument("input")
    sc.add_argument("output")
    sc.add_argument("--count", type=int, default=9)
    sc.add_argument("--cols", type=int, default=3)
    sc.add_argument("--mode", choices=["360", "reframe"], default="360")
    sc.add_argument("--stab", choices=["world", "follow", "raw"], default="world")
    sc.add_argument("--start", type=float, default=0.0)
    sc.add_argument("--end", type=float, default=-1.0)
    sc.add_argument("--tile-width", type=int, default=640)
    sc.add_argument("--tile-height", type=int, default=320)
    sc.add_argument("--full-res", action="store_true", help="Decode full .OSV instead of .LRF proxy")

    sn = sub.add_parser("snap", help="Render a single GPU preview JPEG at a timestamp")
    sn.add_argument("input")
    sn.add_argument("output")
    sn.add_argument("--time", type=float, required=True)
    sn.add_argument("--mode", choices=["reframe", "360"], default="reframe")
    sn.add_argument("--width", type=int, default=1280)
    sn.add_argument("--height", type=int, default=720)
    sn.add_argument("--yaw", type=float, default=0.0)
    sn.add_argument("--pitch", type=float, default=0.0)
    sn.add_argument("--roll", type=float, default=0.0)
    sn.add_argument("--fov", type=float, default=105.0)
    sn.add_argument("--proj", choices=["ultraview", "rect", "stereo"], default="ultraview")
    sn.add_argument("--stab", choices=["world", "follow", "raw"], default="world")
    sn.add_argument("--full-res", action="store_true")

    sv = sub.add_parser("save-project", help="Save .avata360.json keyframes from JSON file or inline JSON")
    sv.add_argument("json_spec", help="Path to JSON file, inline JSON, or '-' for stdin")

    sr = sub.add_parser("render", help="Render 360° or Normal Reframed MP4 from JSON spec and wait")
    sr.add_argument("json_spec", help="Path to JSON file, inline JSON, or '-' for stdin")

    sm = sub.add_parser("compose", help="Compose multi-clip MP4 with music/SFX/transitions/titles and wait")
    sm.add_argument("json_spec", help="Path to JSON file, inline JSON, or '-' for stdin")

    args = p.parse_args()
    base, _ = ensure_server(args.host, args.port)

    if args.cmd == "health":
        res = http_json(base, "GET", "/api/health")
    elif args.cmd == "schema":
        res = http_json(base, "GET", "/api/schema")
    elif args.cmd == "probe":
        res = http_json(base, "POST", "/api/probe", {"input": os.path.abspath(args.input)})
    elif args.cmd == "scout":
        res = http_json(base, "POST", "/api/contact-sheet", {
            "input": os.path.abspath(args.input),
            "output": os.path.abspath(args.output),
            "count": args.count,
            "cols": args.cols,
            "tileWidth": args.tile_width,
            "tileHeight": args.tile_height,
            "mode": args.mode,
            "stab": args.stab,
            "start": args.start,
            "end": args.end,
            "useProxy": not args.full_res,
        })
    elif args.cmd == "snap":
        res = http_json(base, "POST", "/api/snapshot", {
            "input": os.path.abspath(args.input),
            "output": os.path.abspath(args.output),
            "time": args.time,
            "mode": args.mode,
            "width": args.width,
            "height": args.height,
            "yaw": args.yaw,
            "pitch": args.pitch,
            "roll": args.roll,
            "fov": args.fov,
            "proj": args.proj,
            "stab": args.stab,
            "useProxy": not args.full_res,
        })
    elif args.cmd == "save-project":
        res = http_json(base, "POST", "/api/project/save", load_json_arg(args.json_spec))
    elif args.cmd == "render":
        job = http_json(base, "POST", "/api/render", load_json_arg(args.json_spec))
        res = wait_job(base, job["id"], quiet=args.quiet)
    elif args.cmd == "compose":
        job = http_json(base, "POST", "/api/compose", load_json_arg(args.json_spec))
        res = wait_job(base, job["id"], quiet=args.quiet)
    else:
        raise SystemExit(2)

    print(json.dumps(res, indent=2))


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(json.dumps({"error": str(exc)}), file=sys.stderr)
        sys.exit(1)
