#!/usr/bin/env python3
"""Bake approved Essential SVG icons and Vibe glyph shapes into row-RLE A8 masks.

Requires the already-used Pillow and fontTools packages. No SVG runtime or heap
allocation is needed by firmware. Run with the same Python as tools/gen_ui.py.
"""
from __future__ import annotations

import hashlib
import math
import pathlib
import re
import xml.etree.ElementTree as ET

from fontTools.pens.basePen import BasePen
from fontTools.svgLib.path import parse_path
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "components/usbd_ui/generated"
PREVIEW = ROOT / "build-test/native-assets"
SUPERSAMPLE = 4
ICON_SIZE = 48


class FlattenPen(BasePen):
    def __init__(self):
        super().__init__(None)
        self.paths = []
        self.points = []

    def _moveTo(self, p):
        self._endPath()
        self.points = [p]

    def _lineTo(self, p):
        self.points.append(p)

    def _curveToOne(self, a, b, c):
        p = self.points[-1]
        for n in range(1, 33):
            t = n / 32
            q = 1 - t
            self.points.append((q**3*p[0] + 3*q*q*t*a[0] + 3*q*t*t*b[0] + t**3*c[0],
                                q**3*p[1] + 3*q*q*t*a[1] + 3*q*t*t*b[1] + t**3*c[1]))

    def _qCurveToOne(self, a, b):
        p = self.points[-1]
        for n in range(1, 33):
            t = n / 32
            q = 1 - t
            self.points.append((q*q*p[0] + 2*q*t*a[0] + t*t*b[0],
                                q*q*p[1] + 2*q*t*a[1] + t*t*b[1]))

    def _closePath(self):
        if self.points:
            self.points.append(self.points[0])
            self._endPath()

    def _endPath(self):
        if self.points:
            self.paths.append(self.points)
            self.points = []


def svg_mask(source, size, view=32, stroke=1.8, selected=None):
    image = Image.new("L", (size*SUPERSAMPLE, size*SUPERSAMPLE))
    draw = ImageDraw.Draw(image)
    scale = size*SUPERSAMPLE/view

    def segment(a, b, width):
        aa = (a[0]*scale, a[1]*scale)
        bb = (b[0]*scale, b[1]*scale)
        ww = max(1, round(width*scale))
        draw.line([aa, bb], fill=255, width=ww)
        r = width*scale/2
        for x, y in (aa, bb):
            draw.ellipse((x-r, y-r, x+r, y+r), fill=255)

    for node in ET.fromstring("<svg>"+source+"</svg>"):
        if selected and not selected(node):
            continue
        width = float(node.attrib.get("stroke-width", stroke))
        filled = node.attrib.get("fill", "none") != "none" or "signal-node" in node.attrib.get("class", "")
        attrs = node.attrib
        if node.tag == "path":
            pen = FlattenPen()
            parse_path(attrs["d"], pen)
            pen._endPath()
            dash = [float(x) for x in attrs.get("stroke-dasharray", "").replace(",", " ").split()]
            for points in pen.paths:
                if filled and len(points) > 2:
                    draw.polygon([(x*scale, y*scale) for x, y in points], fill=255)
                phase, used = 0, 0.0
                for a, b in zip(points, points[1:]):
                    if not dash:
                        segment(a, b, width)
                        continue
                    length = math.dist(a, b)
                    if not length:
                        continue
                    at = 0.0
                    while at < length-1e-9:
                        take = min(dash[phase]-used, length-at)
                        if phase % 2 == 0:
                            lo, hi = at/length, (at+take)/length
                            segment((a[0]+(b[0]-a[0])*lo, a[1]+(b[1]-a[1])*lo),
                                    (a[0]+(b[0]-a[0])*hi, a[1]+(b[1]-a[1])*hi), width)
                        at += take
                        used += take
                        if used >= dash[phase]-1e-9:
                            phase = (phase+1) % len(dash)
                            used = 0.0
        elif node.tag in ("circle", "ellipse"):
            cx, cy = float(attrs["cx"]), float(attrs["cy"])
            rx = float(attrs.get("r", attrs.get("rx", 0)))
            ry = float(attrs.get("r", attrs.get("ry", 0)))
            inset = 0 if filled else width/2
            box = tuple(v*scale for v in (cx-rx-inset, cy-ry-inset, cx+rx+inset, cy+ry+inset))
            draw.ellipse(box, fill=255 if filled else None, outline=255, width=max(1, round(width*scale)))
        elif node.tag == "rect":
            x, y = float(attrs["x"]), float(attrs["y"])
            w, h = float(attrs["width"]), float(attrs["height"])
            radius = float(attrs.get("rx", 0))
            inset = 0 if filled else width/2
            box = tuple(v*scale for v in (x-inset, y-inset, x+w+inset, y+h+inset))
            draw.rounded_rectangle(box, radius=(radius+inset)*scale, fill=255 if filled else None,
                                   outline=255, width=max(1, round(width*scale)))
        else:
            raise ValueError("Unsupported SVG element: "+node.tag)
    return image.resize((size, size), Image.Resampling.LANCZOS)


def instrument_sources():
    return {
        "display": '<rect x="13" y="17" width="102" height="69" rx="8"/><path d="M44 106h40M64 87v19"/><path class="signal-line" d="M25 68h20l12-24 14 16 13-11h19"/><circle class="signal-node" cx="103" cy="49" r="3"/>',
        "audio": ''.join(f'<path class="instrument-bar {"accent" if i%2 else ""}" d="M{22+i*14} {64-h/2}v{h}"/>' for i,h in enumerate((24,46,76,104,74,44,24))),
        "camera": '<rect x="13" y="29" width="102" height="77" rx="15"/><path d="m37 29 8-14h38l8 14"/><circle cx="64" cy="67" r="25"/><circle class="lens-iris" cx="64" cy="67" r="13"/><circle class="signal-node" cx="103" cy="43" r="3"/>',
        "input": '<path d="m42 19 52 45-32 4-13 36z"/><path class="pointer-trail" d="M23 49h-9M26 67l-12 6M32 87l-6 8"/>',
        "network": '<path d="M11 43a83 83 0 0 1 106 0"/><path d="M28 64a56 56 0 0 1 72 0"/><path d="M46 85a28 28 0 0 1 36 0"/><circle class="signal-node" cx="64" cy="106" r="4"/>'
    }


def row_rle(image):
    w, h = image.size
    raw = bytes(image.tobytes())
    offsets, data = [], bytearray()
    for y in range(h):
        offsets.append(len(data))
        row = raw[y*w:(y+1)*w]
        x = 0
        while x < w:
            end = x+1
            while end < w and row[end] == row[x] and end-x < 255:
                end += 1
            data.extend((end-x, row[x]))
            x = end
    offsets.append(len(data))
    assert len(data) < 65536
    return offsets, data


def emit(assets):
    preamble = "// SPDX-License-Identifier: Apache-2.0\n/* Generated by tools/gen_essential_assets.py. Do not edit. */\n"
    h = preamble+'''#pragma once
#include <stdint.h>
typedef struct {
    const char *name;
    uint16_t width, height;
    const uint16_t *rows;
    const uint8_t *rle;
} usbd_icon_asset_t;
extern const usbd_icon_asset_t usbd_icon_assets[];
extern const unsigned usbd_icon_asset_count;
'''
    c = [preamble, '#include "usbd_icons_data.h"\n']
    total = 0
    for i, (_, image) in enumerate(assets):
        rows, data = row_rle(image)
        total += len(data)+2*len(rows)
        c.append(f"static const uint16_t rows_{i}[] = {{"+','.join(map(str, rows))+"};\n")
        c.append(f"static const uint8_t pixels_{i}[] = {{\n")
        for pos in range(0, len(data), 32):
            c.append("    "+','.join(map(str, data[pos:pos+32]))+",\n")
        c.append("};\n")
    c.append("const usbd_icon_asset_t usbd_icon_assets[] = {\n")
    for i, (name, image) in enumerate(assets):
        c.append(f'    {{"{name}", {image.width}, {image.height}, rows_{i}, pixels_{i}}},\n')
    c.append("};\nconst unsigned usbd_icon_asset_count = sizeof(usbd_icon_assets)/sizeof(usbd_icon_assets[0]);\n")
    (OUT/"usbd_icons_data.h").write_text(h)
    (OUT/"usbd_icons_data.c").write_text(''.join(c))
    print(f"{len(assets)} masks, {total:,} flash bytes of RLE + row indices")


def main():
    source = (ROOT/"design/redesign/essential.js").read_text()
    block = source.split("const paths = {", 1)[1].split("\n};", 1)[0]
    icons = re.findall(r"\b([A-Za-z]\w*):'((?:\\.|[^'\\])*)'", block)
    assets = [(name, svg_mask(svg, ICON_SIZE)) for name, svg in icons]
    assert len(assets) >= 45
    for name, file in (("help", "help-32-white.png"), ("language", "globe-38-cream.png")):
        assets.append((name, Image.open(ROOT/"design/redesign/vibe/icons"/file).convert("RGBA").getchannel("A").resize((ICON_SIZE, ICON_SIZE), Image.Resampling.LANCZOS)))
    accent_classes = {"signal-line", "signal-node", "pointer-trail", "lens-iris", "accent"}
    for name, svg in instrument_sources().items():
        for layer in ("base", "accent"):
            def selected(node, layer=layer):
                accent = bool(accent_classes & set(node.attrib.get("class", "").split()))
                return accent == (layer == "accent")
            assets.append((f"instrument-{name}-{layer}", svg_mask(svg, 128, 128, 2.4, selected)))
    OUT.mkdir(exist_ok=True)
    PREVIEW.mkdir(parents=True, exist_ok=True)
    for name, image in assets:
        image.save(PREVIEW/(name+".png"))
    emit(assets)
    print("Source SHA256", hashlib.sha256(source.encode()).hexdigest())


if __name__ == "__main__":
    main()
