# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for tools/dev.py guards and tool discovery; never build or touch real outputs."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import dev


class ToolDiscovery(unittest.TestCase):
    def test_workspace_uses_relative_roots_and_zephyr_environment(self):
        workspace = json.loads((dev.ROOT / "bianliumokuai.code-workspace").read_text(encoding="utf-8"))
        roots = {entry["name"]: entry["path"] for entry in workspace["folders"]}
        self.assertEqual(roots["bianliumokuai"], ".")
        self.assertEqual(roots["firmware"], "firmware")
        self.assertEqual(roots["zephyrproject"], "../../../zephyr_workspace/zephyrproject")
        settings = json.loads((dev.FIRMWARE / ".vscode/settings.json").read_text(encoding="utf-8"))
        self.assertEqual(settings["zephyr-workbench.westWorkspace"], "${env:ZEPHYR_BASE}/../..")
        self.assertEqual(settings["zephyr-workbench.sdk"], "${env:ZEPHYR_SDK_INSTALL_DIR}")

    def test_shared_paths_are_portable_and_local_overrides_are_optional(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            shared = (dev.ROOT / ".bianliu.json").read_text(encoding="utf-8")
            (root / ".bianliu.json").write_text(shared, encoding="utf-8")
            script = root / "home dir" / ".zinstaller" / "env.ps1"
            script.parent.mkdir(parents=True)
            script.touch()
            home = str(script.parents[1])
            env = {"HOME": home, "USERPROFILE": home}
            with patch.object(dev, "ROOT", root), patch.dict(os.environ, env, clear=True):
                self.assertEqual(dev.find_tools()["envScript"], str(script))
                other = root / "custom.ps1"
                other.touch()
                local = root / ".bianliu.local.json"
                local.write_text(json.dumps({"envScript": other.name}), encoding="utf-8")
                self.assertEqual(dev.find_tools()["envScript"], str(other))
                os.environ["BIANLIU_ENV_SCRIPT"] = str(script)
                self.assertEqual(dev.find_tools()["envScript"], str(script))
                local.write_text("[]", encoding="utf-8")
                with self.assertRaisesRegex(SystemExit, "bianliu.local.json"):
                    dev.find_tools()

    def test_zephyr_environment_precedes_existing_machine_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            for name in ("old", "active"):
                (root / name / "gnu/arm-zephyr-eabi/bin").mkdir(parents=True)
                (root / name / "VERSION").touch()
            (root / ".bianliu.local.json").write_text(
                json.dumps({"zephyrBase": "old", "sdk": "old"}), encoding="utf-8"
            )
            active = str(root / "active")
            env = {"ZEPHYR_BASE": active, "ZEPHYR_SDK_INSTALL_DIR": active}
            with patch.object(dev, "ROOT", root), patch.dict(os.environ, env, clear=True):
                tools = dev.find_tools()
                self.assertEqual((tools["zephyrBase"], tools["sdk"]), (active, active))

    def test_first_path_override_and_invalid_override(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "marker").write_text("1", encoding="utf-8")
            with patch.dict(os.environ, {"BIANLIU_TEST": str(root)}):
                self.assertEqual(dev.first_path("BIANLIU_TEST", [], "marker"), str(root.resolve()))
            with patch.dict(os.environ, {"BIANLIU_TEST": str(root / "missing")}), patch("sys.stderr"):
                self.assertEqual(dev.first_path("BIANLIU_TEST", [str(root)], "marker"), "")

    def test_zephyr_version(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            (base / "VERSION").write_text(
                "VERSION_MAJOR = 4\nVERSION_MINOR = 5\nPATCHLEVEL = 1\n", encoding="utf-8"
            )
            self.assertEqual(dev.zephyr_version(str(base)), "4.5.1")
            self.assertEqual(dev.zephyr_version(str(base / "missing")), "")

    def test_find_tools_uses_env_overrides(self):
        with tempfile.TemporaryDirectory() as tmp:
            zephyr = Path(tmp) / "zephyr"
            sdk = Path(tmp) / "sdk"
            zephyr.mkdir()
            (zephyr / "VERSION").write_text(
                "VERSION_MAJOR = 4\nVERSION_MINOR = 5\nPATCHLEVEL = 1\n", encoding="utf-8"
            )
            (sdk / "gnu/arm-zephyr-eabi/bin").mkdir(parents=True)
            env = {"BIANLIU_ZEPHYR_BASE": str(zephyr), "BIANLIU_SDK_ROOT": str(sdk)}
            with patch.dict(os.environ, env, clear=True):
                tools = dev.find_tools()
            self.assertEqual(tools["zephyrBase"], str(zephyr.resolve()))
            self.assertEqual(tools["sdk"], str(sdk.resolve()))
            self.assertEqual(tools["zephyrVersion"], "4.5.1")

    def test_need_exits_on_missing(self):
        with self.assertRaises(SystemExit):
            dev.need({}, "sdk")

    def test_firmware_env_sets_read_only_cache_safe_values(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        env = dev.firmware_env(tools)
        self.assertEqual(env["PYTHONDONTWRITEBYTECODE"], "1")
        self.assertEqual(env["GIT_OPTIONAL_LOCKS"], "0")
        self.assertEqual(env["ZEPHYR_TOOLCHAIN_VARIANT"], "zephyr")


class CleanupGuards(unittest.TestCase):
    def test_safe_remove_scope(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "project"
            root.mkdir()
            target = root / "build" / "firmware"
            target.mkdir(parents=True)
            (target / "zephyr.bin").write_text("x", encoding="utf-8")
            outside = Path(tmp) / "outside"
            outside.mkdir()
            self.assertTrue(dev.safe_remove(target, root))
            self.assertFalse(target.exists())
            with self.assertRaises(SystemExit):
                dev.safe_remove(outside, root)
            with self.assertRaises(SystemExit):
                dev.safe_remove(root, root)
            self.assertTrue(outside.exists())

    def test_safe_remove_refuses_redirected_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "project"
            outside = Path(tmp) / "outside"
            (root / "build").mkdir(parents=True)
            outside.mkdir()
            link = root / "build" / "linked"
            try:
                link.symlink_to(outside, target_is_directory=True)
            except OSError:
                self.skipTest("symlink creation is not permitted on this host")
            with self.assertRaises(SystemExit):
                dev.safe_remove(link, root)
            self.assertTrue(outside.exists())

    def test_clean_firmware_only_removes_generated_dirs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            firmware = root / "firmware"
            build = root / "build"
            (firmware / "build" / "primary").mkdir(parents=True)
            (firmware / "src").mkdir()
            (firmware / "src" / "main.c").write_text("keep", encoding="utf-8")
            (build / "firmware").mkdir(parents=True)
            (build / "cache").mkdir(parents=True)
            removed = dev.clean_firmware(firmware_dir=firmware, build_dir=build, root=root)
            self.assertEqual(set(removed), {"firmware/build", "build/firmware", "build/cache", "build"})
            self.assertFalse((firmware / "build").exists())
            self.assertFalse((build / "firmware").exists())
            self.assertFalse((build / "cache").exists())
            self.assertTrue((firmware / "src" / "main.c").exists())

    def test_clean_desktop_checks_cmake_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "project"
            desktop = root / "desktop"
            build = desktop / "build" / "debug"
            build.mkdir(parents=True)
            cache = build / "CMakeCache.txt"
            cache.write_text("CMAKE_HOME_DIRECTORY:INTERNAL=somewhere/else\n", encoding="utf-8")
            with self.assertRaises(SystemExit):
                dev.clean_desktop("Debug", desktop=desktop, root=root)
            self.assertTrue(build.exists())
            cache.write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={desktop.as_posix()}\n", encoding="utf-8")
            self.assertTrue(dev.clean_desktop("Debug", desktop=desktop, root=root))
            self.assertFalse(build.exists())

    def test_build_desktop_uses_preset_and_parallel_jobs(self):
        tools = {"qt": "C:/Qt", "cmake": "cmake", "ninja": "ninja", "mingw": ""}
        with patch.object(dev, "run", return_value=0) as run:
            self.assertEqual(dev.build_desktop(tools, "Debug", 2), 0)
            commands = [call.args[0] for call in run.call_args_list]
            self.assertEqual(commands[0], ["cmake", "--preset", "debug"])
            self.assertEqual(
                commands[1], ["cmake", "--build", "--preset", "debug", "--parallel", "2"]
            )


if __name__ == "__main__":
    unittest.main()
