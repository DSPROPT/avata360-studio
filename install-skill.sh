#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SKILL_SRC="$SCRIPT_DIR/skills/avata360-studio"

if [[ ! -f "$SKILL_SRC/SKILL.md" ]]; then
    echo "Error: skill source not found at $SKILL_SRC" >&2
    exit 1
fi

chmod +x "$SKILL_SRC/scripts/avata360_client.py"

TARGETS=(
    "$HOME/.gemini/config/skills/avata360-studio"  # Antigravity (global)
    "$HOME/.agents/skills/avata360-studio"         # Universal / OpenAI Codex / OpenSkills
    "$HOME/.claude/skills/avata360-studio"         # Claude Code
    "$HOME/.codex/skills/avata360-studio"          # OpenAI Codex CLI
    "$HOME/.grok/skills/avata360-studio"           # Grok / xAI CLI
)

echo "=== Installing Avata360 Studio Agent Skill ==="
for dest in "${TARGETS[@]}"; do
    mkdir -p "$(dirname "$dest")"
    rm -rf "$dest"
    ln -s "$SKILL_SRC" "$dest"
    echo "  Linked: $dest -> $SKILL_SRC"
done

echo ""
echo "Skill installed! Antigravity, Claude Code, Codex, and Grok can now discover 'avata360-studio'."
echo "Other users can also install directly from GitHub via:"
echo "  npx skills add DSPROPT/avata360-studio"
