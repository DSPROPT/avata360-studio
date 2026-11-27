---
name: avata360-studio
description: >-
  Edit, preview, scout, keyframe, grade, add music/SFX/titles, and render DJI Avata 360
  (.OSV and .LRF) 360-degree drone videos into YouTube 8K/5.7K/4K 360° panoramic MP4s or
  normal 4K/1080p (16:9 or 9:16) reframed MP4s with 80°–180° FOV via the Avata360 Studio
  Local API on Linux and macOS (Apple Silicon). Use whenever the user asks to work with .OSV/.LRF files, edit a 360
  drone flight, reframe camera views, or export 360°/normal video without DJI Studio.
---

# Avata360 Studio — 360° Video Editing Skill

Control **Avata360 Studio**'s local HTTP+JSON API (`http://127.0.0.1:8765`) using the bundled zero-dependency Python helper [avata360_client.py](./scripts/avata360_client.py), which automatically starts `avata360-studio --serve` if it is not already running.

For complete JSON schemas, transition names, color grades, and procedural SFX options, read [api-reference.md](./references/api-reference.md).

## Standard 5-Step Editing Workflow

Always follow this loop — **never guess timestamps or camera angles blindly**:

### 1. Probe the `.OSV` File(s)
```bash
python3 scripts/avata360_client.py probe "/path/to/flight.OSV"
```
Verify `durationSec`, `fps`, `companionLrf`, and `calibration.valid`.

### 2. Scout the Entire Flight Visually (Contact Sheet)
```bash
python3 scripts/avata360_client.py scout "/path/to/flight.OSV" /tmp/flight_sheet.jpg --count 9 --cols 3
```
**Open and inspect `/tmp/flight_sheet.jpg`.** Each tile displays:
- Timestamp & altitude (`#N MM:SS (t=XX.Xs) 120m`)
- Yellow **yaw-angle ticks (`-135, -90, -45, 0, 45, 90, 135`)** along the bottom edge so you can read the exact `yaw` toward any landmark.

### 3. Verify Key Camera Angles Before Rendering
```bash
python3 scripts/avata360_client.py snap "/path/to/flight.OSV" /tmp/snap.jpg \
  --time 95.0 --yaw 15 --pitch -14 --fov 120 --proj ultraview
```
Inspect `/tmp/snap.jpg` to confirm framing.
- **FOV (`80`–`180`):** `85–100` = natural cinema drone, `115–135` = wide action, `150–180` = dramatic ultra-wide.
- **Projection (`--proj`):** Use `ultraview` (auto-blends rectilinear at 80° into conformal stereographic up to 180°).
- **Stabilization (`--stab`):** `world` (horizon flat + north-locked, default), `follow` (horizon flat + follows drone yaw), or `raw` (FPV).

### 4. Render Clips (360° Panoramic or Keyframed Normal MP4)
Write a JSON payload and run `render` (blocks and prints live progress until done):
```bash
python3 scripts/avata360_client.py render /tmp/render_job.json
```
- **YouTube 360° MP4:** `"mode": "360"`, `"res": "8k" | "5.7k" | "4k"`, `"codec": "hevc10"`, `"injectSpatial360": true` (set `false` on intermediate clips if you will merge them in Step 5).
- **Normal Reframed MP4:** `"mode": "reframe"`, `"res": "4k" | "1080p"`, `"aspect": "16:9" | "9:16"`, with `"keyframes": [{"time": ..., "yaw": ..., "pitch": ..., "fov": ..., "ease": "smooth"}]`.
- To save editable keyframes that also open in the desktop GUI, use `save-project` (`<video>.avata360.json`).

### 5. Compose Multi-Clip Edit (Music, SFX, Transitions, Grade, Titles) & Verify
```bash
python3 scripts/avata360_client.py compose /tmp/compose_job.json
```
- **Transitions:** Prefer `"fade"` (smooth cross-dissolve), `"smoothleft"`, `"smoothright"`, `"wipeleft"`. (`"dissolve"` maps to smooth `"fade"`; use `"pixeldissolve"` only if grainy dither is explicitly wanted.)
- **Audio & SFX:** Pass background music in `"bgm"` and time built-in procedural SFX (`"whoosh"`, `"riser"`, `"impact"`, `"shimmer"`) or custom audio files in `"sfx"`.
- **Mandatory Visual Check:** Before replying to the user, extract 2–4 frames from the final MP4 with `ffmpeg` (including at least one mid-transition frame) and inspect them visually, plus verify streams with `ffprobe` (confirm `Spherical Mapping: equirectangular` for 360° exports).

## Troubleshooting
- If `avata360-studio` is not on `PATH`, set `AVATA360_BIN=/path/to/avata360-studio` or install from https://github.com/DSPROPT/avata360-studio.
- Use `hevc10` or `hevc8` for 5.7K/8K exports (H.264 NVENC max width is 4096px).
