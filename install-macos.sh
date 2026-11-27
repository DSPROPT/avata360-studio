#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "=== Avata360 Studio — macOS Apple Silicon (M1/M2/M3/M4) Installer ==="

if ! command -v brew >/dev/null 2>&1; then
    echo "Error: Homebrew is required. Install it from https://brew.sh first." >&2
    exit 1
fi

if [[ "${1:-}" != "--skip-deps" ]]; then
    echo "[1/4] Installing dependencies via Homebrew (cmake, ninja, pkg-config, qt, ffmpeg)..."
    brew install cmake ninja pkg-config qt ffmpeg
else
    echo "[1/4] Skipping Homebrew dependencies (--skip-deps)."
fi

QT_PREFIX="$(brew --prefix qt)"
FFMPEG_PREFIX="$(brew --prefix ffmpeg)"
export CMAKE_PREFIX_PATH="$QT_PREFIX:${CMAKE_PREFIX_PATH:-}"
export PKG_CONFIG_PATH="$FFMPEG_PREFIX/lib/pkgconfig:${PKG_CONFIG_PATH:-}"

echo "[2/4] Configuring & building Avata360 Studio (Apple Silicon + VideoToolbox + CGL)..."
cmake -S "$SCRIPT_DIR" -B "$SCRIPT_DIR/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$SCRIPT_DIR/build" -j"$(sysctl -n hw.ncpu)"

echo "[3/4] Installing CLI symlink..."
if [[ -d "/opt/homebrew/bin" && -w "/opt/homebrew/bin" ]]; then
    ln -sf "$SCRIPT_DIR/build/avata360-studio" "/opt/homebrew/bin/avata360-studio"
    echo "  Linked: /opt/homebrew/bin/avata360-studio"
fi
mkdir -p "$HOME/.local/bin"
ln -sf "$SCRIPT_DIR/build/avata360-studio" "$HOME/.local/bin/avata360-studio"
echo "  Linked: $HOME/.local/bin/avata360-studio"

echo "[4/4] Installing AI Agent Skill for Claude Code, Codex, Antigravity & Grok..."
"$SCRIPT_DIR/install-skill.sh"

echo ""
echo "Done! Launch Avata360 Studio natively on Apple Silicon:"
echo "  avata360-studio"
echo "  avata360-studio --serve --port 8765"
