# Essential Chinese font subsets

`NotoSansSC-PortRegular.otf`, `NotoSansSC-PortMedium.otf` and
`NotoSansSC-PortBold.otf` are static 400, 500 and 700 weight subsets of Noto Sans SC.
They retain all previously shipped characters
and cover the approved Essential prototype plus native UI literals. The font
data is OpenType with TrueType outlines; the established `.otf` filenames remain
stable for the web reference and glyph baker.

Native Essential label styles use the same Inter primary face as the approved
web reference (`MosaicoText.ttf`), with Noto SC Medium for title/control fallback
and Noto SC Regular for body text. The legacy Bold subset remains available for
existing consumers. Label sizes are retained; the former Archivo Expanded face
is not substituted for Inter.

Generate them before running `tools/gen_ui.py` whenever native UI text changes:

```sh
python3.13 tools/subset_essential_fonts.py --chunk-dir /path/to/noto/font/assets
# Or use a complete variable font from the official Noto / Google Fonts source:
python3.13 tools/subset_essential_fonts.py --variable-font /path/to/NotoSansSC.ttf
```

The first generation used the variable WOFF2 unicode chunks of Noto Sans SC
published by Google Fonts (`noto-sans-sc-*-wght-normal-*.woff2`).
Source filenames, SHA-256 digests, selected corpus, exact character coverage and
output digests are recorded in ignored
`build-test/native-assets/font-subset-report.json`. No complete font or downloaded
source is included in the firmware repository. Normal firmware builds use these
committed subset fonts and do not need the original chunks.

Command `⌘` and Shift `⇧` use their Noto glyphs. Noto SC's distributed chunks omit
the Mac Control up-caret `⌃` (U+2303), so the subset maps it to the font's visually
equivalent ASCII caret glyph. Other missing source characters are a generation
error rather than silently being dropped. The glyph baker must include modifier
symbols in its Latin-extra character set to rasterize their fallback glyphs.

Noto's existing SIL Open Font License notice remains in `OFL-NotoSansSC.txt`.

The raster baker keeps the complete corpus at the 22/24/26/28px control and
20px body styles. Fixed instrument styles bake only the Chinese words actually
used at those sizes; unused 20px display and legacy 24px password glyphs are
omitted. Font IDs, advances, metrics and retained glyph pixels stay identical.
This reduces A8 payload from 4,332,666 to 1,949,729 bytes. Because this project
mirrors its firmware image for PSRAM XIP, it also recovers about 2.3 MiB of
runtime PSRAM without moving text rendering to an internal-memory font engine.
The before/after native simulator comparison covers 124 Chinese/English frames
and is pixel-identical (`build-test/essential-firmware/font-pixel-prune-result.json`).
