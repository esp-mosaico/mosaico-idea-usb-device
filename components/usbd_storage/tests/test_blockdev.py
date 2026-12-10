#!/usr/bin/env python3
"""Native tests of the production NAND facade, with a durable fake backing."""
import os
import json
import pathlib
import subprocess

COMPONENT = pathlib.Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]
OUTPUT = PROJECT / "build-test" / "storage-host"


def main():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    idf = pathlib.Path(os.environ.get("IDF_PATH", pathlib.Path.home() / ".espressif/esp-idf-pinned-7b9"))
    binary = OUTPUT / "blockdev_host"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(COMPONENT), "-I", str(COMPONENT / "tests"),
                    "-I", str(idf / "components/esp_blockdev/include"),
                    str(COMPONENT / "usbd_storage_blockdev.c"),
                    str(COMPONENT / "tests/blockdev_host.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
    dhara = PROJECT / "managed_components/espressif__dhara/dhara/dhara"
    generated = OUTPUT / "dhara_gc"
    generated.mkdir(exist_ok=True)
    (generated / "sdkconfig.h").write_text("#define CONFIG_DHARA_MAP_PATH_CACHE 1\n")
    patched = generated / "map.c"
    subprocess.run(["python3", str(COMPONENT / "tools/patch_dhara_gc.py"),
                    str(dhara / "map.c"), str(patched)], check=True)
    measurements = []
    for label, source in [("stock", dhara / "map.c"), ("progress", patched)]:
        gate = OUTPUT / ("dhara_" + label)
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-Wno-sign-compare", "-Wno-unused-parameter", "-Wno-unused-function",
                        "-finstrument-functions", "-I", str(generated), "-I", str(dhara),
                        "-I", str(dhara.parent), str(source), str(dhara / "journal.c"),
                        str(COMPONENT / "tests/dhara_gc_host.c"), "-o", str(gate)], check=True)
        measured = json.loads(subprocess.check_output([str(gate)], text=True))
        measurements.append(measured)
    before, after = measurements
    assert before["capacity"] == after["capacity"]
    assert after["gc"] < before["gc"]
    assert after["max_write_gc"] <= 46
    print(f"Actual pinned Dhara: capacity {after['capacity']} unchanged; GC calls "
          f"{before['gc']} -> {after['gc']}; data/remount/full-map gates passed")


if __name__ == "__main__":
    main()
