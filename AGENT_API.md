# Avata360 Studio — Coding Agent API Guide

This document gives AI coding agents everything needed to autonomously **scout, direct, keyframe, score, grade, and render** DJI Avata 360 (`.OSV` / `.LRF`) footage into either **YouTube 360° Panoramic MP4s (4K / 5.7K / 8K)** or **Normal Reframed MP4s (4K / 1080p, 16:9 / 9:16)** using the local HTTP+JSON API.

---

## 1. Starting & Discovering the Local API

The API runs on `http://127.0.0.1:8765` automatically whenever the GUI is open, or you can start it headlessly (no display required):

```bash
avata360-studio --serve --port 8765
```

Check health and self-describing schema:
```bash
curl -s http://127.0.0.1:8765/api/health
curl -s http://127.0.0.1:8765/api/schema
```

---

## 2. Recommended Agent Workflow (5 Steps)

Follow this exact loop to edit any `.OSV` flight visually and reliably:

1. **Probe** each `.OSV` file (`POST /api/probe`) to get `durationSec`, `fps`, `companionLrf`, and calibration status.
2. **Scout** the entire flight in one image (`POST /api/contact-sheet` with `mode: "360"`, `count: 9`, `cols: 3`).
   - Open/read the resulting JPEG image.
   - Each tile shows **`#N MM:SS (t=XX.Xs) ALT`**, plus **yellow yaw-angle ticks (`-135, -90, -45, 0, 45, 90, 135`)** along the bottom edge so you can directly read which `yaw` points at any landmark!
3. **Verify Framing** (`POST /api/snapshot` with `mode: "reframe"`):
   - Test candidate `(time, yaw, pitch, fov)` angles in < 0.3 seconds (uses `.LRF` proxy automatically when `useProxy: true`).
   - Visually inspect the snapshot JPEG before committing to a long 4K/8K render.
4. **Render Clips** (`POST /api/render`) — async GPU job (poll `GET /api/jobs/{id}` until `status == "done"`):
   - Use `mode: "reframe"` with `keyframes` (`80°–180°` FOV) for normal 16:9 / 9:16 shots.
   - Use `mode: "360"` (`res: "4k" | "5.7k" | "8k"`) for panoramic YouTube/VLC 360° clips.
5. **Compose Final Video** (`POST /api/compose`) — optional multi-clip assembly:
   - Join rendered clips with smooth `xfade` transitions, mix background music (`bgm`), place timed sound effects (`sfx`), apply a color grade, and overlay titles/lower-thirds.
   - Visually verify 2–4 extracted frames from the final MP4 before delivering.

---

## 3. Coordinate & Camera Conventions

| Parameter | Range / Values | Meaning |
| :--- | :--- | :--- |
| `yaw` | `-180` to `+180` deg | Horizontal look angle. Matches the yellow ticks on a 360° contact sheet (`0` = center, negative = left, positive = right). |
| `pitch` | `-90` to `+90` deg | Vertical tilt (`0` = horizon, `-15` = looking down at ground/city, `+20` = looking up at sky). |
| `roll` | `-180` to `+180` deg | Horizon bank/dutch tilt (`0` = level). |
| `fov` | `80` to `180` deg | Horizontal field of view (`85°–95°` = natural cinema drone, `115°–135°` = action wide, `150°–180°` = dramatic ultra-wide). |
| `proj` | `"ultraview"` (default), `"rect"`, `"stereo"` | `"ultraview"` smoothly blends rectilinear (`80°`) into conformal stereographic (`180°`) with zero corner explosion. |
| `stab` | `"world"` (default), `"follow"`, `"raw"` | `"world"` = flat horizon + north-locked yaw (matches DJI Studio); `"follow"` = flat horizon following drone heading; `"raw"` = un-stabilized FPV. |
| `ease` | `"smooth"` (default), `"linear"`, `"hold"` | Keyframe transition curve (`"smooth"` = quintic ease-in-out with shortest-path angle wrapping). |

---

## 4. Complete Endpoint Reference

### `POST /api/probe`
Inspects `.OSV` or `.LRF` container metadata and factory Kannala-Brandt calibration.
```json
{ "input": "/path/to/DJI_0001_D.OSV" }
```
**Response:** `{ path, companionLrf, companionOsv, width, height, fps, durationSec, totalFrames, is10Bit, codec, calibration }`

---

### `POST /api/contact-sheet`
Generates a timestamped scouting grid across a flight (or sub-range `[start, end]`).
```json
{
  "input": "/path/to/DJI_0001_D.OSV",
  "output": "/tmp/flight1_sheet.jpg",
  "count": 9,
  "cols": 3,
  "tileWidth": 640,
  "tileHeight": 320,
  "mode": "360",
  "stab": "world",
  "start": 0.0,
  "end": -1.0,
  "useProxy": true
}
```
**Response:** `{ ok: true, output: "/tmp/flight1_sheet.jpg", timestamps: [...] }`

---

### `POST /api/snapshot`
Renders a single GPU preview JPEG at timestamp `time`.
```json
{
  "input": "/path/to/DJI_0001_D.OSV",
  "output": "/tmp/check_shot.jpg",
  "time": 95.0,
  "mode": "reframe",
  "width": 1280,
  "height": 720,
  "yaw": 15.0,
  "pitch": -14.0,
  "roll": 0.0,
  "fov": 120.0,
  "proj": "ultraview",
  "stab": "world",
  "useProxy": true
}
```
**Response:** `{ ok: true, output, timeSec, width, height, lat, lon, relAlt }`

---

### `POST /api/project/save` & `POST /api/project/load`
Saves or loads an editable `.avata360.json` sidecar project (compatible with the Avata360 Studio GUI).
```json
{
  "path": "/path/to/DJI_0001_D.avata360.json",
  "trimIn": 90.0,
  "trimOut": 100.0,
  "stab": "world",
  "proj": "ultraview",
  "keyframes": [
    { "time": 90.0, "yaw": -20, "pitch": -10, "roll": 0, "fov": 90, "ease": "smooth", "label": "Open" },
    { "time": 100.0, "yaw": 25, "pitch": -15, "roll": 0, "fov": 145, "ease": "smooth", "label": "Reveal" }
  ]
}
```

---

### `POST /api/render` (Async — returns HTTP `202` + `job_id`)
Renders a full-quality MP4 from the `.OSV` on the GPU.

#### Option A — YouTube 360° Panoramic MP4 (`4K`, `5.7K`, or `8K`)
```json
{
  "input": "/path/to/DJI_0001_D.OSV",
  "output": "/path/to/output_360_8k.mp4",
  "mode": "360",
  "res": "8k",
  "codec": "hevc10",
  "fps": 60,
  "bitrateMbps": 180,
  "start": 30.0,
  "end": 60.0,
  "stab": "world",
  "grade": "cinematic",
  "injectSpatial360": true,
  "useHwDecode": true
}
```
> **Note:** Set `injectSpatial360: false` for intermediate 360° clips if you plan to merge them with `/api/compose`, and set `injectSpatial360: true` on the final `/api/compose` call.

#### Option B — Normal Reframed Video MP4 (`4K` or `1080p`, `16:9` or `9:16`)
```json
{
  "input": "/path/to/DJI_0001_D.OSV",
  "output": "/path/to/shot1_4k.mp4",
  "mode": "reframe",
  "res": "4k",
  "aspect": "16:9",
  "codec": "hevc10",
  "bitrateMbps": 60,
  "start": 91.0,
  "end": 98.0,
  "stab": "world",
  "proj": "ultraview",
  "keyframes": [
    { "time": 91.0, "yaw": -25, "pitch": -10, "roll": 0, "fov": 90,  "ease": "smooth" },
    { "time": 98.0, "yaw":  28, "pitch": -18, "roll": 0, "fov": 135, "ease": "smooth" }
  ]
}
```
*Supported codecs:* `"hevc10"` (10-bit HEVC NVENC — best for 8K/4K), `"hevc8"`, `"h264"` (universal compatibility up to 4K), `"x265"` (CPU fallback).
*Supported grades:* `""` (none), `"cinematic"`, `"vivid"`, `"warm"`.

---

### `POST /api/compose` (Async — returns HTTP `202` + `job_id`)
Combines multiple rendered MP4 clips with transitions, music, sound effects, color grading, and title cards.

```json
{
  "output": "/path/to/final_edit.mp4",
  "clips": [
    { "path": "/tmp/shot1.mp4", "transition": "smoothleft", "transitionDur": 0.8 },
    { "path": "/tmp/shot2.mp4", "transition": "fade",       "transitionDur": 0.8 },
    { "path": "/tmp/shot3.mp4" }
  ],
  "bgm": {
    "path": "/path/to/music.mp3",
    "startSec": 12.0,
    "volume": 0.85,
    "fadeIn": 1.5,
    "fadeOut": 2.5
  },
  "sfx": [
    { "type": "shimmer", "atSec": 0.6,  "volume": 0.50 },
    { "type": "whoosh",  "atSec": 5.9,  "volume": 0.70 },
    { "type": "riser",   "atSec": 10.9, "volume": 0.55 },
    { "type": "impact",  "atSec": 12.4, "volume": 0.65 },
    { "path": "/optional/custom_sfx.wav", "atSec": 15.0, "volume": 0.80 }
  ],
  "titles": [
    {
      "text": "HERO TITLE",
      "subtitle": "AERIAL 360 SHOWCASE",
      "start": 0.8,
      "duration": 4.2,
      "position": "center",
      "accent": "0x38bdf8"
    },
    {
      "text": "LOCATION NAME",
      "subtitle": "DETAILS  •  FLIGHT 01",
      "start": 7.2,
      "duration": 4.2,
      "position": "lower_left",
      "accent": "0xf59e0b"
    }
  ],
  "grade": "cinematic",
  "codec": "h264",
  "bitrateMbps": 50,
  "injectSpatial360": false
}
```

#### Available Transitions, Grades & Built-In Procedural SFX
* **`transition`:** `"fade"` (smooth cross-dissolve — `"dissolve"` and `"crossfade"` also map to smooth `"fade"`), `"smoothleft"`, `"smoothright"`, `"smoothup"`, `"smoothdown"`, `"wipeleft"`, `"wiperight"`, `"circleopen"`, `"radial"`, `"pixeldissolve"`.
* **Transition timing formula:** For clips of durations `d_0, d_1, ...` with transition durations `t_0, t_1, ...`, transition `i` starts at `sum(d_0..d_i) - sum(t_0..t_i)`. Place `"whoosh"` SFX ~`0.2–0.3s` before the transition start, `"impact"` right on the transition start, and `"riser"` ~`1.5s` before it.
* **Built-in procedural `sfx` types:** `"whoosh"` (0.75s stereo sweep), `"riser"` (1.8s ascending tension), `"impact"` (1.1s sub-bass hit), `"shimmer"` (1.4s airy chord for titles). You can also supply any custom WAV/MP3 via `"path"`.
* **`grade`:** `""` (none), `"cinematic"`, `"vivid"`, `"teal_orange"`.

---

### `GET /api/jobs` · `GET /api/jobs/{id}` · `DELETE /api/jobs/{id}`
Poll async render or compose jobs until `status` becomes `"done"`, `"error"`, or `"cancelled"`.
```json
{
  "id": "job_1",
  "type": "render",
  "status": "running",
  "percent": 65,
  "framesDone": 195,
  "totalFrames": 300,
  "fps": 24.5,
  "etaSec": 4.3,
  "output": "/tmp/shot1.mp4",
  "message": "Encoding frame 195 / 300"
}
```

---

## 5. Minimal Python Client Template (For Coding Agents)

```python
import json, time, urllib.request

BASE = "http://127.0.0.1:8765"

def api(method, path, payload=None):
    data = json.dumps(payload).encode() if payload is not None else None
    headers = {"Content-Type": "application/json"} if data else {}
    req = urllib.request.Request(BASE + path, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=120) as r:
        return json.loads(r.read().decode())

def wait_job(job_id):
    while True:
        st = api("GET", f"/api/jobs/{job_id}")
        if st["status"] in ("done", "error", "cancelled"):
            if st["status"] != "done":
                raise RuntimeError(st["message"])
            return st
        time.sleep(0.5)

# 1. Probe & Scout
info = api("POST", "/api/probe", {"input": "/path/to/flight.OSV"})
api("POST", "/api/contact-sheet", {
    "input": "/path/to/flight.OSV", "output": "/tmp/sheet.jpg", "count": 9, "cols": 3, "mode": "360"
})

# 2. Render keyframed normal 4K shot
job = api("POST", "/api/render", {
    "input": "/path/to/flight.OSV", "output": "/tmp/shot1.mp4",
    "mode": "reframe", "res": "4k", "aspect": "16:9", "start": 30.0, "end": 38.0,
    "keyframes": [
        {"time": 30.0, "yaw": -20, "pitch": -10, "fov": 90,  "ease": "smooth"},
        {"time": 38.0, "yaw":  25, "pitch": -15, "fov": 145, "ease": "smooth"}
    ]
})
wait_job(job["id"])
```

---

## 6. Tips & Gotchas for Agents
* **Always scout before rendering:** Generating a 9-frame `/api/contact-sheet` takes ~3 seconds (using the `.LRF` proxy) and prevents blind guesswork on timestamps and yaw angles.
* **Keep `fov` between `80°` and `180°`:** `90°–110°` feels like a standard cinema drone; `130°–175°` with `proj: "ultraview"` creates sweeping wide/action perspectives without rectilinear distortion.
* **H.264 max width is 4096px:** For **8K (`7680×3840`)** or **5.7K** 360° renders, use `"codec": "hevc10"` or `"hevc8"` (the API automatically upgrades `"h264"` to `"hevc10"` if width > 4096).
* **Path escaping:** Pass raw filesystem paths in JSON strings (no shell escaping needed; the server handles spaces and special characters safely).
