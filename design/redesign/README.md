# PORT Essential reference

The selected A / Essential design is `essential.html`, a standalone 480 × 480
HTML/CSS/JavaScript reference. `index.html` forwards to it. The retired five-way
comparison and the original frame renderer are removed; shared styles, fonts
and vocabulary still used by Essential or the native UI remain.

## Open

From the PORT project root:

```sh
python3 -m http.server 8791 --bind 127.0.0.1
```

Open <http://127.0.0.1:8791/design/redesign/essential.html>.
Serve the project root so `ui/fonts` is available. No package installation or
browser build step is required.

## Sources and behavior

- `essential.html`, `essential.css`, `essential.js`: current pages, sheets,
  simulated host/radio states and pointer interactions. `styles.css` supplies
  shared device primitives and typography.
- `essential-input.mjs`: validates the nine chosen shortcut IDs, swapping and
  insertion order. Layout, input tab and committed actions use the versioned
  `port.essential.input.v1` localStorage key. Reset simulation preserves them;
  an unfinished editor is discarded on reload.
- `essential-help.mjs`: bilingual symptom guides, also consumed by
  `tools/gen_essential_help.mjs` for the native UI.
- `vibe-wifi.mjs`, `vibe-wifi.css`: Vibe layout adapter; asset provenance is in
  [vibe/README.md](vibe/README.md). Native integration is documented separately
  in [VIBE_WIFI.md](../../components/port_ui/VIBE_WIFI.md).
- `../strings.mjs`, `../glyphs.mjs`: shared native vocabulary. `../export.mjs`
  streams it directly to `tools/gen_ui.py` without a rendered-frame directory.
  Font regeneration is documented in
  [ESSENTIAL-SUBSETS.md](../../ui/fonts/ESSENTIAL-SUBSETS.md).

Back/AI closes a sheet before returning to the parent; returning Home preserves
the selected USB mode. Active mode changes, USB Pause, Forget and destructive
local edits retain their confirmations. Editing shortcuts sends no keys.
Local camera preview selection is independent of the computer feed. Wi-Fi joins
retain their caller, cancellation and saved-password recovery behavior.

## Verification boundary

All connections, pictures, credentials and host activity in this reference are
local simulations. It calls no board APIs. Only input preferences persist;
connection state and credentials do not. Keyboard `A` simulates AI outside text
entry and `Esc` closes a sheet. Reduced-motion preferences are respected.

The native C implementation and its pointer/AI journeys are the active firmware
regression surface; see [Verification](../../README.md#verification). Browser
studies do not establish hardware touch, radio or USB behavior. The device keeps
a 60-pixel corner mask, 24-pixel primary labels, 20-pixel secondary text,
59-pixel primary touch targets and 44-pixel header actions. Vibe's dense keyboard
retains its 42 × 50 keys and needs physical-touch review.
