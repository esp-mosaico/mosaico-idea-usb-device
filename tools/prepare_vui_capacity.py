#!/usr/bin/env python3
"""Adapt the shared Vibe list capacity in a private build copy only."""
import argparse
import hashlib
from pathlib import Path
import re


SOURCE_SHA256 = "e8b58f9bee904bd63474ca99e3c0e6345e16de256fe7acb15c9490ed96313391"
ASSETS_SHA256 = "9b5c4edc86bb3e93207ad266ce90ef4e00459ca06d63256ff9c3b7b5cf3981a0"
ANCHOR = "#define ROWS 16"


def verify_assets(assets: bytes) -> None:
    if hashlib.sha256(assets).hexdigest() != ASSETS_SHA256:
        raise ValueError("Vibe UI asset bundle changed; review the pinned resource checksum")


def prepare(source: bytes, header: str) -> str:
    if hashlib.sha256(source).hexdigest() != SOURCE_SHA256:
        raise ValueError("Vibe renderer changed; review the PORT list-capacity adaptation")
    matches = re.findall(r"^#define USBD_APS (\d+)\b", header, re.M)
    if len(matches) != 1 or not 1 <= int(matches[0]) <= 64:
        raise ValueError("USBD_APS must specify one bounded network capacity")
    text = source.decode()
    if text.count(ANCHOR + "\n") != 1:
        raise ValueError("Vibe list-capacity anchor is not unique")
    capacity = max(16, int(matches[0]))
    return ("/* Generated build copy: only the list capacity differs from Vibe. */\n" +
            text.replace(ANCHOR + "\n", f"#define ROWS {capacity}\n", 1))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--assets", type=Path)
    parser.add_argument("--capacity-header", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.assets is not None:
            verify_assets(args.assets.read_bytes())
        generated = prepare(args.source.read_bytes(), args.capacity_header.read_text())
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != generated:
        args.output.write_text(generated)


if __name__ == "__main__":
    main()
