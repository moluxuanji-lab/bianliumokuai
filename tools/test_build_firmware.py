# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for tools/build_firmware.py Workbench-compatible build parameters."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import build_firmware


class WorkbenchConfig(unittest.TestCase):
    def write_settings(self, app, configs):
        settings = app / ".vscode" / "settings.json"
        settings.parent.mkdir(parents=True)
        settings.write_text(
            json.dumps({"zephyr-workbench.build.configurations": configs}), encoding="utf-8"
        )

    def test_reads_active_build_configuration(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp)
            self.write_settings(app, [
                {"name": "first", "board": "board_a", "active": "false"},
                {"name": "secondary", "board": "board_b", "active": "true",
                 "sysbuild": "true"},
            ])
            self.assertEqual(
                build_firmware.load_workbench_config(app),
                {"name": "secondary", "board": "board_b", "sysbuild": True},
            )

    def test_defaults_without_settings(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(
                build_firmware.load_workbench_config(Path(tmp)),
                {"name": "primary", "board": "bianliu_comm_f765vg", "sysbuild": False},
            )

    def test_invalid_settings_are_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp)
            settings = app / ".vscode" / "settings.json"
            settings.parent.mkdir(parents=True)
            settings.write_text("{", encoding="utf-8")
            with self.assertRaises(RuntimeError):
                build_firmware.load_workbench_config(app)


class CommandsAndEnvironment(unittest.TestCase):
    def test_configure_command_matches_workbench_order(self):
        config = {"board": "bianliu_comm_f765vg", "sysbuild": True}
        command = build_firmware.build_command(
            config, Path("firmware/build/primary"), Path("firmware"), configure=True
        )
        self.assertEqual(command, [
            "west", "build", "--pristine", "never", "--cmake",
            "--board", "bianliu_comm_f765vg",
            "--build-dir", str(Path("firmware/build/primary")),
            "--sysbuild",
            "--source-dir", str(Path("firmware")),
        ])

    def test_incremental_command_matches_workbench(self):
        config = {"board": "bianliu_comm_f765vg", "sysbuild": False}
        command = build_firmware.build_command(
            config, Path("firmware/build/primary"), Path("firmware"), configure=False
        )
        self.assertEqual(
            command,
            ["west", "build", "--pristine", "never",
             "--build-dir", str(Path("firmware/build/primary"))],
        )

    def test_cached_board(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "CMakeCache.txt").write_text(
                "BOARD:STRING=bianliu_comm_f765vg\n", encoding="utf-8"
            )
            self.assertEqual(build_firmware.cached_board(build), "bianliu_comm_f765vg")
            self.assertEqual(build_firmware.cached_board(build / "missing"), "")

    def test_west_workspace_and_build_env(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            workspace = root / "zephyrproject"
            (workspace / ".west").mkdir(parents=True)
            zephyr_base = workspace / "deps" / "zephyr"
            zephyr_base.mkdir(parents=True)
            sdk = root / "sdk"
            sdk.mkdir()
            self.assertEqual(build_firmware.west_workspace(zephyr_base), workspace.resolve())
            env = build_firmware.build_env(zephyr_base, sdk)
            self.assertEqual(env["ZEPHYR_BASE"], str(zephyr_base.resolve()))
            self.assertEqual(env["ZEPHYR_SDK_INSTALL_DIR"], str(sdk.resolve()))
            self.assertEqual(env["ZEPHYR_PROJECT_DIRECTORY"], str(workspace.resolve()))
            self.assertEqual(env["ZEPHYR_TOOLCHAIN_VARIANT"], "zephyr")
            self.assertEqual(env["PYTHONDONTWRITEBYTECODE"], "1")
            self.assertEqual(env["GIT_OPTIONAL_LOCKS"], "0")

    def test_size_tool_selection(self):
        with tempfile.TemporaryDirectory() as tmp:
            sdk = Path(tmp)
            names = (
                ("arm-zephyr-eabi-size.exe",) if os.name == "nt"
                else ("arm-zephyr-eabi-size",)
            )
            for name in names:
                path = sdk / "gnu" / "arm-zephyr-eabi" / "bin" / name
                path.parent.mkdir(parents=True)
                path.write_text("", encoding="utf-8")
            self.assertEqual(
                build_firmware.size_tool_for(sdk),
                sdk / "gnu" / "arm-zephyr-eabi" / "bin" / names[0],
            )
            with self.assertRaises(RuntimeError):
                build_firmware.size_tool_for(sdk / "missing")


if __name__ == "__main__":
    unittest.main()
