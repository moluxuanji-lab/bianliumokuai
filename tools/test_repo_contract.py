# SPDX-License-Identifier: Apache-2.0
"""Check repository configuration contracts without building or touching hardware."""
import json
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[1]


class RepositoryContract(unittest.TestCase):
    def read(self, relative):
        return (ROOT / relative).read_text(encoding="utf-8")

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

    def test_firmware_check_runs_both_module_suites(self):
        workflow = self.read(".github/workflows/build-release.yml")
        firmware = workflow.split("\n  firmware:\n", 1)[1].split("\n  desktop:\n", 1)[0]
        self.assertIn("for module in message router; do", firmware)
        self.assertIn('west build -b native_sim/native/64 -d "$build_dir" "$GITHUB_WORKSPACE/tests/$module"', firmware)
        self.assertIn('timeout 60s "$build_dir/zephyr/zephyr.exe"', firmware)
        self.assertIn("PROJECT EXECUTION SUCCESSFUL", firmware)
        self.assertNotIn("continue-on-error: true", firmware)

    def test_zephyr_dependencies_installed_before_export(self):
        workflow = self.read(".github/workflows/build-release.yml")
        commands = [line.strip() for line in workflow.splitlines()]
        install = commands.index(
            'python -m pip install -r "$(west config manifest.path)/scripts/requirements.txt"'
        )
        self.assertLess(install, commands.index("west zephyr-export"))

    def test_gitee_mirror_workflow(self):
        mirror = self.read(".github/workflows/mirror-gitee.yml")
        self.assertIn("GITEE_TOKEN", mirror)
        self.assertIn("https://gitee.com/", mirror)
        self.assertIn("push --dry-run", mirror)
        self.assertIn("tags: ['**']", mirror)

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


if __name__ == "__main__":
    unittest.main()
