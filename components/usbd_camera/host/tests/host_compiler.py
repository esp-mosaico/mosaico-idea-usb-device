"""Select a host compiler with a current sanitizer runtime; honor CC."""
import os
from pathlib import Path
import shutil
import subprocess
import sys


def host_cc():
    sdk_flags = []
    if sys.platform == "darwin":
        sdk = os.environ.get("SDKROOT") or subprocess.check_output(
            ["xcrun", "--show-sdk-path"], text=True
        ).strip()
        sdk_flags = ["-isysroot", sdk]
        candidates = (
            "/opt/homebrew/opt/llvm/bin/clang",
            "/usr/local/opt/llvm/bin/clang",
            str(Path.home() / ".swiftly/bin/clang"),
        )
    else:
        candidates = ("clang", "cc")
    compiler = os.environ.get("CC")
    if compiler:
        return [compiler, *sdk_flags]
    for candidate in candidates:
        if shutil.which(candidate):
            return [candidate, *sdk_flags]
    return ["cc", *sdk_flags]
