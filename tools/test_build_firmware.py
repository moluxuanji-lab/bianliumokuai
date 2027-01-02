# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline tests for tools/build_firmware.py Workbench-compatible build parameters."""
import errno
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
import build_firmware
import release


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

    def test_cached_settings(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "CMakeCache.txt").write_text(
                "BOARD:STRING=bianliu_comm_f765vg\n", encoding="utf-8"
            )
            self.assertEqual(build_firmware.cached_settings(build), {"BOARD": "bianliu_comm_f765vg"})
            self.assertEqual(build_firmware.cached_settings(build / "missing"), {})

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


class ProcessExecution(unittest.TestCase):
    def test_run_returns_output_and_rejects_nonzero_exit(self):
        script = "print('alpha'); print('beta')"
        output = build_firmware.run(
            [sys.executable, "-B", "-c", script], timeout=15
        )
        self.assertIn("alpha\nbeta\n", output)

        with self.assertRaisesRegex(RuntimeError, r"Command failed \(7\)"):
            build_firmware.run(
                [sys.executable, "-B", "-c", "import sys; print('before'); sys.exit(7)"],
                timeout=15,
            )

    def test_timeout_kills_the_command_and_raises_promptly(self):
        start = time.monotonic()
        with self.assertRaisesRegex(RuntimeError, r"Timed out after 0\.2s"):
            build_firmware.run(
                [sys.executable, "-B", "-c", "import time; time.sleep(30)"],
                timeout=0.2,
            )
        self.assertLess(time.monotonic() - start, 8)

    def test_windows_taskkill_failure_falls_back_and_is_reported(self):
        class FakeProcess:
            pid = 4242

            def __init__(self):
                self.killed = False

            def kill(self):
                self.killed = True

            def wait(self, timeout=None):
                return 0

        process = FakeProcess()
        failed = subprocess.CompletedProcess(
            ["taskkill"], 5, stdout=b"", stderr=b"access denied"
        )
        with patch.object(build_firmware.os, "name", "nt"), \
                patch.object(build_firmware.subprocess, "run", return_value=failed) as taskkill:
            problems = build_firmware._terminate_process_tree(process, timeout=1)
        self.assertTrue(process.killed)
        self.assertIn("taskkill exited 5: access denied", problems)
        self.assertEqual(taskkill.call_args.args[0], ["taskkill", "/PID", "4242", "/T", "/F"])
        self.assertEqual(taskkill.call_args.kwargs["timeout"], 1)

    def test_posix_process_group_already_gone_is_not_a_cleanup_failure(self):
        class ExitedProcess:
            pid = 4244

            def __init__(self):
                self.killed = False

            def kill(self):
                self.killed = True

            def wait(self, timeout=None):
                return 0

        process = ExitedProcess()
        with patch.object(build_firmware.os, "name", "posix"), \
                patch.object(build_firmware.signal, "SIGKILL", 9, create=True), \
                patch.object(build_firmware.os, "killpg", create=True,
                             side_effect=ProcessLookupError) as killpg:
            problems = build_firmware._terminate_process_tree(process, timeout=1)
        self.assertEqual(problems, [])
        self.assertFalse(process.killed)
        killpg.assert_called_once_with(4244, 9)

    def test_cleanup_failure_is_bounded_and_included_in_timeout_error(self):
        class NeverExits:
            pid = 4243

            def __init__(self):
                self.stdout = iter(())
                self.returncode = None
                self.wait_calls = 0

            def kill(self):
                raise PermissionError("access denied")

            def wait(self, timeout=None):
                self.wait_calls += 1
                if timeout is not None:
                    raise subprocess.TimeoutExpired(["fake"], timeout)
                return 0

        process = NeverExits()
        failed = subprocess.CompletedProcess(["taskkill"], 1, stdout=b"", stderr=b"denied")
        with patch.object(build_firmware.os, "name", "nt"), \
                patch.object(build_firmware.subprocess, "run", return_value=failed), \
                patch.object(build_firmware.subprocess, "Popen", return_value=process), \
                patch.object(build_firmware, "PROCESS_CLEANUP_TIMEOUT", 0.01):
            with self.assertRaises(RuntimeError) as caught:
                build_firmware.run_process(["fake-command"], timeout=0.01)
        message = str(caught.exception)
        self.assertIn("Timed out after 0.01s: fake-command", message)
        self.assertIn("taskkill exited 1: denied", message)
        self.assertIn("direct process kill failed: access denied", message)
        self.assertIn("process did not exit within 0.01s after direct kill", message)
        self.assertEqual(process.wait_calls, 3)

    def test_interruption_terminates_the_process_tree_and_is_reraised(self):
        class InterruptedProcess:
            pid = 4245

            def __init__(self):
                self.stdout = iter(())
                self.returncode = None

            def wait(self, timeout=None):
                raise KeyboardInterrupt

        process = InterruptedProcess()
        with patch.object(build_firmware.subprocess, "Popen", return_value=process), \
                patch.object(build_firmware, "_terminate_process_tree",
                             return_value=[]) as terminate:
            with self.assertRaises(KeyboardInterrupt):
                build_firmware.run_process(["fake-command"], timeout=30)
        terminate.assert_called_once_with(process, timeout=build_firmware.PROCESS_CLEANUP_TIMEOUT)

    def test_interruption_keeps_cleanup_failure_as_an_exception_note(self):
        class InterruptedProcess:
            pid = 4246

            def __init__(self):
                self.stdout = iter(())
                self.returncode = None

            def wait(self, timeout=None):
                raise KeyboardInterrupt

        with patch.object(build_firmware.subprocess, "Popen", return_value=InterruptedProcess()), \
                patch.object(build_firmware, "_terminate_process_tree",
                             return_value=["cleanup failure"]):
            with self.assertRaises(KeyboardInterrupt) as caught:
                build_firmware.run_process(["fake-command"], timeout=30)
        self.assertIn("Process cleanup failed: cleanup failure", caught.exception.__notes__)

    def test_output_reader_always_signals_end_of_stream(self):
        class BadCloseOutput:
            def __iter__(self):
                return iter(("line\n",))

            def close(self):
                raise OSError("close failed")

        class ExitedProcess:
            pid = 4247

            def __init__(self):
                self.stdout = BadCloseOutput()
                self.returncode = 0

            def wait(self, timeout=None):
                return 0

        with patch.object(build_firmware.subprocess, "Popen", return_value=ExitedProcess()):
            returncode, output = build_firmware.run_process(["fake-command"], timeout=1)
        self.assertEqual(returncode, 0)
        self.assertEqual(output, "line\n")


class WarningsLayoutAndVersion(unittest.TestCase):
    def test_every_tool_warning_format_is_detected(self):
        reported = [
            "WARNING: missing dependency",
            "Warning: deprecated property",
            "warning: attempt to assign the value 'y' to the undefined symbol FOO",
            "C:/src/main.c:42:5: warning: unused variable 'x' [-Wunused-variable]",
            "CMake Warning (dev) at CMakeLists.txt:5 (message):",
            "CMake Deprecation Warning at deps/zephyr/CMakeLists.txt:1 (cmake_minimum_required):",
            "build/zephyr/zephyr.dts:214.5-12: Warning (ranges_format): empty ranges",
            "ninja: warning: multiple rules generate",
        ]
        quiet = [
            "[12/198] Building C object CMakeFiles/app.dir/src/main.c.obj",
            "-- Cache files will be written to: C:/proj/firmware/build/workbench-cache",
            "ninja: no work to do.",
            "-- Configuring done (5.0s)",
        ]

        self.assertEqual(build_firmware.find_warnings("\n".join(reported + quiet)), reported)
        self.assertEqual(build_firmware.find_warnings("\n".join(quiet)), [])

    def test_build_report_version_comes_from_the_release_parser(self):
        self.assertEqual(build_firmware.app_version(), release.project_version())
        with patch.object(release, "project_version", side_effect=SystemExit(1)):
            with self.assertRaises(SystemExit):
                build_firmware.app_version()

    def test_unreadable_output_directory_fails_with_path_and_reason(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / "firmware"
            output = app / "build" / "primary"
            output.mkdir(parents=True)
            denied = PermissionError(errno.EACCES, "permission denied", str(output))
            with patch.object(build_firmware.Path, "iterdir", side_effect=denied):
                with self.assertRaises(RuntimeError) as caught:
                    build_firmware.check_output_tree(output, app, set())
            message = str(caught.exception)
            self.assertIn(str(output.resolve()), message)
            self.assertIn("permission denied", message)

    def test_layout_guard_protects_the_zephyr_workspace(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            workspace = base / "readonly" / "ws"
            zephyr_base = workspace / "deps" / "zephyr"
            zephyr_base.mkdir(parents=True)
            (workspace / ".west").mkdir()
            outside_app = base / "project" / "firmware"
            outside_app.mkdir(parents=True)
            inside_app = workspace / "project" / "firmware"
            inside_app.mkdir(parents=True)

            with patch.dict(os.environ, {}, clear=True):
                build_firmware.validate_layout(zephyr_base, app=outside_app)
                with self.assertRaises(RuntimeError):
                    build_firmware.validate_layout(zephyr_base, app=inside_app)
                # Zephyr itself nested inside the application is refused as well.
                with self.assertRaises(RuntimeError):
                    build_firmware.validate_layout(outside_app, app=outside_app)
            with patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(base / "project")}):
                with self.assertRaises(RuntimeError):
                    build_firmware.validate_layout(zephyr_base, app=outside_app)
                with self.assertRaises(RuntimeError):
                    build_firmware.validate_layout(zephyr_base, app=inside_app)
            with self.assertRaises(RuntimeError):
                build_firmware.validate_layout(zephyr_base, app=outside_app,
                                               readonly_root=base / "project")

    def test_build_rejects_escaping_config_before_running_west(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app = root / "firmware"
            app.mkdir()
            base = root / "readonly/ws/deps/zephyr"
            build_firmware.validate_layout(base, app, outputs=(app / "build/primary",))
            for name in ("../src", "nested/primary", str(root / "outside")):
                config = {"name": name, "board": "test"}
                with self.subTest(name=name), patch.object(build_firmware, "APP", app), \
                        patch.object(build_firmware, "ROOT", root), \
                        patch.object(build_firmware, "load_workbench_config", return_value=config), \
                        patch.object(build_firmware, "west_executable", return_value="west"), \
                        patch.object(build_firmware, "run") as run:
                    with self.assertRaisesRegex(RuntimeError, "Invalid Workbench build configuration"):
                        build_firmware.build_firmware(base, root / "sdk")
                    run.assert_not_called()

    def test_incremental_build_checks_cache_and_stops_on_west_warning(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        app = root / "firmware"
        build = app / "build/primary"
        build.mkdir(parents=True)
        base = root / "readonly/ws/deps/zephyr"
        cache = build / "CMakeCache.txt"
        self.enterContext(patch.object(build_firmware, "ROOT", root))
        self.enterContext(patch.object(build_firmware, "APP", app))
        self.enterContext(patch.object(build_firmware, "west_executable", return_value="west"))
        run = self.enterContext(patch.object(build_firmware, "run", return_value="warning: bad Kconfig"))
        board = f"BOARD:STRING={build_firmware.DEFAULT_BOARD}\n"
        for key in ("USER_CACHE_DIR", "ZEPHYR_TOOLCHAIN_CAPABILITY_CACHE_DIR"):
            cache.write_text(f"{board}{key}:PATH={base.as_posix()}/.cache\n", encoding="utf-8")
            with self.subTest(key=key), self.assertRaisesRegex(RuntimeError, "Expected a path below"):
                build_firmware.build_firmware(base, root / "sdk")
            run.assert_not_called()
        (build / "CMakeFiles/pkgRedirects").mkdir(parents=True)
        (build / "modules/picolibc").mkdir(parents=True)
        (build / "modules/picolibc/generated.h").write_text("", encoding="utf-8")
        cache.write_text(f"{board}USER_CACHE_DIR:PATH={app.as_posix()}/build/workbench-cache\n",
                         encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Build emitted 1 warning"):
            build_firmware.build_firmware(base, root / "sdk")
        run.assert_called_once()
        self.assertNotIn("--cmake", run.call_args.args[0])

    def test_incremental_build_rejects_redirected_generated_dirs_before_west(self):
        for relative in (
                "build/primary/modules/picolibc",
                "build/primary/CMakeFiles/pkgRedirects",
                "build/primary/sysbuild/app/zephyr",
                "build/workbench-cache/nested/cache"):
            with tempfile.TemporaryDirectory() as tmp, self.subTest(relative=relative):
                root = Path(tmp).resolve()
                app = root / "firmware"
                build = app / "build/primary"
                build.mkdir(parents=True)
                cache = build / "CMakeCache.txt"
                cache.write_text(
                    f"BOARD:STRING={build_firmware.DEFAULT_BOARD}\n"
                    f"USER_CACHE_DIR:PATH={app.as_posix()}/build/workbench-cache\n",
                    encoding="utf-8",
                )
                workspace = root / "readonly/ws"
                workspace.mkdir(parents=True)
                link = app / relative
                link.parent.mkdir(parents=True, exist_ok=True)
                if os.name == "nt":
                    import _winapi
                    _winapi.CreateJunction(str(workspace), str(link))
                else:
                    link.symlink_to(workspace, target_is_directory=True)
                base = workspace / "deps/zephyr"
                with patch.object(build_firmware, "ROOT", root), \
                        patch.object(build_firmware, "APP", app), \
                        patch.object(build_firmware, "west_executable") as west, \
                        patch.object(build_firmware, "run") as run:
                    with self.assertRaisesRegex(RuntimeError, "redirected path"):
                        build_firmware.build_firmware(base, root / "sdk")
                west.assert_not_called()
                run.assert_not_called()

    def test_redirected_firmware_outputs_are_rejected_before_west(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            workspace = root / "readonly" / "ws"
            (workspace / ".west").mkdir(parents=True)
            build_firmware.validate_layout(workspace / "zephyr", app=root / "firmware",
                                           outputs=(root / "firmware/build/primary",))
            for name in (".", "build", "build/primary", "build/primary/zephyr",
                         "build/primary/CMakeCache.txt", "build/workbench-cache",
                         "build/workbench-cache/ToolchainCapabilityDatabase"):
                app = root / name.replace("/", "-") / "firmware"
                link = app / name
                link.parent.mkdir(parents=True, exist_ok=True)
                if os.name == "nt":
                    import _winapi
                    _winapi.CreateJunction(str(workspace), str(link))
                else:
                    link.symlink_to(workspace, target_is_directory=True)
                with self.subTest(name=name), patch.object(build_firmware, "APP", app), \
                        patch.object(build_firmware, "ROOT", app.parent), \
                        patch.object(build_firmware, "west_executable", return_value="west"), \
                        patch.object(build_firmware, "run") as run:
                    with self.assertRaisesRegex(RuntimeError, "redirected path"):
                        build_firmware.build_firmware(workspace / "zephyr", root / "sdk")
                    run.assert_not_called()


class ReadOnlyProtection(unittest.TestCase):
    def test_default_root_is_derived_from_zephyr_base(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ):
            os.environ.pop("BIANLIU_READONLY_ROOT", None)
            readonly_root = Path(tmp) / "zephyr_workspace"
            workspace = readonly_root / "zephyrproject"
            (workspace / ".west").mkdir(parents=True)
            zephyr_base = workspace / "deps" / "zephyr"
            self.assertEqual(build_firmware.resolve_readonly_root(zephyr_base), readonly_root.resolve())

    def test_derived_root_uses_actual_west_workspace_depth(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ):
            os.environ.pop("BIANLIU_READONLY_ROOT", None)
            root = Path(tmp)
            workspace = root / "_temp" / "zephyr_ws"
            (workspace / ".west").mkdir(parents=True)
            zephyr_base = workspace / "zephyr"
            app = root / "bianliumokuai" / "bianliumokuai"
            self.assertEqual(build_firmware.resolve_readonly_root(zephyr_base), workspace.parent.resolve())
            build_firmware.validate_layout(zephyr_base, app)

    def test_missing_west_marker_falls_back_to_source_workspace(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ):
            os.environ.pop("BIANLIU_READONLY_ROOT", None)
            source_workspace = Path(tmp) / "zephyr_workspace" / "zephyrproject"
            zephyr_base = source_workspace / "deps" / "zephyr"
            self.assertEqual(
                build_firmware.resolve_readonly_root(zephyr_base), source_workspace.resolve()
            )
            with self.assertRaisesRegex(RuntimeError, "outside the read-only Zephyr workspace"):
                build_firmware.validate_layout(zephyr_base, source_workspace / "app")

    def test_environment_overrides_derived_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            readonly_root = Path(tmp) / "workspace"
            zephyr_base = readonly_root / "zephyrproject" / "deps" / "zephyr"
            override = Path(tmp) / "override"
            with patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(override)}):
                self.assertEqual(build_firmware.resolve_readonly_root(zephyr_base), override.resolve())

    def test_layout_rejects_app_inside_derived_readonly_root(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ):
            os.environ.pop("BIANLIU_READONLY_ROOT", None)
            readonly_root = Path(tmp) / "zephyr_workspace"
            workspace = readonly_root / "zephyrproject"
            (workspace / ".west").mkdir(parents=True)
            zephyr_base = workspace / "deps" / "zephyr"
            for app in (readonly_root / "app", readonly_root / "myboarads" / "app"):
                with self.assertRaisesRegex(RuntimeError, "outside the read-only Zephyr workspace"):
                    build_firmware.validate_layout(zephyr_base, app)

    def test_layout_rejects_source_workspace_and_zephyr_base_inside_app_when_overridden(self):
        with tempfile.TemporaryDirectory() as tmp:
            readonly_root = Path(tmp) / "zephyr_workspace"
            source_workspace = readonly_root / "zephyrproject"
            zephyr_base = source_workspace / "deps" / "zephyr"
            unrelated_app = Path(tmp) / "application"
            override = Path(tmp) / "unrelated_override"
            with patch.dict(os.environ, {"BIANLIU_READONLY_ROOT": str(override)}):
                with self.assertRaisesRegex(RuntimeError, "outside the read-only Zephyr workspace"):
                    build_firmware.validate_layout(zephyr_base, override / "app")
                with self.assertRaisesRegex(RuntimeError, "outside the read-only Zephyr workspace"):
                    build_firmware.validate_layout(zephyr_base, source_workspace / "app")
                with self.assertRaisesRegex(RuntimeError, "outside the read-only Zephyr workspace"):
                    build_firmware.validate_layout(zephyr_base, readonly_root)
                build_firmware.validate_layout(zephyr_base, unrelated_app)


if __name__ == "__main__":
    unittest.main()
