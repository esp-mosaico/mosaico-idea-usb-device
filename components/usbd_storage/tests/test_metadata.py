#!/usr/bin/env python3
"""Compile production cache against the actual pinned private NAND headers."""
import pathlib
import subprocess

COMPONENT = pathlib.Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]


def main():
    output = PROJECT / "build-test/storage-host/metadata_host"
    output.parent.mkdir(parents=True, exist_ok=True)
    nand = PROJECT / "managed_components/espressif__spi_nand_flash"
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", str(COMPONENT / "tests/metadata_stubs"),
                    "-I", str(COMPONENT / "tests"), "-I", str(COMPONENT),
                    "-I", str(nand / "include"), "-I", str(nand / "priv_include"),
                    str(COMPONENT / "usbd_storage_metadata.c"),
                    str(COMPONENT / "tests/metadata_host.c"), "-o", str(output)], check=True)
    subprocess.run([str(output)], check=True)


if __name__ == "__main__":
    main()
