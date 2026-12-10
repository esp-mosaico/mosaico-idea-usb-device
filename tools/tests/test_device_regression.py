"""Exercise the regression runner's firmware preflight without a Gateway."""

import hashlib
from pathlib import Path
import json
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import device_regression


class PreflightComplete(Exception):
    pass


class FirmwareIdentityTest(unittest.TestCase):
    def test_current_version_and_elf_required(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        build = root / "build"
        build.mkdir()
        version = "1.2.3"
        (build / "project_description.json").write_text(json.dumps({
            "project_name": "usb_device", "project_version": version,
        }))
        elf = b"test ELF"
        (build / "usb_device.elf").write_bytes(elf)
        sha = hashlib.sha256(elf).hexdigest()

        run = device_regression.Run.__new__(device_regression.Run)
        run.results = []
        run.summary = {}
        run.save = Mock()
        run.say = Mock()
        run.target = Mock(side_effect=PreflightComplete("target reached"))
        cases = (
            (version, sha, "usb_device", PreflightComplete, "target reached"),
            ("0.0.0", sha, "usb_device", RuntimeError, "running firmware identity"),
            (version, "0" * 64, "usb_device", RuntimeError, "running firmware identity"),
            (version, sha, "other_project", RuntimeError, "running firmware identity"),
        )
        for reported_version, reported_sha, project, error, message in cases:
            runtime = {"app_version": reported_version, "firmware_sha256": reported_sha,
                       "project_name": project, "lifecycle_state": 2, "crash_count": 0}
            run.status = Mock(return_value=runtime)
            with self.subTest(version=reported_version, sha=reported_sha, project=project):
                with patch.object(device_regression, "ROOT", root), \
                     patch.object(device_regression.subprocess, "run", return_value=SimpleNamespace(returncode=1)), \
                     self.assertRaisesRegex(error, message):
                    run.main()


if __name__ == "__main__":
    unittest.main()
