# Installing & Reusing `esp-mosaico-usb-device-kit`

This skill is packaged directly inside the open-source `usb-device` repository
using the cross-agent **Agent Skills** layout (`.agents/skills/esp-mosaico-usb-device-kit/`
plus a relative symlink at `.claude/skills/esp-mosaico-usb-device-kit`), with
zero machine-specific paths.

## Option A: Repo-local auto-discovery (zero setup)

When you clone this repository and open it in a compatible coding agent, the
skill is discovered automatically:

| Agent / IDE | Repo-local path | Global user path |
| --- | --- | --- |
| Google Antigravity | `.agents/skills/esp-mosaico-usb-device-kit/` | `~/.gemini/config/skills/` |
| Codex | `.agents/skills/esp-mosaico-usb-device-kit/` | `~/.agents/skills/` |
| Cursor | `.agents/skills/esp-mosaico-usb-device-kit/` | `~/.agents/skills/` or `~/.cursor/skills/` |
| Claude Code | `.claude/skills/esp-mosaico-usb-device-kit/` (included symlink) | `~/.claude/skills/` |

## Option B: Reuse this skill in another project

Install directly with the universal Agent Skills CLI from GitHub:

```bash
npx skills add esp-mosaico/mosaico-idea-usb-device --skill esp-mosaico-usb-device-kit
```

Or clone [esp-mosaico/mosaico-idea-usb-device](https://github.com/esp-mosaico/mosaico-idea-usb-device) and copy/symlink the skill folder into your **other** ESP-Mosaico / ESP32-S31 repository:

```bash
git clone https://github.com/esp-mosaico/mosaico-idea-usb-device.git
USB_DEVICE_REPO="$(pwd)/mosaico-idea-usb-device"
SRC="$USB_DEVICE_REPO/.agents/skills/esp-mosaico-usb-device-kit"

# Example 1: Add to another project's repo-local skills
mkdir -p /path/to/my-new-app/.agents/skills
cp -R "$SRC" /path/to/my-new-app/.agents/skills/

# Example 2: Symlink into global user skills (Antigravity / Codex / Claude Code)
for dir in "$HOME/.gemini/config/skills" "$HOME/.agents/skills" "$HOME/.claude/skills"; do
  mkdir -p "$dir"
  ln -sfn "$SRC" "$dir/esp-mosaico-usb-device-kit"
done
```

### Exporting components from a standalone skill copy

When `scripts/export_components.py` runs from inside a cloned `usb-device`
repository (including through a symlink), it automatically locates
`components/` and `tools/`.

If you copied the skill directory standalone without the surrounding
`usb-device` repo, pass `--source-repo` (or set `ESP_MOSAICO_USB_DEVICE_REPO`):

```bash
python3 scripts/export_components.py \
  --source-repo /path/to/usb-device \
  --recipe usb-device \
  --target /path/to/my-new-app
```
