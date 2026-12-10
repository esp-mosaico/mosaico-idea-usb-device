#!/usr/bin/env python3
"""Compile the generated-driver slice helper with its exact private typedef and headers."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

COMPONENT = Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]


def main():
    output = PROJECT / "build-test/storage-host/slice"
    output.mkdir(parents=True, exist_ok=True)
    nand = PROJECT / "managed_components/espressif__spi_nand_flash"
    dhara = PROJECT / "managed_components/espressif__dhara/dhara"
    idf = Path(os.environ.get("IDF_PATH", Path.home() / ".espressif/esp-idf-pinned-7b9"))
    source = (nand / "src/dhara_glue.c").read_text()
    private_types = re.findall(r"typedef struct \{[^}]+\} spi_nand_flash_dhara_priv_data_t;", source)
    if len(private_types) != 1:
        raise RuntimeError("Pinned Dhara private typedef changed; review slice test extraction")
    (output / "slice_types.inc").write_text(private_types[0] + "\n")
    (output / "sdkconfig.h").write_text("#define CONFIG_NAND_FLASH_ENABLE_BDL 1\n#define CONFIG_DHARA_MAP_PATH_CACHE 1\n")
    llvm = Path("/opt/homebrew/opt/llvm/bin/clang")
    compiler = shlex.split(os.environ.get("CC") or (str(llvm) if llvm.exists() else "cc"))
    binary = output / "slice_host"
    includes = [output, COMPONENT / "tests/metadata_stubs", COMPONENT,
                idf / "components/esp_common/include", idf / "components/esp_blockdev/include",
                nand / "include", nand / "priv_include", dhara]
    command = [*compiler, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
               "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
    if sys.platform == "darwin":
        command += ["-isysroot", subprocess.check_output(["xcrun", "--show-sdk-path"], text=True).strip()]
    for path in includes:
        command += ["-I", str(path)]
    subprocess.run([*command, str(COMPONENT / "tests/slice_host.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
