#!/usr/bin/env python3
"""Focused actual LittleFS first-allocation gate; no hardware or timing sleeps."""
import os
import pathlib
import shlex
import subprocess
import sys

COMPONENT = pathlib.Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]


def main():
    output = PROJECT / "build-test/storage-host"
    output.mkdir(parents=True, exist_ok=True)
    idf = pathlib.Path(os.environ.get("IDF_PATH", pathlib.Path.home() / ".espressif/esp-idf-pinned-7b9"))
    littlefs = PROJECT / "managed_components/joltwallet__littlefs/src/littlefs"
    llvm = pathlib.Path("/opt/homebrew/opt/llvm/bin/clang")
    compiler = shlex.split(os.environ.get("CC") or (str(llvm) if llvm.exists() else "cc"))
    common = [*compiler, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
              "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
              "-I", str(COMPONENT), "-I", str(COMPONENT / "tests"),
              "-I", str(COMPONENT / "tests/metadata_stubs"),
              "-I", str(idf / "components/esp_blockdev/include"), "-I", str(littlefs)]
    if sys.platform == "darwin":
        common += ["-isysroot", subprocess.check_output(["xcrun", "--show-sdk-path"], text=True).strip()]
    facade = output / "allocator_blockdev.o"
    subprocess.run(common + ["-Dmalloc=allocator_test_malloc", "-Dfree=allocator_test_free", "-c",
                             str(COMPONENT / "usbd_storage_blockdev.c"), "-o", str(facade)], check=True)
    vendor = []
    for name in ["lfs", "lfs_util"]:
        obj = output / ("allocator_" + name + ".o")
        source = littlefs / (name + ".c")
        if name == "lfs":
            source = output / "allocator_lfs.c"
            source.write_text((littlefs / "lfs.c").read_text() +
                              '\n#include "usbd_storage_allocator_lfs_impl.h"\n' +
                              '\nvoid *usbd_allocator_test_ctz_symbol(void) { return (void *)lfs_ctz_traverse; }\n')
        subprocess.run(common + ["-Wno-sign-compare", "-Wno-unused-parameter", "-Wno-unused-function",
                                 "-DLFS_NO_DEBUG", "-DLFS_NO_WARN", "-DLFS_NO_ERROR",
                                 "-finstrument-functions", "-c", str(source), "-o", str(obj)], check=True)
        vendor.append(str(obj))
    binary = output / "allocator_host"
    subprocess.run(common + [str(COMPONENT / "tests/allocator_host.c"), str(facade), *vendor,
                             "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
    # Reproduce only the unsafe cursor reset in generated test output. The
    # identical native journey must reject it before allocating from stale zeros.
    fragment = (COMPONENT / "usbd_storage_allocator_lfs_impl.h").read_text()
    cursor = "fs->lookahead.next = next;"
    if fragment.count(cursor) != 1:
        raise RuntimeError("Review allocator cursor-reset negative control")
    unsafe_source = output / "allocator_cursor_control.c"
    unsafe_object = output / "allocator_cursor_control.o"
    unsafe_binary = output / "allocator_cursor_control"
    try:
        unsafe_source.write_text((littlefs / "lfs.c").read_text() + "\n" +
                                 fragment.replace(cursor, "fs->lookahead.next = 0;", 1) +
                                 '\nvoid *usbd_allocator_test_ctz_symbol(void) { return (void *)lfs_ctz_traverse; }\n')
        subprocess.run(common + ["-Wno-sign-compare", "-Wno-unused-parameter", "-Wno-unused-function",
                                 "-DLFS_NO_DEBUG", "-DLFS_NO_WARN", "-DLFS_NO_ERROR", "-finstrument-functions",
                                 "-c", str(unsafe_source), "-o", str(unsafe_object)], check=True)
        subprocess.run(common + [str(COMPONENT / "tests/allocator_host.c"), str(facade),
                                 str(unsafe_object), vendor[1], "-o", str(unsafe_binary)], check=True)
        result = subprocess.run([str(unsafe_binary)], capture_output=True, text=True)
        if result.returncode == 0 or "cursor->next" not in result.stderr:
            raise RuntimeError("Unsafe cursor reset missed its intended assertion: " + result.stdout + result.stderr)
        print("PASS negative control: resetting imported next to zero violates the preserved allocator cursor")
    finally:
        for path in [unsafe_source, unsafe_object, unsafe_binary]:
            path.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
