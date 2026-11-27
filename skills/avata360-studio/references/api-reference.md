# Avata360 Studio — Local API Reference

Base URL: `http://127.0.0.1:8765` (start with `avata360-studio --serve --port 8765`, or auto-started by `scripts/avata360_client.py`).

---

## `POST /api/render` Payload

### 360° Panoramic YouTube Export
```json
{
  "input": "/abs/path/flight.OSV",
  "output": "/abs/path/out_360_8k.mp4",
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
- `res`: `"8k"` (`7680×3840`), `"5.7k"` (`5760×2880`), `"4k"` (`3840×1920`).
- `codec`: `"hevc10"` (10-bit NVENC), `"hevc8"`, `"h264"` (max width 4096), `"x265"`.
- `grade`: `""`, `"cinematic"`, `"vivid"`, `"warm"`.
- Set `"injectSpatial360": false` when rendering intermediate 360° clips that will be joined via `/api/compose` (set `true` on the final `/api/compose` call).

### Normal Keyframed Reframe Export (80°–180° FOV)
```json
{
  "input": "/abs/path/flight.OSV",
  "output": "/abs/path/shot1_4k.mp4",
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
    { "time": 91.0, "yaw": -25, "pitch": -10, "roll": 0, "fov": 90,  "ease": "smooth", "label": "Open" },
    { "time": 94.5, "yaw":   5, "pitch": -15, "roll": 0, "fov": 120, "ease": "smooth", "label": "Mid" },
    { "time": 98.0, "yaw":  28, "pitch": -18, "roll": 0, "fov": 150, "ease": "smooth", "label": "Wide" }
  ]
}
```
- `res`: `"4k"` or `"1080p"`; `aspect`: `"16:9"` or `"9:16"`.
- `proj`: `"ultraview"` (recommended for 80°–180°), `"rect"`, `"stereo"`.
- `ease`: `"smooth"` (quintic ease-in-out), `"linear"`, `"hold"`.
- Alternatively load saved keyframes via `"viewsJson": "/abs/path/flight.avata360.json"`.

---

## `POST /api/compose` Payload

Joins multiple clips with smooth transitions, background music, procedural/file SFX, color grade, and branded title overlays:

```json
{
  "output": "/abs/path/final_edit.mp4",
  "clips": [
    { "path": "/tmp/shot1.mp4", "transition": "smoothleft", "transitionDur": 0.8 },
    { "path": "/tmp/shot2.mp4", "transition": "fade",       "transitionDur": 0.8 },
    { "path": "/tmp/shot3.mp4" }
  ],
  "bgm": {
    "path": "/abs/path/music.mp3",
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
      "text": "MAIN HERO TITLE",
      "subtitle": "LOCATION  •  AERIAL 360",
      "start": 0.8,
      "duration": 4.2,
      "position": "center",
      "accent": "0x38bdf8"
    },
    {
      "text": "SCENE LOWER THIRD",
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

### Reference Values
- **Transitions:** `"fade"` (smooth cross-dissolve — `"dissolve"` & `"crossfade"` alias here), `"smoothleft"`, `"smoothright"`, `"smoothup"`, `"smoothdown"`, `"wipeleft"`, `"wiperight"`, `"circleopen"`, `"radial"`, `"pixeldissolve"`.
- **SFX timing math:** For clips `d_0, d_1, ...` and transitions `t_0, t_1, ...`, transition `i` starts at `sum(d_0..d_i) - sum(t_0..t_i)`. Place `"whoosh"` ~0.25s early, `"impact"` on the cut, and `"riser"` ~1.5s early.
- **Built-in SFX `type`:** `"whoosh"` (0.75s), `"riser"` (1.8s), `"impact"` (1.1s), `"shimmer"` (1.4s).
- **Grades:** `""`, `"cinematic"`, `"vivid"`, `"teal_orange"`.
- **Title `position`:** `"center"` (hero title card) or `"lower_left"` (branded accent bar + lower-third).

---

## `POST /api/project/save` & `POST /api/project/load`
```json
{
  "path": "/abs/path/flight.avata360.json",
  "trimIn": 90.0,
  "trimOut": 100.0,
  "stab": "world",
  "proj": "ultraview",
  "keyframes": [
    { "time": 90.0, "yaw": -20, "pitch": -10, "roll": 0, "fov": 90, "ease": "smooth", "label": "Start" }
  ]
}
```

## Job Control
- `GET /api/jobs` — list all jobs
- `GET /api/jobs/{id}` — status (`running` | `done` | `error` | `cancelled`), `percent`, `fps`, `etaSec`, `output`
- `DELETE /api/jobs/{id}` — cancel a running job
