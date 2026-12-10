#!/usr/bin/env python3
"""Focused native IO/failure test; outputs stay in PORT's ignored build-test."""
import pathlib
import subprocess
import tempfile

COMPONENT = pathlib.Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]
OUTPUT = PROJECT / "build-test" / "storage-host"


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    common = ["cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L", "-Wall", "-Wextra", "-Werror",
              "-I", str(COMPONENT), "-I", str(COMPONENT / "tests")]
    obj = OUTPUT / "usbd_storage_image.o"
    subprocess.run(common + ["-Dpwrite=usbd_test_pwrite", "-Dwrite=usbd_test_write",
                             "-Dfsync=usbd_test_fsync", "-Dunlink=usbd_test_unlink",
                             "-c", str(COMPONENT / "usbd_storage_image.c"),
                             "-o", str(obj)], check=True)
    binary = OUTPUT / "image_host"
    subprocess.run(common + [str(COMPONENT / "tests" / "image_host.c"), str(obj),
                             "-o", str(binary)], check=True)
    with tempfile.TemporaryDirectory(prefix="image-", dir=OUTPUT) as directory:
        subprocess.run([str(binary), directory], check=True)


if __name__ == "__main__":
    main()
