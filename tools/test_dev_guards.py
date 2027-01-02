# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for tools/dev.py guards and tool discovery; never build or touch real outputs."""
import errno
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch


HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import dev


def link_directory(target, link):
    if os.name == "nt":
        import _winapi
        _winapi.CreateJunction(str(target), str(link))
    else:
        link.symlink_to(target, target_is_directory=True)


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
                tools = dev.find_tools({})
            self.assertEqual(tools["zephyrBase"], str(zephyr.resolve()))
            self.assertEqual(tools["sdk"], str(sdk.resolve()))
            self.assertEqual(tools["zephyrVersion"], "4.5.1")

    def test_need_exits_on_missing(self):
        with self.assertRaises(SystemExit):
            dev.need({}, "sdk")

    def test_run_enforces_timeout_and_preserves_command_errors(self):
        self.assertEqual(
            dev.run([sys.executable, "-B", "-c", "print('ok')"], timeout=15), 0
        )
        with self.assertRaises(subprocess.CalledProcessError) as caught:
            dev.run([sys.executable, "-B", "-c", "import sys; sys.exit(5)"], timeout=15)
        self.assertEqual(caught.exception.returncode, 5)
        start = time.monotonic()
        with self.assertRaisesRegex(RuntimeError, r"Timed out after 0\.2s"):
            dev.run(
                [sys.executable, "-B", "-c", "import time; time.sleep(30)"],
                timeout=0.2,
            )
        self.assertLess(time.monotonic() - start, 8)

    def test_cli_reports_oserror_without_a_traceback(self):
        with patch.object(dev, "main", side_effect=PermissionError("access denied")), \
                patch("sys.stderr", new_callable=io.StringIO) as stderr:
            self.assertEqual(dev.cli(), 1)
        self.assertEqual(stderr.getvalue().strip(), "ERROR: access denied")

    def test_firmware_env_sets_read_only_cache_safe_values(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        env = dev.firmware_env(tools)
        self.assertEqual(env["PYTHONDONTWRITEBYTECODE"], "1")
        self.assertEqual(env["GIT_OPTIONAL_LOCKS"], "0")
        self.assertEqual(env["ZEPHYR_TOOLCHAIN_VARIANT"], "zephyr")


class CleanupGuards(unittest.TestCase):
    def test_clean_preflights_all_outputs_against_readonly_roots(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            firmware = root / "firmware"
            build = root / "build"
            first = firmware / "build/primary"
            last = build / "cache"
            first.mkdir(parents=True)
            last.mkdir(parents=True)
            sentinel = first / "keep"
            sentinel.touch()
            for protected in (root, first, last / "protected"):
                with self.subTest(protected=protected), \
                        patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(protected)}), \
                        self.assertRaisesRegex(SystemExit, "read-only workspace"):
                    dev.clean_firmware(firmware, build, root)
                self.assertTrue(sentinel.exists())
            with self.assertRaisesRegex(SystemExit, "read-only workspace"):
                dev.clean_firmware(firmware, build, root, zephyr_base=first / "deps/zephyr")
            self.assertTrue(sentinel.exists())

    def test_clean_rejects_build_link_back_to_project(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            firmware = root / "firmware"
            firmware.mkdir()
            sentinel = firmware / "source.c"
            sentinel.write_text("keep", encoding="utf-8")
            build = root / "build"
            link_directory(root, build)
            with patch.object(dev.shutil, "rmtree") as remove, patch.object(Path, "rmdir"):
                with self.assertRaises(SystemExit):
                    dev.clean_firmware(firmware, build, root)
                remove.assert_not_called()
                with self.assertRaises(SystemExit):
                    dev.safe_remove(build / "firmware", root)
                remove.assert_not_called()
            self.assertTrue(sentinel.is_file())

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

    def test_clean_firmware_keeps_nonempty_build_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            firmware = root / "firmware"
            build = root / "build"
            (firmware / "build" / "primary").mkdir(parents=True)
            (build / "firmware").mkdir(parents=True)
            (build / "cache").mkdir(parents=True)
            sentinel = build / "notes.txt"
            sentinel.write_text("keep", encoding="utf-8")
            removed = dev.clean_firmware(firmware_dir=firmware, build_dir=build, root=root)
            self.assertEqual(set(removed), {"firmware/build", "build/firmware", "build/cache"})
            self.assertTrue(sentinel.is_file())

    def test_clean_firmware_reports_build_root_permission_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            firmware = root / "firmware"
            build = root / "build"
            build.mkdir()
            denied = PermissionError(errno.EACCES, "access denied", str(build))
            with patch.object(Path, "rmdir", side_effect=denied):
                with self.assertRaisesRegex(RuntimeError, "Cannot remove firmware build directory"):
                    dev.clean_firmware(firmware_dir=firmware, build_dir=build, root=root)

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
            with patch.object(dev, "ROOT", Path(tmp)):
                with self.assertRaises(SystemExit):
                    dev.tool_paths()
                broken.unlink()
                self.assertEqual(dev.tool_paths(), {})

    def test_offline_test_ignores_broken_local_file_but_clean_fails_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            broken = Path(tmp) / ".bianliu.local.json"
            broken.write_text("{", encoding="utf-8")
            with patch.object(dev, "ROOT", Path(tmp)), \
                    patch.object(sys, "argv", ["dev.py", "test"]), \
                    patch.object(dev, "run_tests", return_value=0) as run:
                self.assertEqual(dev.main(), 0)
                run.assert_called_once()
            for action in ("firmware-clean", "desktop-clean"):
                with self.subTest(action=action), patch.object(dev, "ROOT", Path(tmp)), \
                        patch.object(sys, "argv", ["dev.py", action]), patch("sys.stdout"):
                    with self.assertRaisesRegex(SystemExit, "Cannot read"):
                        dev.main()

    def test_clean_entry_points_use_the_same_local_workspace_config(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            readonly = root / "zephyr_workspace"
            workspace = readonly / "zephyrproject"
            (workspace / ".west").mkdir(parents=True)
            zephyr = workspace / "deps/zephyr"
            zephyr.mkdir(parents=True)
            (zephyr / "VERSION").write_text(
                "VERSION_MAJOR = 4\nVERSION_MINOR = 5\nPATCHLEVEL = 1\n", encoding="utf-8"
            )
            project = readonly / "project"
            firmware = project / "firmware"
            build = project / "build"
            (firmware / "build/primary").mkdir(parents=True)
            (build / "cache").mkdir(parents=True)
            sentinel = firmware / "build/primary/keep"
            sentinel.write_text("keep", encoding="utf-8")
            local = project / ".bianliu.local.json"
            local.write_text(
                json.dumps({"zephyrBase": "../zephyrproject/deps/zephyr"}), encoding="utf-8"
            )
            messages = []
            with patch.object(dev, "ROOT", project), \
                    patch.object(dev, "FIRMWARE", firmware), \
                    patch.object(dev, "BUILD", build), \
                    patch.object(dev, "LOCAL_TOOLS", local), \
                    patch.dict(os.environ, {}, clear=True):
                for action in ("firmware-clean", "firmware-rebuild"):
                    with self.subTest(action=action), \
                            patch.object(sys, "argv", ["dev.py", action]), \
                            patch("sys.stdout"), \
                            patch.object(dev, "build_firmware") as build_command:
                        with self.assertRaises(SystemExit) as stop:
                            dev.main()
                    messages.append(str(stop.exception.code))
                    build_command.assert_not_called()
            self.assertEqual(messages[0], messages[1])
            self.assertIn("read-only workspace", messages[0])
            self.assertTrue(sentinel.exists())
            self.assertTrue((build / "cache").exists())

    def test_clean_uses_local_workspace_without_other_installed_tools(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            workspace = root / "zephyr_workspace/zephyrproject"
            (workspace / ".west").mkdir(parents=True)
            zephyr = workspace / "deps/zephyr"
            zephyr.mkdir(parents=True)
            (zephyr / "VERSION").write_text(
                "VERSION_MAJOR = 4\nVERSION_MINOR = 5\nPATCHLEVEL = 1\n", encoding="utf-8"
            )
            project = root / "project"
            firmware = project / "firmware"
            build = project / "build"
            (firmware / "build/primary").mkdir(parents=True)
            (build / "cache").mkdir(parents=True)
            local = project / ".bianliu.local.json"
            local.write_text(
                json.dumps({"zephyrBase": "../zephyr_workspace/zephyrproject/deps/zephyr"}),
                encoding="utf-8",
            )
            with patch.object(dev, "ROOT", project), \
                    patch.object(dev, "FIRMWARE", firmware), \
                    patch.object(dev, "BUILD", build), \
                    patch.object(dev, "LOCAL_TOOLS", local), \
                    patch.dict(os.environ, {}, clear=True):
                with patch.object(dev, "find_tools", side_effect=AssertionError("tool discovery")), \
                        patch.object(sys, "argv", ["dev.py", "firmware-clean"]), \
                        patch("sys.stdout"):
                    self.assertEqual(dev.main(), 0)
                self.assertFalse((firmware / "build").exists())
                self.assertFalse((build / "cache").exists())
                (firmware / "build/primary").mkdir(parents=True)
                (build / "cache").mkdir(parents=True)
                with patch.object(sys, "argv", ["dev.py", "firmware-rebuild"]), \
                        patch("sys.stdout"), \
                        patch.object(dev, "build_firmware", return_value=0) as build_command:
                    self.assertEqual(dev.main(), 0)
                self.assertFalse((firmware / "build").exists())
                self.assertFalse((build / "cache").exists())
                self.assertEqual(build_command.call_args.args[0]["zephyrBase"],
                                 str(zephyr.resolve()))

    def test_no_machine_specific_path_is_compiled_into_the_tools(self):
        source = "".join(
            (HERE / name).read_text(encoding="utf-8") for name in ("dev.py", "build_firmware.py")
        )
        self.assertNotIn("C:/Users/", source)
        self.assertNotIn("C:\\Users\\", source)

    def test_firmware_tests_run_twister_on_qemu(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        workspace = root / "readonly" / "ws"
        (workspace / ".west").mkdir(parents=True)
        self.enterContext(patch.object(dev, "ROOT", root / "project"))
        self.enterContext(patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(workspace)}))
        tools = {"zephyrBase": str(workspace / "zephyr"), "sdk": str(root / "sdk"),
                 "zephyrVersion": dev.EXPECTED_ZEPHYR}
        arguments = [
            "twister", "-T", "tests/message", "-T", "tests/router", "-T", "tests/startup",
            "-T", "tests/run_led", "-T", "tests/can_transport", "-T", "tests/links",
            "-p", "qemu_x86", "--outdir", "build/twister-out", "--short-build-path",
            "-x", f"USER_CACHE_DIR:PATH={dev.ROOT.as_posix()}/build/test-cache",
        ]
        with patch.object(dev, "IS_WINDOWS", False), patch.object(dev, "run_with_west",
                                                                return_value=0) as run_west, \
                patch.object(dev, "verify_twister_report") as verify:
            self.assertEqual(dev.test_firmware(tools), 0)
        self.assertEqual(run_west.call_args.args[1], arguments)
        self.assertEqual(run_west.call_args.kwargs["timeout"], dev.FIRMWARE_TEST_TIMEOUT)
        self.assertEqual(verify.call_args.args[0],
                         dev.ROOT / "build" / "twister-out" / "twister.json")

        # The Windows console drain is slow, so only there are the suites run one at a
        # time with a widened timeout.
        with patch.object(dev, "IS_WINDOWS", True), patch.object(dev, "run_with_west",
                                                              return_value=0) as run_west, \
                patch.object(dev, "verify_twister_report"):
            self.assertEqual(dev.test_firmware(tools), 0)
        self.assertEqual(run_west.call_args.args[1], arguments + [
            "--jobs", "1", "--timeout-multiplier", str(dev.WINDOWS_TEST_TIMEOUT_MULTIPLIER),
        ])
        self.assertEqual(run_west.call_args.kwargs["timeout"], dev.FIRMWARE_TEST_TIMEOUT)

    def test_twister_refuses_redirected_or_protected_output_before_launch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            ws = root / "readonly" / "ws"
            (ws / ".west").mkdir(parents=True)
            tools = {"zephyrBase": str(ws / "zephyr"), "sdk": str(root / "sdk"),
                     "zephyrVersion": dev.EXPECTED_ZEPHYR}
            project = root / "project"
            project.mkdir()
            link_directory(ws, project / "build")
            for checkout, protected in ((project, root / "other"), (ws / "project", root / "other"),
                                        (root / "local", root / "local/build/twister-out")):
                with self.subTest(checkout=checkout), patch.object(dev, "ROOT", checkout), \
                        patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(protected)}), \
                        patch.object(dev, "run_with_west") as west, \
                        patch.object(dev, "verify_twister_report") as verify:
                    with self.assertRaises(SystemExit):
                        dev.test_firmware(tools)
                    west.assert_not_called()
                    verify.assert_not_called()

    @staticmethod
    def write_twister_report(path, suites):
        """Write a twister.json-shaped report: name -> (suite status, [(case, status, reason)])."""
        report = {"environment": {}, "testsuites": [
            {"name": name, "status": status, "platform": "qemu_x86/atom",
             "run_id": f"run-{name}", "reason": None, "testcases": [
                {"identifier": case, "status": case_status, "reason": reason}
                for case, case_status, reason in cases]}
            for name, (status, cases) in suites.items()]}
        path.write_text(json.dumps(report), encoding="utf-8")
        path.with_name("testplan.json").write_text(json.dumps(report), encoding="utf-8")
        return path

    def test_report_must_match_the_planned_cases_platform_and_run(self):
        with tempfile.TemporaryDirectory() as tmp:
            cases = [("test_a", "passed", None), ("test_b", "passed", None)]
            path = self.write_twister_report(Path(tmp) / "twister.json", {
                name: ("passed", cases) for name in dev.FIRMWARE_TEST_SCENARIOS
            })
            original = path.read_text(encoding="utf-8")
            for change, message in (
                    ({"testcases": [{"identifier": "test_a", "status": "passed"}]}, "missing"),
                    ({"testcases": [{"status": "passed"}]}, "identifier"),
                    ({"testcases": [{"identifier": "x", "status": "passed"}] * 2}, "duplicate"),
                    ({"platform": "native_sim/native/64"}, "platform"),
                    ({"run_id": "previous"}, "run_id"),
                    ({"name": None}, "suite name")):
                report = json.loads(original)
                report["testsuites"][0].update(change)
                path.write_text(json.dumps(report), encoding="utf-8")
                with self.subTest(change=change), self.assertRaisesRegex(SystemExit, message):
                    dev.verify_twister_report(path)

    def test_report_requires_a_readable_valid_test_plan(self):
        with tempfile.TemporaryDirectory() as tmp:
            cases = [("test_a", "passed", None)]
            path = self.write_twister_report(Path(tmp) / "twister.json", {
                name: ("passed", cases) for name in dev.FIRMWARE_TEST_SCENARIOS
            })
            plan = path.with_name("testplan.json")
            plan.unlink()
            with self.assertRaisesRegex(SystemExit, r"Cannot read the twister report .*testplan.json"):
                dev.verify_twister_report(path)
            for malformed in ("[]", '{"testsuites": {}}', '{"testsuites": [1]}'):
                plan.write_text(malformed, encoding="utf-8")
                with self.subTest(malformed=malformed), \
                        self.assertRaisesRegex(SystemExit, "Invalid testsuites"):
                    dev.verify_twister_report(path)

    def test_success_without_fresh_report_is_rejected(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        project = root / "project"
        outdir = project / "build/twister-out"
        outdir.mkdir(parents=True)
        tools = {"zephyrBase": str(root / "readonly/ws/deps/zephyr"),
                 "sdk": str(root / "sdk"), "zephyrVersion": dev.EXPECTED_ZEPHYR}
        self.enterContext(patch.object(dev, "ROOT", project))
        west = self.enterContext(patch.object(dev, "run_with_west", return_value=0))
        report = self.write_twister_report(outdir / "twister.json", {
            name: ("passed", [("ok", "passed", None)]) for name in dev.FIRMWARE_TEST_SCENARIOS
        })
        with self.assertRaisesRegex(SystemExit, "new report"):
            dev.test_firmware(tools)

        def write_fresh_results(*args, **kwargs):
            for path in (report, outdir / "testplan.json"):
                data = path.read_text(encoding="utf-8").replace("run-", "new-run-")
                path.write_text(data, encoding="utf-8")

        west.side_effect = write_fresh_results
        self.assertEqual(dev.test_firmware(tools), 0)

    def test_firmware_tests_reject_a_report_that_only_built_the_tests(self):
        # twister writes this and exits 0 when it cannot find QEMU on PATH.
        built_only = [("test_case", "not run", "Test was built only")]
        with tempfile.TemporaryDirectory() as tmp:
            report = self.write_twister_report(Path(tmp) / "twister.json", {
                name: ("not run", built_only) for name in dev.FIRMWARE_TEST_SCENARIOS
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
            self.assertIn(
                "expected suites ['bianliu_comm.can_transport', 'bianliu_comm.links', "
                "'bianliu_comm.message', 'bianliu_comm.router', "
                "'bianliu_comm.run_led', 'bianliu_comm.startup']",
                stop.exception.code,
            )

            report = self.write_twister_report(Path(tmp) / "twister.json", {
                "bianliu_comm.message": ("passed", passed),
                "bianliu_comm.router": ("failed", passed + [("bad_case", "failed", "assertion")]),
                "bianliu_comm.startup": ("passed", passed),
                "bianliu_comm.run_led": ("passed", passed),
                "bianliu_comm.can_transport": ("passed", passed),
                "bianliu_comm.links": ("passed", passed),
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
                name: ("passed", passed) for name in dev.FIRMWARE_TEST_SCENARIOS
            })
            self.assertIsNone(dev.verify_twister_report(report))

    def test_one_passing_suite_cannot_hide_an_empty_suite(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "twister.json"
            for fields in ({"testcases": []}, {}):
                suites = [
                    {"name": "bianliu_comm.message", "status": "passed",
                     "testcases": [{"identifier": "test_one", "status": "passed"}]},
                    {"name": "bianliu_comm.router", "status": "passed", **fields},
                ]
                path.write_text(json.dumps({"testsuites": suites}), encoding="utf-8")
                with self.subTest(fields=fields), self.assertRaisesRegex(
                        SystemExit, "bianliu_comm.router: no test case"):
                    dev.verify_twister_report(path)

    def test_firmware_tests_refuse_an_unexpected_zephyr(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk", "zephyrVersion": "4.4.0"}
        with self.assertRaises(SystemExit):
            dev.test_firmware(tools)

    def test_west_runs_with_a_process_scoped_execution_policy(self):
        tools = {"envScript": "C:/env script/env.ps1", "zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        with patch.object(dev, "IS_WINDOWS", True), patch.object(dev, "run", return_value=0) as run:
            self.assertEqual(
                dev.run_with_west(tools, ["twister", "-T", "tests/router"], timeout=42), 0
            )
        command = run.call_args.args[0]
        self.assertEqual(command[:5], ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                                       "-Command"])
        self.assertTrue(command[5].startswith(". 'C:/env script/env.ps1' | Out-Null; "))
        self.assertIn("$env:ZEPHYR_BASE='C:/zephyr'", command[5])
        self.assertIn("$env:ZEPHYR_SDK_INSTALL_DIR='C:/sdk'", command[5])
        self.assertIn("$env:ZEPHYR_TOOLCHAIN_VARIANT='zephyr'", command[5])
        self.assertTrue(command[5].endswith("west 'twister' '-T' 'tests/router'"))
        env = run.call_args.kwargs["env"]
        self.assertEqual(env["PYTHONDONTWRITEBYTECODE"], "1")
        self.assertEqual(env["GIT_OPTIONAL_LOCKS"], "0")
        self.assertEqual(run.call_args.kwargs["timeout"], 42)
        with patch.object(dev, "IS_WINDOWS", False), \
                patch.object(dev.shutil, "which", return_value="west"), \
                patch.object(dev, "run", return_value=0) as run:
            self.assertEqual(dev.run_with_west(tools, ["twister"], timeout=43), 0)
        self.assertEqual(run.call_args.kwargs["timeout"], 43)

    def test_windows_twister_prepends_matching_qemu_and_mingw_runtime(self):
        with tempfile.TemporaryDirectory() as tmp:
            sdk = Path(tmp) / "sdk"
            qemu = sdk / "hosttools/qemu"
            qemu.mkdir(parents=True)
            (qemu / "qemu-system-i386.exe").touch()
            tools = {"zephyrBase": tmp, "sdk": str(sdk), "mingw": str(Path(tmp) / "mingw")}
            with patch.object(dev, "IS_WINDOWS", True), patch.object(dev, "run") as run, \
                    patch.object(dev.shutil, "which", return_value="west"):
                original = os.environ["PATH"]
                dev.run_with_west(tools, ["twister"])
                self.assertEqual(run.call_args.kwargs["env"]["PATH"],
                                 os.pathsep.join([str(qemu), tools["mingw"], original]))
                self.assertEqual(os.environ["PATH"], original)

    def test_windows_env_activation_keeps_qemu_and_mingw_runtime_first(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            qemu = root / "sdk/hosttools/qemu"
            qemu.mkdir(parents=True)
            (qemu / "qemu-system-i386.exe").touch()
            script = root / "env.ps1"
            script.write_text("# test activation\n", encoding="utf-8")
            tools = {
                "envScript": str(script),
                "zephyrBase": tmp,
                "sdk": str(root / "sdk"),
                "mingw": str(root / "mingw"),
            }
            with patch.object(dev, "IS_WINDOWS", True), \
                    patch.object(dev, "run", return_value=0) as run:
                self.assertEqual(dev.run_with_west(tools, ["twister"]), 0)
            runtime = os.pathsep.join([str(qemu), tools["mingw"]])
            command = run.call_args.args[0][-1]
            self.assertIn(
                f"$env:PATH={dev.powershell_quote(runtime)} + "
                "[IO.Path]::PathSeparator + $env:PATH;",
                command,
            )
            self.assertTrue(command.endswith("west 'twister'"))

    @unittest.skipUnless(os.name == "nt", "requires Windows PowerShell")
    def test_west_sees_selected_tools_and_path_after_script_overrides(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sdk = root / "sdk"
            qemu = sdk / "hosttools/qemu"
            qemu.mkdir(parents=True)
            (qemu / "qemu-system-i386.exe").touch()
            mingw = root / "mingw"
            mingw.mkdir()
            script = Path(tmp) / "site setup.ps1"
            script.write_text(
                "Set-Location -LiteralPath $PSScriptRoot\n"
                "$env:ZEPHYR_BASE='wrong'\n$env:ZEPHYR_SDK_INSTALL_DIR='wrong'\n"
                "$env:ZEPHYR_TOOLCHAIN_VARIANT='host'\n"
                "$env:PYTHONDONTWRITEBYTECODE='0'\n$env:GIT_OPTIONAL_LOCKS='1'\n"
                f"$env:PATH={dev.powershell_quote(root / 'wrong-path')}\n"
                "function west {\n"
                f"  if ((Get-Location).Path -ne {dev.powershell_quote(dev.ROOT)}) {{ exit 43 }}\n"
                "  if ($env:ZEPHYR_BASE -ne \"C:/dev's base\" -or "
                f"$env:ZEPHYR_SDK_INSTALL_DIR -ne {dev.powershell_quote(sdk.as_posix())} -or "
                "$env:ZEPHYR_TOOLCHAIN_VARIANT -ne 'zephyr' -or "
                "$env:PYTHONDONTWRITEBYTECODE -ne '1' -or "
                "$env:GIT_OPTIONAL_LOCKS -ne '0') { exit 42 }\n"
                "  $parts = $env:PATH -split [IO.Path]::PathSeparator\n"
                "  if ($parts.Count -lt 2 -or "
                f"$parts[0] -ne {dev.powershell_quote(qemu)} -or "
                f"$parts[1] -ne {dev.powershell_quote(mingw)}) {{ exit 44 }}\n"
                "}\n", encoding="utf-8")
            tools = {
                "envScript": str(script),
                "zephyrBase": "C:/dev's base",
                "sdk": str(sdk),
                "mingw": str(mingw),
            }
            self.assertEqual(dev.run_with_west(tools, ["twister"]), 0)

    def test_west_is_required_without_an_environment_script(self):
        tools = {"zephyrBase": "C:/zephyr", "sdk": "C:/sdk"}
        with patch.object(dev, "IS_WINDOWS", False), \
                patch.object(dev.shutil, "which", return_value=None):
            with self.assertRaises(SystemExit):
                dev.run_with_west(tools, ["twister"])

    def test_main_rejects_desktop_options_on_firmware_actions(self):
        self.enterContext(patch.object(dev, "find_tools", side_effect=AssertionError("dispatched")))
        self.enterContext(patch.object(dev, "run_tests", side_effect=AssertionError("recursion")))
        for action in ("firmware", "test-firmware", "test"):
            for flag, value in (("--profile", "Release"), ("--jobs", "4")):
                with self.subTest(action=action, flag=flag), \
                        patch.object(sys, "argv", ["dev.py", action, flag, value]), \
                        patch("sys.stderr", new_callable=io.StringIO) as stderr:
                    with self.assertRaises(SystemExit) as stop:
                        dev.main()
                    self.assertEqual(stop.exception.code, 2)
                    self.assertIn("only apply to desktop actions", stderr.getvalue())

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
