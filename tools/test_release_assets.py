# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for tools/release.py firmware release packaging."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import release


ROOT = HERE.parent


class ReleasePackaging(unittest.TestCase):
    def make_source(self, root):
        source = Path(root) / "zephyr"
        source.mkdir(parents=True)
        for name in ("zephyr.elf", "zephyr.hex", "zephyr.bin"):
            (source / name).write_bytes(name.encode("ascii"))
        return source

    def test_packages_expected_assets_and_checksums(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.make_source(tmp)
            output = Path(tmp) / "release"
            written = release.package_firmware(source, output, tag="v0.1.0", root=ROOT)
            self.assertEqual(
                written,
                ["SHA256SUMS.txt", "firmware.bin", "firmware.elf", "firmware.hex"],
            )
            for name in ("firmware.elf", "firmware.hex", "firmware.bin"):
                self.assertTrue((output / name).is_file())
            sums = (output / "SHA256SUMS.txt").read_text(encoding="ascii").splitlines()
            self.assertEqual(len(sums), 3)
            expected = {
                "firmware.elf": hashlib.sha256(b"zephyr.elf").hexdigest(),
                "firmware.hex": hashlib.sha256(b"zephyr.hex").hexdigest(),
                "firmware.bin": hashlib.sha256(b"zephyr.bin").hexdigest(),
            }
            for line in sums:
                digest, name = line.split("  ", 1)
                self.assertEqual(digest, expected[name])

    def test_rejects_mismatched_tag_before_writing(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.make_source(tmp)
            output = Path(tmp) / "release"
            with self.assertRaises(SystemExit):
                release.package_firmware(source, output, tag="v9.9.9", root=ROOT)
            self.assertFalse(output.exists())

    def test_rejects_missing_or_empty_artifact_before_writing(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.make_source(tmp)
            (source / "zephyr.bin").write_bytes(b"")
            output = Path(tmp) / "release"
            with self.assertRaises(SystemExit):
                release.package_firmware(source, output, root=ROOT)
            self.assertFalse(output.exists())
            (source / "zephyr.bin").write_bytes(b"zephyr.bin")
            (source / "zephyr.hex").unlink()
            with self.assertRaises(SystemExit):
                release.package_firmware(source, output, root=ROOT)
            self.assertFalse(output.exists())

    def test_finds_nested_artifacts(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "artifact"
            nested = source / "build" / "firmware" / "zephyr"
            nested.mkdir(parents=True)
            for name in ("zephyr.elf", "zephyr.hex", "zephyr.bin"):
                (nested / name).write_bytes(b"content")
            output = Path(tmp) / "release"
            release.package_firmware(source, output, root=ROOT)
            self.assertTrue((output / "firmware.bin").is_file())

    def test_refuses_unexpected_output_entries(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = self.make_source(tmp)
            output = Path(tmp) / "release"
            output.mkdir()
            notes = output / "notes.txt"
            notes.write_text("keep", encoding="utf-8")
            with self.assertRaises(SystemExit):
                release.package_firmware(source, output, root=ROOT)
            self.assertEqual(notes.read_text(encoding="utf-8"), "keep")

    def test_project_version_and_tag_normalization(self):
        self.assertEqual(release.project_version(ROOT), "0.1.0")
        self.assertEqual(release.normalize_tag("v0.1.0"), "0.1.0")
        self.assertEqual(release.normalize_tag("0.1.0"), "0.1.0")


if __name__ == "__main__":
    unittest.main()
