#!/usr/bin/env python3
"""Build static Noto SC 400/500/700 subsets for the approved Essential vocabulary.

Input may be one complete NotoSansSC variable font or a local Google Fonts
unicode-chunk directory. Full source fonts stay outside the source tree.
The source subset fonts are intentionally self-contained build inputs: ordinary
firmware builds do not need to rerun this tool or resolve the original chunks.

Example:
  python3.13 tools/subset_essential_fonts.py --chunk-dir /path/to/font/assets
  python3.13 tools/subset_essential_fonts.py --variable-font /path/to/NotoSansSC.ttf
"""
from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import tempfile

from fontTools.merge import Merger
from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

ROOT = pathlib.Path(__file__).resolve().parent.parent
FONT_DIR = ROOT / "ui/fonts"
REPORT_DIR = ROOT / "build-test/native-assets"
# The native painter performs glyph placement and kerning itself. Unicode CJK
# does not need shaping; keeping per-chunk layout tables would prevent merging.
DROP_TABLES = ["GSUB", "GPOS", "GDEF", "BASE", "STAT", "MATH"]
SYMBOLS = "⌘⌃⇧↑↓→←↗−·…×–—›‹°•，。：；！？、（）"
FEATURE_TERMS = "按症状排障 快捷键自选与排序"


def vocabulary():
    paths = [ROOT/"design/redesign/essential.js", ROOT/"design/redesign/essential-help.mjs",
             ROOT/"design/strings.mjs"]
    paths += sorted((ROOT/"components/usbd_ui/src").glob("*.c"))
    help_data = ROOT/"components/usbd_ui/generated/usbd_help_data.c"
    if help_data.exists():
        paths.append(help_data)
    chars = set(range(0x20, 0x7f)) | {ord(c) for c in SYMBOLS+FEATURE_TERMS}
    for path in paths:
        chars |= {ord(c) for c in path.read_text() if ord(c) > 127}
    # Preserve already-shipped native vocabulary even if an old page is no longer
    # included in today's prototype. This also makes reruns safe for old assets.
    for name in ("NotoSansSC-PortRegular.otf", "NotoSansSC-PortMedium.otf", "NotoSansSC-PortBold.otf"):
        if (FONT_DIR/name).exists():
            chars.update(TTFont(FONT_DIR/name).getBestCmap())
    return chars, paths


def make_subset(font, unicodes):
    options = Options()
    options.drop_tables += DROP_TABLES
    options.recalc_timestamp = False
    subset = Subsetter(options=options)
    subset.populate(unicodes=unicodes)
    subset.subset(font)
    return font


def source_selection(paths, wanted):
    coverage = {path: set(TTFont(path).getBestCmap()) for path in paths}
    all_codes = set().union(*coverage.values())
    # U+2303 is the Mac Control up-caret. Noto SC's Google subsets omit it but
    # include the visually equivalent ASCII caret, which is retained explicitly.
    aliases = {0x2303: 0x005e}
    missing = wanted-all_codes-aliases.keys()
    if missing:
        raise RuntimeError("Source fonts miss: "+" ".join(f"U+{cp:04X} {chr(cp)}" for cp in sorted(missing)))
    remaining = wanted & all_codes
    selected = []
    while remaining:
        path = max(paths, key=lambda p: len(coverage[p] & remaining))
        keep = coverage[path] & remaining
        if not keep:
            raise RuntimeError("Cannot cover remaining glyphs")
        selected.append((path, keep))
        remaining -= keep
    return selected, {a:b for a,b in aliases.items() if a in wanted and a not in all_codes}


def build_weight(selected, wanted, aliases, weight, out):
    with tempfile.TemporaryDirectory(prefix="port-noto-subset-") as temp:
        pieces = []
        for index, (path, keep) in enumerate(selected):
            font = TTFont(path, recalcTimestamp=False)
            if "fvar" not in font or "wght" not in [axis.axisTag for axis in font["fvar"].axes]:
                raise RuntimeError(f"Expected a variable weight font: {path}")
            font = instantiateVariableFont(font, {"wght": weight}, inplace=True)
            font = make_subset(font, keep)
            font.flavor = None
            font.recalcTimestamp = False
            target = pathlib.Path(temp)/f"chunk-{index}.ttf"
            font.save(target)
            pieces.append(str(target))
        font = Merger().merge(pieces)
        font = make_subset(font, wanted | set(aliases.values()))
        for table in font["cmap"].tables:
            if table.isUnicode():
                for target, source in aliases.items():
                    if source in table.cmap:
                        table.cmap[target] = table.cmap[source]
        style = "Bold" if weight >= 600 else "Medium" if weight >= 500 else "Regular"
        family = "PORT Noto Sans SC"
        values = {1:family, 2:style, 3:f"{family};Essential;{style}", 4:family+" "+style,
                  6:"PORTNotoSansSC-"+style, 16:family, 17:style}
        for name_id, value in values.items():
            for platform, encoding, language in ((3, 1, 0x409), (1, 0, 0)):
                font["name"].setName(value, name_id, platform, encoding, language)
        font["OS/2"].usWeightClass = weight
        font["OS/2"].fsSelection &= ~((1 << 0) | (1 << 5) | (1 << 6))
        if weight >= 600:
            font["OS/2"].fsSelection |= (1 << 5)
        elif weight == 400:
            font["OS/2"].fsSelection |= (1 << 6)
        font["head"].macStyle = 1 if weight >= 600 else 0
        font.recalcTimestamp = False
        font.flavor = None
        missing = wanted-set(font.getBestCmap())
        if missing:
            raise RuntimeError("Merged font misses "+str(missing))
        font.save(out)
    result = TTFont(out)
    return {"file":str(out.relative_to(ROOT)), "weight":weight, "characters":len(result.getBestCmap()),
            "bytes":out.stat().st_size, "sha256":hashlib.sha256(out.read_bytes()).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--chunk-dir", type=pathlib.Path)
    source.add_argument("--variable-font", type=pathlib.Path)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    paths = [args.variable_font] if args.variable_font else sorted(args.chunk_dir.glob("noto-sans-sc-*-wght-normal-*.woff2"))
    if not paths:
        parser.error("No Noto SC variable font inputs found")
    wanted, corpus = vocabulary()
    selected, aliases = source_selection(paths, wanted)
    print(f"Required {len(wanted)} characters, including {sum(0x2e80 <= c <= 0x9fff for c in wanted)} CJK/punctuation; {len(selected)} source pieces")
    REPORT_DIR.mkdir(parents=True, exist_ok=True)
    report = {"source_kind":"Noto Sans SC variable unicode chunks" if args.chunk_dir else "Noto Sans SC variable font",
              "sources":[{"file":p.name,"sha256":hashlib.sha256(p.read_bytes()).hexdigest(),"assigned_characters":len(c)} for p,c in selected],
              "corpus":[str(p.relative_to(ROOT)) for p in corpus],
              "characters":[f"U+{c:04X}" for c in sorted(wanted)],
              "aliases":{f"U+{a:04X}":f"U+{b:04X}" for a,b in aliases.items()},
              "missing":[]}
    if not args.dry_run:
        report["outputs"] = [build_weight(selected, wanted, aliases, weight, FONT_DIR/name) for weight,name in
                             ((400,"NotoSansSC-PortRegular.otf"),(500,"NotoSansSC-PortMedium.otf"),
                              (700,"NotoSansSC-PortBold.otf"))]
        print(json.dumps(report["outputs"], indent=2))
    (REPORT_DIR/"font-subset-report.json").write_text(json.dumps(report,ensure_ascii=False,indent=2)+"\n")


if __name__ == "__main__":
    main()
