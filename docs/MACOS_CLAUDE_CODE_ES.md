# Guía para MacBook Air M4 (macOS Apple Silicon) + Claude Code

Esta guía explica cómo instalar y usar **Avata360 Studio** y su **Agent Skill** de forma **100% nativa en macOS Apple Silicon (M1 / M2 / M3 / M4)** con **Claude Code**, usando aceleración por hardware de Apple (**VideoToolbox** + **OpenGL Core CGL**).

---

## Requisitos Previos en tu MacBook Air M4

1. **Xcode Command Line Tools:**
   ```bash
   xcode-select --install
   ```
2. **Homebrew** (si aún no lo tienes, instálalo desde https://brew.sh):
   ```bash
   /bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"
   ```
3. **Claude Code** instalado (`claude --version`).

---

## Paso 1 — Clonar e instalar Avata360 Studio + la Skill (1 comando)

Abre la **Terminal** en tu MacBook Air M4 y ejecuta:

```bash
git clone https://github.com/DSPROPT/avata360-studio.git ~/avata360-studio
cd ~/avata360-studio
./install-macos.sh
```

Este script hace todo automáticamente:
1. Instala `cmake`, `ninja`, `pkg-config`, `qt` (Qt 6) y `ffmpeg` (con soporte `hevc_videotoolbox` / `h264_videotoolbox`) vía Homebrew.
2. Compila **Avata360 Studio** de forma nativa para tu chip **M4** (`arm64`).
3. Crea el comando global `avata360-studio` en `/opt/homebrew/bin/avata360-studio`.
4. Instala la skill **`avata360-studio`** en `~/.claude/skills/avata360-studio` (y también para Codex, Antigravity y Grok).

---

## Paso 2 — Comprobar que todo funciona en tu M4

Ejecuta esta prueba rápida en la Terminal:

```bash
python3 ~/.claude/skills/avata360-studio/scripts/avata360_client.py health
```

Deberías recibir una respuesta JSON confirmando **`macos-apple-silicon`** y **`videotoolbox`**:

```json
{
  "encoder": "videotoolbox",
  "platform": "macos-apple-silicon",
  "port": 8765,
  "service": "Avata360 Studio Local API",
  "status": "ok",
  "version": "1.2.0"
}
```

También puedes abrir la app de escritorio directamente:
```bash
avata360-studio
```

---

## Paso 3 — Editar tus vuelos `.OSV` desde Claude Code

1. Abre **Claude Code** en la carpeta donde tienes tus archivos `.OSV` / `.LRF` (por ejemplo, tu disco externo o tu carpeta de vídeos):
   ```bash
   cd ~/Movies/Avata360
   claude
   ```
2. Escribe `/skills` dentro de Claude Code para verificar que **`avata360-studio`** aparece disponible.
3. Ahora pídele directamente lo que quieres hacer en español — Claude Code levantará la API local automáticamente, explorará el vuelo con una hoja de contacto 360°, verificará los encuadres visualmente y renderizará en tu M4 usando **Apple VideoToolbox**:

### Ejemplos de Prompts en Español para Claude Code

* **Crear un vídeo normal 4K cinematográfico combinando varios vuelos con música y efectos:**
  > Usa la skill `avata360-studio` para explorar `DJI_0001_D.OSV` y `DJI_0020_D.OSV`. Genera primero las hojas de contacto 360° para encontrar los mejores momentos, elige 4 tomas con movimientos suaves de cámara entre 90° y 165° de FOV, únelas con transiciones suaves, añade la música `musica.mp3`, efectos de sonido whoosh/impact, gradación cinematográfica y títulos, y exporta el resultado final en 4K 16:9.

* **Exportar un vídeo 360° panorámico 8K o 4K listo para YouTube:**
  > Usa la skill `avata360-studio` para exportar `DJI_0001_D.OSV` del segundo 20 al 90 en formato 360° panorámico 8K para YouTube (HEVC 10-bit con metadatos esféricos) guardado como `vuelo_youtube_8k_360.mp4`.

* **Crear un vídeo vertical 9:16 para Instagram Reels / TikTok / Shorts:**
  > Usa la skill `avata360-studio` para analizar `DJI_0001_D.OSV`, selecciona los 15 segundos más espectaculares, marca 3 vistas dinámicas pasando de 85° a 170° de FOV y expórtalo en formato vertical 9:16 1080p con música y gradación vivid.

---

## Opción Avanzada: Usar el PC Ubuntu (RTX 3060) como servidor de render remoto desde tu Mac

Si tienes tus `.OSV` grandes en el PC Linux y quieres editarlos desde Claude Code en tu MacBook Air M4 usando la RTX 3060:

1. En el PC Ubuntu:
   ```bash
   avata360-studio --serve --port 8765
   ```
2. En el MacBook Air M4 (túnel SSH seguro):
   ```bash
   ssh -N -L 8765:127.0.0.1:8765 usuario@IP_DEL_UBUNTU
   ```
3. Abre `claude` en el Mac y pide editar las rutas de los archivos en Ubuntu. `avata360_client.py` detectará el servidor ya activo en `127.0.0.1:8765` automáticamente.

---

## Solución de Problemas en macOS

* **`avata360-studio binary not found`:** Asegúrate de tener `/opt/homebrew/bin` en tu `PATH` (`export PATH="/opt/homebrew/bin:$PATH"` en `~/.zshrc`) o define `export AVATA360_BIN="$HOME/avata360-studio/build/avata360-studio"`.
* **Exportación 8K en macOS:** Usa siempre `"codec": "hevc10"` o `"hevc8"` (`hevc_videotoolbox` soporta 8K 10-bit en M4; H.264 está limitado a 4K).
