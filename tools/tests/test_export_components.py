import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SKILL_DIR = ROOT / ".agents/skills/esp-mosaico-usb-device-kit"
CLAUDE_SKILL_DIR = ROOT / ".claude/skills/esp-mosaico-usb-device-kit"
EXPORTER = SKILL_DIR / "scripts/export_components.py"


class ExportComponentsTests(unittest.TestCase):
    def run_exporter(self, *args):
        return subprocess.run(
            [sys.executable, str(EXPORTER), *args],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_list_and_every_component_exists(self):
        proc = self.run_exporter("--list", "--json")
        self.assertEqual(proc.returncode, 0, proc.stderr)
        data = json.loads(proc.stdout)
        components = data["components"]
        self.assertGreaterEqual(len(components), 11)
        for name in components:
            comp_dir = ROOT / "components" / name
            self.assertTrue(comp_dir.is_dir(), f"Missing component dir: {comp_dir}")
            self.assertTrue((comp_dir / "CMakeLists.txt").is_file(), f"Missing CMakeLists.txt in {comp_dir}")
            self.assertTrue((comp_dir / "idf_component.yml").is_file(), f"Missing idf_component.yml in {comp_dir}")
            self.assertTrue((comp_dir / "README.md").is_file(), f"Missing README.md in {comp_dir}")

    def test_every_recipe_dry_run_is_acyclic_and_complete(self):
        data = json.loads(self.run_exporter("--list", "--json").stdout)
        for recipe in data["recipes"]:
            proc = self.run_exporter("--recipe", recipe, "--dry-run", "--json")
            self.assertEqual(proc.returncode, 0, f"recipe {recipe} failed: {proc.stderr}")
            res = json.loads(proc.stdout)
            self.assertTrue(res["ok"])
            self.assertTrue(res["dry_run"])
            self.assertGreater(len(res["components"]), 0)

    def test_export_recipe_to_temp_project(self):
        with tempfile.TemporaryDirectory(prefix="port-kit-export-") as tmp:
            dst = Path(tmp)
            proc = self.run_exporter("--recipe", "platform", "--target", str(dst), "--json")
            self.assertEqual(proc.returncode, 0, proc.stderr)
            res = json.loads(proc.stdout)
            self.assertFalse(res["dry_run"])
            for comp in ("usbd_types", "app_display", "usbd_board", "usbd_jpeg", "usbd_screen", "usbd_net"):
                self.assertIn(comp, res["components"])
                self.assertTrue((dst / "components" / comp / "CMakeLists.txt").is_file())
            self.assertNotIn("usbd_ui", res["components"])
            self.assertNotIn("usbx", res["components"])

            wifi_res = json.loads(self.run_exporter("--recipe", "wifi", "--dry-run", "--json").stdout)
            self.assertEqual(wifi_res["components"], ["usbd_types", "usbd_net"])
            bridge_res = json.loads(self.run_exporter("--recipe", "net-bridge", "--dry-run", "--json").stdout)
            self.assertEqual(bridge_res["components"], ["usbx", "usbd_types", "usbd_net"])

            # Exporting camera-core must also include the required tools/cmake patches.
            cam_proc = self.run_exporter(
                "--recipe", "camera-core", "--target", str(dst), "--overwrite", "--json"
            )
            self.assertEqual(cam_proc.returncode, 0, cam_proc.stderr)
            self.assertTrue((dst / "components/usbd_camera/CMakeLists.txt").is_file())
            self.assertTrue((dst / "tools/cmake/camera_dependencies.cmake").is_file())
            self.assertTrue((dst / "tools/factory-camera-dependencies.json").is_file())

    def test_skill_has_no_personal_or_local_paths(self):
        forbidden_all = re.compile(r"/Users/|/home/|C:\\Users\\|[a-z0-9.-]+\.espressif\.cn|demo_coding")
        forbidden_runtime = re.compile(r"~/\.gemini/|~/\.claude/")
        files = [
            p for p in SKILL_DIR.rglob("*")
            if p.is_file() and "__pycache__" not in p.parts and p.suffix != ".pyc"
        ]
        self.assertGreaterEqual(len(files), 5)
        self.assertTrue((SKILL_DIR / "SKILL.md").is_file())
        self.assertEqual((CLAUDE_SKILL_DIR / "SKILL.md").resolve(), (SKILL_DIR / "SKILL.md").resolve())
        proc_via_symlink = subprocess.run(
            [sys.executable, str(CLAUDE_SKILL_DIR / "scripts/export_components.py"), "--recipe", "usb-device", "--dry-run", "--json"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc_via_symlink.returncode, 0, proc_via_symlink.stderr)
        self.assertTrue(json.loads(proc_via_symlink.stdout)["ok"])
        for path in files:
            text = path.read_text(encoding="utf-8")
            match = forbidden_all.search(text)
            self.assertIsNone(match, f"Forbidden personal/local string in {path}: {match.group(0) if match else ''}")
            if path.name != "install.md":
                rt_match = forbidden_runtime.search(text)
                self.assertIsNone(
                    rt_match,
                    f"Hardcoded local skill dir outside install.md in {path}: {rt_match.group(0) if rt_match else ''}",
                )

    def test_release_files_and_repo_hygiene(self):
        forbidden = re.compile(r"/Users/|/home/|C:\\Users\\|[a-z0-9.-]+\.espressif\.cn")
        required = [
            ROOT / "LICENSE",
            ROOT / "THIRD_PARTY_LICENSES.md",
            ROOT / "CHANGELOG.md",
            ROOT / "README.md",
            ROOT / "README_CN.md",
            ROOT / "components/README.md",
            ROOT / "components/README_CN.md",
            ROOT / "AGENTS.md",
            ROOT / "mosaico-ideas.json",
            ROOT / "website/README.md",
            ROOT / "website/CHANGELOG.md",
            ROOT / "tools/port_display/package.sh",
            ROOT / ".github/workflows/ci.yml",
            ROOT / ".github/workflows/release-display-host.yml",
        ]
        for path in required:
            self.assertTrue(path.is_file(), f"Missing open-source release file: {path}")
            text = path.read_text(encoding="utf-8")
            match = forbidden.search(text)
            self.assertIsNone(match, f"Forbidden personal/internal string in {path}: {match.group(0) if match else ''}")

        # Verify zero broken relative links and anchors in Markdown docs.
        def slugify(heading: str) -> str:
            s = heading.strip().lower()
            s = re.sub(r"[`*_~]", "", s)
            s = re.sub(r"[^\w\u4e00-\u9fff -]", "", s)
            return s.replace(" ", "-")

        md_files = [
            md for md in ROOT.rglob("*.md")
            if not any(part in md.parts for part in ("build", "build-host", "build-test", "managed_components", ".git"))
        ]
        headings = {
            md.resolve(): {
                slugify(hm.group(1))
                for line in md.read_text(encoding="utf-8", errors="replace").splitlines()
                if (hm := re.match(r"^#{1,6}\s+(.+)$", line))
            }
            for md in md_files
        }
        link_re = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
        for md in md_files:
            for m in link_re.finditer(md.read_text(encoding="utf-8", errors="replace")):
                raw = m.group(1).strip()
                if raw.startswith(("http://", "https://", "mailto:")):
                    continue
                file_part, _, anchor = raw.partition("#")
                target = md.resolve() if not file_part else (md.parent / file_part).resolve()
                if file_part:
                    self.assertTrue(target.exists(), f"Broken relative Markdown link in {md}: {raw}")
                if anchor and target in headings:
                    self.assertIn(anchor.lower(), headings[target], f"Broken Markdown anchor in {md}: {raw}")


if __name__ == "__main__":
    unittest.main()
