# SPDX-License-Identifier: GPL-3.0-or-later
"""Check repository configuration contracts without building or touching hardware."""
import json
from pathlib import Path
import re
import sys
import unittest


ROOT = Path(__file__).resolve().parents[1]
PROJECT_LICENSE = "SPDX-License-Identifier: GPL-3.0-or-later"
if str(ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools"))
import dev


class RepositoryContract(unittest.TestCase):
    def read(self, relative):
        return (ROOT / relative).read_text(encoding="utf-8")

    def own_source_files(self):
        """Tracked-style first-party sources under the fixed layout, ignoring build output."""
        suffixes = {".c", ".h", ".py", ".dts", ".yml", ".yaml", ".conf", ".cmake"}
        for base in ("firmware", "tests", "tools"):
            for path in sorted((ROOT / base).rglob("*")):
                relative = path.relative_to(ROOT)
                if not path.is_file() or "build" in relative.parts:
                    continue
                if (path.suffix in suffixes or path.name == "CMakeLists.txt"
                        or path.name.startswith("Kconfig") or path.name.endswith("_defconfig")):
                    yield path

    def test_extension_recommendations(self):
        recommendations = json.loads(self.read(".vscode/extensions.json"))["recommendations"]
        self.assertIn("Ac6.zephyr-workbench", recommendations)
        self.assertIn("Ac6.devicetree-manager-for-zephyr", recommendations)

    def test_real_board_policy_in_contribution_docs(self):
        contributing = self.read(".github/CONTRIBUTING.md")
        self.assertIn("实板验收要求", contributing)
        self.assertIn("当前提交", contributing)
        self.assertIn("阻塞合并", contributing)
        self.assertNotIn("QEMU", contributing)
        template = self.read(".github/pull_request_template.md")
        self.assertIn("| 实板验收 | 未执行 | 待填 | 是 |", template)
        self.assertIn("当前提交的实板通过证据", template)
        self.assertNotIn("QEMU", template)

    def test_ci_and_release_workflow(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("v*", workflow)
        self.assertIn("tools/release.py", workflow)
        self.assertIn("tools/dev.py test", workflow)
        self.assertIn("gh release create", workflow)
        self.assertIn("SHA256SUMS.txt", workflow)
        self.assertIn("ctest", workflow)

    def test_zephyr_dependencies_installed_before_export(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertLess(workflow.index('python -m pip install -r "$reqs"'),
                        workflow.index("west zephyr-export"))

    def test_ci_runs_firmware_tests_and_pins_what_it_installs(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("tools/dev.py test-firmware", workflow)
        self.assertIn("ci-constraints.txt", workflow)
        self.assertIn("sha256sum -c", workflow)
        self.assertIsNone(re.search(r"uses:\s*\S+@v\d", workflow),
                          "actions must be pinned to commits")
        # west update imports packages from Zephyr's requirements, so they come first.
        self.assertLess(workflow.index("python -m pip install -r"),
                        workflow.index("west update --narrow"))
        # twister looks QEMU up on PATH and, finding none, only builds the tests.
        self.assertIn('echo "$qemu_bin" >> "$GITHUB_PATH"', workflow)
        self.assertIn('qemu_bin="$sdk_root/hosttools/sysroots/x86_64-pokysdk-linux/usr/bin"',
                      workflow)
        # Every job is bounded and prints which commit it actually checked out.
        self.assertEqual(workflow.count("timeout-minutes:"), workflow.count("runs-on:"))
        self.assertEqual(workflow.count("checked_out=$GITHUB_SHA"), workflow.count("runs-on:"))

    def test_release_is_a_gated_draft(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("--draft", workflow)
        self.assertIn("merge-base --is-ancestor", workflow)
        self.assertNotIn("--clobber", workflow)
        self.assertIn("实板验收", workflow)

    def test_gitee_mirror_workflow(self):
        mirror = self.read(".github/workflows/mirror-gitee.yml")
        self.assertIn("GITEE_TOKEN", mirror)
        self.assertIn("https://gitee.com/", mirror)
        self.assertIn("push --dry-run", mirror)
        self.assertIn("tags: ['**']", mirror)
        self.assertIn("configured", mirror)
        self.assertNotIn("--force", mirror)
        self.assertNotIn("ubuntu-latest", mirror)

    def test_actions_are_kept_up_to_date_by_dependabot(self):
        dependabot = self.read(".github/dependabot.yml")
        self.assertIn("package-ecosystem: github-actions", dependabot)

    def test_own_sources_declare_the_project_license(self):
        files = list(self.own_source_files())
        self.assertGreater(len(files), 20)
        wrong = [
            path.relative_to(ROOT).as_posix() for path in files
            if PROJECT_LICENSE not in path.read_text(encoding="utf-8").splitlines()[0]
        ]
        self.assertEqual(wrong, [])
        self.assertIn("GPL-3.0-or-later", self.read("README.md"))

    def test_zephyr_tests_are_discoverable_and_keep_caches_in_the_project(self):
        for module in ("message", "router"):
            self.assertIn("qemu_x86", self.read(f"tests/{module}/tests.yaml"))
            cmake = self.read(f"tests/{module}/CMakeLists.txt")
            self.assertIn("USER_CACHE_DIR", cmake)
            self.assertIn("build/test-cache", cmake)
        self.assertIn("tools/dev.py test-firmware", self.read("tests/README.md"))
        # dev.py checks twister's report against these names, so each must be declared.
        self.assertEqual(len(dev.FIRMWARE_TEST_SCENARIOS), len(dev.FIRMWARE_TEST_SUITES))
        for suite, scenario in zip(dev.FIRMWARE_TEST_SUITES, dev.FIRMWARE_TEST_SCENARIOS):
            self.assertIn(f"{scenario}:", self.read(f"{suite}/tests.yaml"))

    def test_firmware_cache_comment_matches_the_build_script(self):
        comment = self.read("firmware/CMakeLists.txt")
        self.assertIn("does not pass", comment)
        self.assertNotIn("-DUSER_CACHE_DIR.\n", comment)
        build_script = self.read("tools/build_firmware.py")
        self.assertNotIn("USER_CACHE_DIR", build_script)

    def test_feature_design_docs_exist_per_feature(self):
        expected = {
            "message.md", "router.md", "ethernet-can3.md", "usb-cdc-acm.md", "can.md",
            "rs485.md", "storage-config.md", "management-upgrade.md", "robustness.md",
        }
        actual = {path.name for path in (ROOT / "docs/feature-design").glob("*.md")}
        self.assertTrue(expected <= actual, f"missing: {sorted(expected - actual)}")
        for name in expected:
            self.assertTrue((ROOT / "docs/feature-design" / name).stat().st_size > 0)

    def test_module_tests_use_module_names(self):
        self.assertTrue((ROOT / "tests/message/src/main.c").is_file())
        self.assertTrue((ROOT / "tests/router/src/main.c").is_file())
        self.assertTrue((ROOT / "tests/README.md").is_file())
        self.assertFalse((ROOT / "tests/core").exists())

    def test_build_output_directories_are_ignored(self):
        ignored = self.read(".gitignore")
        for entry in ("/build/", "/firmware/build/", "/dist/", "/release/",
                      "/.bianliu.local.json"):
            self.assertIn(entry, ignored)


if __name__ == "__main__":
    unittest.main()
