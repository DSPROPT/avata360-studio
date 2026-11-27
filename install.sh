#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "=== Avata360 Studio — Ubuntu Installer ==="

if [[ "${1:-}" != "--skip-deps" ]]; then
    echo "[1/4] Installing Ubuntu build & runtime dependencies (requires sudo)..."
    sudo apt-get update
    sudo apt-get install -y \
        build-essential cmake ninja-build pkg-config \
        qt6-base-dev libgl1-mesa-dev libegl1-mesa-dev \
        libavformat-dev libavcodec-dev libavutil-dev libswscale-dev \
        ffmpeg
else
    echo "[1/4] Skipping apt dependencies (--skip-deps)."
fi

echo "[2/4] Configuring & building Avata360 Studio..."
cmake -S "$SCRIPT_DIR" -B "$SCRIPT_DIR/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$SCRIPT_DIR/build" -j"$(nproc)"

echo "[3/4] Installing CLI symlink (~/.local/bin/avata360-studio)..."
mkdir -p "$HOME/.local/bin"
ln -sf "$SCRIPT_DIR/build/avata360-studio" "$HOME/.local/bin/avata360-studio"

echo "[4/4] Installing Ubuntu Applications menu launcher..."
mkdir -p "$HOME/.local/share/applications"
cat > "$HOME/.local/share/applications/avata360-studio.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Avata360 Studio
Comment=Native Linux DJI Avata 360 Viewer, Reframer, Local Agent API & YouTube 8K/4K Exporter
Exec=$SCRIPT_DIR/build/avata360-studio %f
Icon=$SCRIPT_DIR/assets/avata360-studio.svg
Terminal=false
Categories=AudioVideo;Video;AudioVideoEditing;
MimeType=video/mp4;application/octet-stream;
StartupWMClass=avata360-studio
EOF

command -v update-desktop-database >/dev/null 2>&1 && \
    update-desktop-database "$HOME/.local/share/applications" || true

echo ""
echo "Done! Launch 'Avata360 Studio' from your Applications menu, or run:"
echo "  $HOME/.local/bin/avata360-studio"
echo "  $HOME/.local/bin/avata360-studio --serve --port 8765"
