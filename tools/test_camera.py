#!/usr/bin/env python3
"""Run the committed camera host contracts; keep logs in build-test/."""
import json
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parent.parent
TESTS = ROOT / "components/usbd_camera/host/tests"
OUT = ROOT / "build-test/factory-camera/host-suite"


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    scripts = sorted(TESTS.glob("test_*.py"))
    if not scripts:
        raise SystemExit("No camera host tests found")
    results = []
    for script in scripts:
        result = subprocess.run(
            [sys.executable, str(script)], cwd=ROOT,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        log = OUT / (script.stem + ".log")
        log.write_text(result.stdout)
        results.append({"test": script.name, "exit_code": result.returncode,
                        "log": str(log.relative_to(ROOT))})
        print(f'{"PASS" if result.returncode == 0 else "FAIL"} {script.name}', flush=True)
        if result.returncode:
            print(result.stdout[-4000:], flush=True)
    passed = sum(item["exit_code"] == 0 for item in results)
    (OUT / "results.json").write_text(json.dumps({
        "passed": passed, "total": len(results), "tests": results,
    }, indent=2) + "\n")
    print(f"{passed}/{len(results)} camera host suites passed; logs: {OUT}")
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
