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

    @unittest.skipUnless(os.name == "nt", "junctions exist only on Windows and need no privilege")
    def test_safe_remove_refuses_junction_redirect(self):
        import _winapi

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "project"
            outside = Path(tmp) / "outside"
            (root / "build").mkdir(parents=True)
            outside.mkdir()
            (outside / "keep").write_text("x", encoding="utf-8")
            link = root / "build" / "linked"
            # The junction is the second argument; the first is the directory it points to.
            _winapi.CreateJunction(str(outside), str(link))
            self.assertTrue((link / "keep").exists())
            with self.assertRaises(SystemExit):
                dev.safe_remove(link, root)
            # A junction anywhere in the path, not only at its end, must be refused.
            with self.assertRaises(SystemExit):
                dev.safe_remove(link / "keep", root)
            self.assertTrue((outside / "keep").exists())

    @unittest.skipUnless(os.name == "nt", "junctions exist only on Windows and need no privilege")
    def test_clean_firmware_refuses_a_redirected_build_dir(self):
        import _winapi

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "project"
            outside = Path(tmp) / "elsewhere"
            (root / "firmware").mkdir(parents=True)
            (outside / "primary").mkdir(parents=True)
            _winapi.CreateJunction(str(outside), str(root / "firmware" / "build"))
            with self.assertRaises(SystemExit):
                dev.clean_firmware(firmware_dir=root / "firmware", build_dir=root / "build",
                                   root=root)
            self.assertTrue((outside / "primary").exists())

    def test_build_desktop_uses_preset_and_parallel_jobs(self):
        tools = {"qt": "C:/Qt", "cmake": "cmake", "ninja": "ninja", "mingw": ""}
        with patch.object(dev, "run", return_value=0) as run:
            self.assertEqual(dev.build_desktop(tools, "Debug", 2), 0)
        commands = [call.args[0] for call in run.call_args_list]
        self.assertEqual(commands[0], ["cmake", "--preset", "debug"])
        self.assertEqual(
            commands[1], ["cmake", "--build", "--preset", "debug", "--parallel", "2"]
        )


class LocalToolsAndEntryPoints(unittest.TestCase):
    """Machine-specific paths come from an untracked file; entry points build the right commands."""

    def test_local_file_fills_paths_and_the_environment_wins(self):
        with tempfile.TemporaryDirectory() as tmp:
            zephyr = Path(tmp) / "zephyr"
            zephyr.mkdir()
            (zephyr / "VERSION").write_text(
                "VERSION_MAJOR = 4\nVERSION_MINOR = 5\nPATCHLEVEL = 1\n", encoding="utf-8"
            )
            sdk = Path(tmp) / "sdk"
            (sdk / "gnu/arm-zephyr-eabi/bin").mkdir(parents=True)
            other = Path(tmp) / "other-sdk"
            (other / "gnu/arm-zephyr-eabi/bin").mkdir(parents=True)
            local = {"zephyrBase": str(zephyr), "sdk": str(sdk),
                     "envScript": str(Path(tmp) / "missing.ps1")}
            with patch.dict(os.environ, {}, clear=True):
                tools = dev.find_tools(local)
                self.assertEqual(tools["zephyrBase"], str(zephyr.resolve()))
                self.assertEqual(tools["zephyrVersion"], "4.5.1")
                self.assertEqual(tools["sdk"], str(sdk.resolve()))
                # A local path that does not exist is ignored instead of trusted.
                self.assertEqual(tools["envScript"], "")
            with patch.dict(os.environ, {"BIANLIU_SDK_ROOT": str(other)}, clear=True):
                self.assertEqual(dev.find_tools(local)["sdk"], str(other.resolve()))

    def test_broken_local_file_is_reported_not_ignored(self):
        with tempfile.TemporaryDirectory() as tmp:
            broken = Path(tmp) / ".bianliu.local.json"
            broken.write_text("{", encoding="utf-8")
            with patch.object(dev, "LOCAL_TOOLS", broken):
                with self.assertRaises(SystemExit):
                    dev.load_local_tools()
            with patch.object(dev, "LOCAL_TOOLS", Path(tmp) / "absent.json"):
                self.assertEqual(dev.load_local_tools(), {})

    def test_no_machine_specific_path_is_compiled_into_the_tools(self):
        source = "".join(
            (HERE / name).read_text(encoding="utf-8") for name in ("dev.py", "build_firmware.py")
        )
        self.assertNotIn("C:/Users/", source)
        self.assertNotIn("C:\\Users\\", source)

    def test_firmware_tests_run_twister_on_qemu(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk", "zephyrVersion": dev.EXPECTED_ZEPHYR}
        arguments = [
            "twister", "-T", "tests/message", "-T", "tests/router",
            "-p", "qemu_x86", "--outdir", "build/twister-out", "--short-build-path",
        ]
        with patch.object(dev.os, "name", "posix"), patch.object(dev, "run_with_west",
                                                                return_value=0) as run_west, \
                patch.object(dev, "verify_twister_report") as verify:
            self.assertEqual(dev.test_firmware(tools), 0)
        self.assertEqual(run_west.call_args.args[1], arguments)
        self.assertEqual(verify.call_args.args[0],
                         dev.ROOT / "build" / "twister-out" / "twister.json")

        # The Windows console drain is slow, so only there are the suites run one at a
        # time with a widened timeout.
        with patch.object(dev.os, "name", "nt"), patch.object(dev, "run_with_west",
                                                              return_value=0) as run_west, \
                patch.object(dev, "verify_twister_report"):
            self.assertEqual(dev.test_firmware(tools), 0)
        self.assertEqual(run_west.call_args.args[1], arguments + [
            "--jobs", "1", "--timeout-multiplier", str(dev.WINDOWS_TEST_TIMEOUT_MULTIPLIER),
        ])

    @staticmethod
    def write_twister_report(path, suites):
        """Write a twister.json-shaped report: name -> (suite status, [(case, status, reason)])."""
        report = {"environment": {}, "testsuites": [
            {"name": name, "status": status, "reason": None, "testcases": [
                {"identifier": case, "status": case_status, "reason": reason}
                for case, case_status, reason in cases]}
            for name, (status, cases) in suites.items()]}
        path.write_text(json.dumps(report), encoding="utf-8")
        return path

    def test_firmware_tests_reject_a_report_that_only_built_the_tests(self):
        # twister writes this and exits 0 when it cannot find QEMU on PATH.
        built_only = [("test_case", "not run", "Test was built only")]
        with tempfile.TemporaryDirectory() as tmp:
            report = self.write_twister_report(Path(tmp) / "twister.json", {
                "bianliu_comm.message": ("not run", built_only),
                "bianliu_comm.router": ("not run", built_only),
            })
            with self.assertRaises(SystemExit) as stop:
                dev.verify_twister_report(report)
        self.assertIn("no test case executed", stop.exception.code)
        self.assertIn("bianliu_comm.router/test_case: not run (Test was built only)",
                      stop.exception.code)

    def test_firmware_tests_reject_a_failed_or_missing_suite(self):
        with tempfile.TemporaryDirectory() as tmp:
            passed = [("test_case", "passed", None)]
            report = self.write_twister_report(Path(tmp) / "twister.json", {
                "bianliu_comm.message": ("passed", passed),
            })
            with self.assertRaises(SystemExit) as stop:
                dev.verify_twister_report(report)
            self.assertIn("expected suites ['bianliu_comm.message', 'bianliu_comm.router']",
                          stop.exception.code)

            report = self.write_twister_report(Path(tmp) / "twister.json", {
                "bianliu_comm.message": ("passed", passed),
                "bianliu_comm.router": ("failed", passed + [("bad_case", "failed", "assertion")]),
            })
            with self.assertRaises(SystemExit) as stop:
                dev.verify_twister_report(report)
            self.assertIn("bianliu_comm.router: suite failed", stop.exception.code)
            self.assertIn("bianliu_comm.router/bad_case: failed (assertion)", stop.exception.code)

            self.assertNotIn("no test case executed", stop.exception.code)
            with self.assertRaises(SystemExit) as stop:
                dev.verify_twister_report(Path(tmp) / "absent.json")
            self.assertIn("Cannot read the twister report", stop.exception.code)

    def test_firmware_tests_accept_a_fully_passed_report(self):
        passed = [("test_a", "passed", None), ("test_b", "passed", None)]
        with tempfile.TemporaryDirectory() as tmp:
            report = self.write_twister_report(Path(tmp) / "twister.json", {
                "bianliu_comm.message": ("passed", passed),
                "bianliu_comm.router": ("passed", passed),
            })
            self.assertIsNone(dev.verify_twister_report(report))

    def test_firmware_tests_refuse_an_unexpected_zephyr(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk", "zephyrVersion": "4.4.0"}
        with self.assertRaises(SystemExit):
            dev.test_firmware(tools)

    def test_west_runs_with_a_process_scoped_execution_policy(self):
        tools = {"envScript": "C:/env script/env.ps1", "zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        with patch.object(dev.os, "name", "nt"), patch.object(dev, "run", return_value=0) as run:
            self.assertEqual(dev.run_with_west(tools, ["twister", "-T", "tests/router"]), 0)
        command = run.call_args.args[0]
        self.assertEqual(command[:5], ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                                       "-Command"])
        self.assertTrue(command[5].startswith(". 'C:/env script/env.ps1' | Out-Null; west twister"))
        env = run.call_args.kwargs["env"]
        self.assertEqual(env["PYTHONDONTWRITEBYTECODE"], "1")
        self.assertEqual(env["GIT_OPTIONAL_LOCKS"], "0")

    def test_west_is_required_without_an_environment_script(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        with patch.object(dev.os, "name", "posix"), \
                patch.object(dev.shutil, "which", return_value=None):
            with self.assertRaises(SystemExit):
                dev.run_with_west(tools, ["twister"])

    def test_main_rejects_desktop_options_on_firmware_actions(self):
        for action in ("firmware", "test-firmware", "test"):
            with patch.object(sys, "argv", ["dev.py", action, "--profile", "Release"]):
                with patch("sys.stderr"), self.assertRaises(SystemExit):
                    dev.main()
            with patch.object(sys, "argv", ["dev.py", action, "--jobs", "4"]):
                with patch("sys.stderr"), self.assertRaises(SystemExit):
                    dev.main()

    def test_main_applies_the_desktop_defaults(self):
        argv = ["dev.py", "desktop"]
        with patch.object(sys, "argv", argv), \
                patch.object(dev, "find_tools", return_value={}), \
                patch.object(dev, "build_desktop", return_value=0) as build:
            self.assertEqual(dev.main(), 0)
        self.assertEqual(build.call_args.args[1:], ("Debug", 4))
        with patch.object(sys, "argv", ["dev.py", "desktop", "--jobs", "33"]):
            with patch("sys.stderr"), self.assertRaises(SystemExit):
                dev.main()


if __name__ == "__main__":
    unittest.main()
