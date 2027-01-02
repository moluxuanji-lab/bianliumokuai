# SPDX-License-Identifier: GPL-3.0-or-later
"""Discover tools, build or clean firmware and desktop targets, and run repository checks."""
import argparse
import errno
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

if __package__:
    from .build_firmware import check_output_path, protected_roots, run_process, validate_layout
else:
    from build_firmware import check_output_path, protected_roots, run_process, validate_layout


ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "firmware"
DESKTOP = ROOT / "desktop"
BUILD = ROOT / "build"
IS_WINDOWS = os.name == "nt"
# Machine-specific tool paths belong in this untracked file, never in the repository.
LOCAL_TOOLS = ROOT / ".bianliu.local.json"
EXPECTED_ZEPHYR = "4.5.1"
QT_VERSION = "6.12.0"
DESKTOP_PROFILES = {"Debug": "debug", "Release": "release"}
DESKTOP_ACTIONS = {"desktop", "desktop-rebuild", "desktop-clean", "desktop-test"}
FIRMWARE_TEST_SUITES = (
    "tests/message",
    "tests/router",
    "tests/startup",
    "tests/run_led",
    "tests/can_transport",
    "tests/links",
)
# Twister scenario names expected from the module suites under tests/.
FIRMWARE_TEST_SCENARIOS = (
    "bianliu_comm.message",
    "bianliu_comm.router",
    "bianliu_comm.startup",
    "bianliu_comm.run_led",
    "bianliu_comm.can_transport",
    "bianliu_comm.links",
)
FIRMWARE_TEST_PLATFORM = "qemu_x86"
# Measured on Windows: twister drained the QEMU console at roughly 60 B/s; see test_firmware().
WINDOWS_TEST_TIMEOUT_MULTIPLIER = 6
FIRMWARE_TEST_TIMEOUT = 15 * 60


def first_path(env_name, choices, marker=None):
    raw = os.environ.get(env_name)
    candidates = [raw] if raw else list(choices)
    for value in candidates:
        if not value:
            continue
        path = Path(value)
        check = path / marker if marker else path
        if check.exists():
            return str(path.resolve())
    if raw:
        print(f"Invalid {env_name}={raw!r}; expected {marker or 'an existing path'}.", file=sys.stderr)
    return ""


def zephyr_version(zephyr_base):
    if not zephyr_base:
        return ""
    try:
        lines = (Path(zephyr_base) / "VERSION").read_text(encoding="utf-8").splitlines()[:3]
    except OSError:
        return ""
    values = {}
    for line in lines:
        if "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    return ".".join(values.get(key, "") for key in ("VERSION_MAJOR", "VERSION_MINOR", "PATCHLEVEL"))


def tool_paths(root=None):
    """Resolve shared defaults and optional machine overrides relative to the project."""
    root = Path(ROOT if root is None else root)
    paths = {}
    for name in (".bianliu.json", ".bianliu.local.json"):
        config = root / name
        if not config.is_file():
            continue
        try:
            values = json.loads(config.read_text(encoding="utf-8-sig"))
        except (OSError, ValueError) as exc:
            raise SystemExit(f"Cannot read {config}: {exc}") from None
        if not isinstance(values, dict):
            raise SystemExit(f"{config} must contain a JSON object")
        for key, value in values.items():
            if not isinstance(value, str):
                raise SystemExit(f"{config}: expected a path string for {key}")
            paths[key] = root / os.path.expanduser(value) if value else None
    return paths


def resolve_zephyr_base(paths=None, root=None):
    """Resolve the configured Zephyr source without requiring other installed tools."""
    if paths is None:
        paths = tool_paths(root)
    return first_path(
        "BIANLIU_ZEPHYR_BASE",
        [os.environ.get("ZEPHYR_BASE"), paths.get("zephyrBase")],
        "VERSION",
    )


def find_tools(local=None):
    paths = tool_paths() if local is None else local
    qt_root = (os.environ.get("BIANLIU_QT_ROOT") or paths.get("qtRoot")
               or f"{os.environ.get('SystemDrive', 'C:')}/Qt")
    zephyr_base = resolve_zephyr_base(paths)
    sdk_root = first_path(
        "BIANLIU_SDK_ROOT",
        [os.environ.get("ZEPHYR_SDK_INSTALL_DIR"), paths.get("sdk")],
        "gnu/arm-zephyr-eabi/bin",
    )
    env_script = first_path("BIANLIU_ENV_SCRIPT", [paths.get("envScript")])
    qt = first_path(
        "BIANLIU_QT_DIR",
        [os.environ.get("QT_ROOT_DIR"), paths.get("qt"), f"{qt_root}/{QT_VERSION}/mingw_64"],
    )
    cmake = first_path(
        "BIANLIU_CMAKE",
        [paths.get("cmake"), f"{qt_root}/Tools/CMake_64/bin/cmake.exe", shutil.which("cmake")],
    )
    ninja = first_path(
        "BIANLIU_NINJA",
        [paths.get("ninja"), f"{qt_root}/Tools/Ninja/ninja.exe", shutil.which("ninja")],
    )
    mingw = first_path(
        "BIANLIU_MINGW_BIN",
        [paths.get("mingw"), f"{qt_root}/Tools/mingw1510_64/bin"],
        "g++.exe",
    )
    return {
        "zephyrBase": zephyr_base,
        "zephyrVersion": zephyr_version(zephyr_base),
        "sdk": sdk_root,
        "envScript": env_script,
        "qt": qt,
        "cmake": cmake,
        "ninja": ninja,
        "mingw": mingw,
        "python": sys.executable,
        "localToolsFile": str(LOCAL_TOOLS) if LOCAL_TOOLS.is_file() else "",
    }


def need(tools, *names):
    hints = {
        "zephyrBase": "BIANLIU_ZEPHYR_BASE or ZEPHYR_BASE",
        "sdk": "BIANLIU_SDK_ROOT or ZEPHYR_SDK_INSTALL_DIR",
        "envScript": "BIANLIU_ENV_SCRIPT",
        "qt": "BIANLIU_QT_DIR or QT_ROOT_DIR",
        "cmake": "BIANLIU_CMAKE",
        "ninja": "BIANLIU_NINJA",
        "mingw": "BIANLIU_MINGW_BIN",
    }
    for name in names:
        if not tools.get(name):
            sys.exit(
                f"Missing {name}; set {hints.get(name, name)} or put it in {LOCAL_TOOLS.name}, "
                "or run tools/dev.py doctor"
            )


def run(command, env=None, cwd=ROOT, timeout=None):
    """Run a child command, raising CalledProcessError on a non-zero exit."""
    args = [str(arg) for arg in command]
    returncode, _ = run_process(args, timeout=timeout, env=env, cwd=cwd)
    if returncode != 0:
        raise subprocess.CalledProcessError(returncode, args)
    return returncode


def firmware_env(tools):
    env = zephyr_process_env()
    env.update(
        ZEPHYR_BASE=Path(tools["zephyrBase"]).as_posix(),
        ZEPHYR_SDK_INSTALL_DIR=Path(tools["sdk"]).as_posix(),
        ZEPHYR_TOOLCHAIN_VARIANT="zephyr",
    )
    return env


def zephyr_process_env():
    """Child-process environment that keeps west from writing into the Zephyr workspace."""
    env = os.environ.copy()
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["GIT_OPTIONAL_LOCKS"] = "0"
    return env


def powershell_quote(value):
    return "'" + str(value).replace("'", "''") + "'"


def run_with_west(tools, west_arguments, timeout=None):
    """Run `west <arguments>` in the Zephyr environment.

    On Windows west normally comes from the optional environment script; the
    execution-policy override applies to this one powershell.exe process only.
    """
    env = firmware_env(tools)
    windows_runtime_path = ""
    if IS_WINDOWS:
        # QEMU must load its matching MinGW runtime before unrelated DLL copies
        # from other entries already on PATH.
        qemu = Path(tools["sdk"]) / "hosttools" / "qemu"
        if (qemu / "qemu-system-i386.exe").is_file():
            extra = [str(qemu)]
            if tools.get("mingw"):
                extra.append(tools["mingw"])
            windows_runtime_path = os.pathsep.join(extra)
            env["PATH"] = os.pathsep.join([windows_runtime_path, env.get("PATH", "")])
    if IS_WINDOWS and tools.get("envScript"):
        code = f". {powershell_quote(tools['envScript'])} | Out-Null; "
        # The activation script may select its own SDK. Restore the validated choices.
        for key in ("ZEPHYR_BASE", "ZEPHYR_SDK_INSTALL_DIR", "ZEPHYR_TOOLCHAIN_VARIANT",
                    "PYTHONDONTWRITEBYTECODE", "GIT_OPTIONAL_LOCKS"):
            code += f"$env:{key}={powershell_quote(env[key])}; "
        if windows_runtime_path:
            # The activation script rewrites PATH, so put QEMU and its runtime first again.
            code += (
                f"$env:PATH={powershell_quote(windows_runtime_path)} + "
                "[IO.Path]::PathSeparator + $env:PATH; "
            )
        code += f"Set-Location -LiteralPath {powershell_quote(ROOT)} -ErrorAction Stop; "
        code += "west " + " ".join(powershell_quote(arg) for arg in west_arguments)
        return run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", code],
            env=env,
            timeout=timeout,
        )
    if not shutil.which("west"):
        sys.exit("Missing west on PATH; set BIANLIU_ENV_SCRIPT or install west")
    return run(["west", *west_arguments], env=env, timeout=timeout)


def check_zephyr_version(tools):
    need(tools, "zephyrBase")
    if tools.get("zephyrVersion") != EXPECTED_ZEPHYR:
        sys.exit(
            f"Expected Zephyr {EXPECTED_ZEPHYR}, found {tools.get('zephyrVersion') or 'unknown'}; "
            "set BIANLIU_ZEPHYR_BASE or ZEPHYR_BASE"
        )


def build_firmware(tools):
    check_zephyr_version(tools)
    need(tools, "sdk")
    script = Path(__file__).with_name("build_firmware.py")
    if IS_WINDOWS and tools.get("envScript"):
        code = (
            f". {powershell_quote(tools['envScript'])} | Out-Null; "
            f"& {powershell_quote(sys.executable)} -B {powershell_quote(script)} "
            f"--zephyr-base {powershell_quote(tools['zephyrBase'])} "
            f"--sdk {powershell_quote(tools['sdk'])}"
        )
        return run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", code],
            env=zephyr_process_env(),
        )
    return run(
        [
            sys.executable, "-B", str(script),
            "--zephyr-base", tools["zephyrBase"], "--sdk", tools["sdk"],
        ],
        env=firmware_env(tools),
    )


def read_twister_suites(path, expected_suites):
    try:
        with open(path, encoding="utf-8") as stream:
            report = json.load(stream)
    except (OSError, ValueError) as exc:
        sys.exit(f"Cannot read the twister report {path}: {exc}")
    suites = report.get("testsuites") if isinstance(report, dict) else None
    if not isinstance(suites, list) or not all(isinstance(s, dict) for s in suites):
        sys.exit(f"Invalid testsuites in {path}")
    by_name = {}
    for suite in suites:
        name = suite.get("name")
        if not isinstance(name, str) or not name or name in by_name:
            sys.exit(f"Missing or duplicate suite name in {path}: {name!r}")
        cases = suite.get("testcases")
        if not isinstance(cases, list) or not cases:
            sys.exit(f"{name}: no test case reported in {path}")
        identifiers = set()
        for case in cases:
            identifier = case.get("identifier") if isinstance(case, dict) else None
            if not isinstance(identifier, str) or not identifier.strip() or identifier in identifiers:
                sys.exit(f"{name}: missing or duplicate identifier in {path}: {identifier!r}")
            identifiers.add(identifier)
        by_name[name] = suite
    if sorted(by_name) != sorted(expected_suites):
        sys.exit(f"expected suites {sorted(expected_suites)}, {path} has {sorted(by_name)}")
    return by_name


def verify_twister_report(path, expected_suites=FIRMWARE_TEST_SCENARIOS):
    """Match QEMU results to Twister's plan, including cases that never ran."""
    suites = read_twister_suites(path, expected_suites)
    plan = read_twister_suites(Path(path).with_name("testplan.json"), expected_suites)
    problems = []
    executed = 0
    for name, suite in suites.items():
        expected = plan[name]
        platform = suite.get("platform")
        if (platform != expected.get("platform") or not isinstance(platform, str)
                or platform.partition("/")[0] != FIRMWARE_TEST_PLATFORM):
            problems.append(f"{name}: unexpected platform {platform!r}")
        if not expected.get("run_id") or suite.get("run_id") != expected["run_id"]:
            problems.append(f"{name}: run_id does not match the test plan")
        planned = {case["identifier"] for case in expected["testcases"]}
        actual = {case["identifier"] for case in suite["testcases"]}
        if planned != actual:
            problems.append(f"{name}: missing {sorted(planned - actual)}, "
                            f"unexpected {sorted(actual - planned)}")
        if suite.get("status") != "passed":
            problems.append(f"{suite.get('name')}: suite {suite.get('status')} "
                            f"({suite.get('reason')})")
        for case in suite["testcases"]:
            if case.get("status") == "passed":
                executed += 1
            else:
                problems.append(f"{suite.get('name')}/{case.get('identifier')}: "
                                f"{case.get('status')} ({case.get('reason')})")
    if not executed:
        problems.insert(0, "no test case executed (twister only builds the tests when it cannot "
                           "find the simulator on PATH)")
    if problems:
        sys.exit("Firmware tests did not all run and pass:\n  " + "\n  ".join(problems))


def report_stamp(path):
    try:
        stat = path.stat()
    except FileNotFoundError:
        return None
    return stat.st_ino, stat.st_mtime_ns, stat.st_size


def test_firmware(tools):
    """Run the module suites with Twister under QEMU."""
    check_zephyr_version(tools)
    need(tools, "sdk")
    outdir = ROOT / "build" / "twister-out"
    cache = ROOT / "build" / "test-cache"
    report = outdir / "twister.json"
    try:
        validate_layout(tools["zephyrBase"], app=ROOT,
                        outputs=(outdir, report, outdir / "testplan.json", cache,
                                 cache / "ToolchainCapabilityDatabase"))
    except RuntimeError as exc:
        sys.exit(str(exc))
    arguments = ["twister"]
    for suite in FIRMWARE_TEST_SUITES:
        arguments += ["-T", suite]
    # Short junction-linked build paths keep Windows below the MAX_PATH limit.
    arguments += [
        "-p", FIRMWARE_TEST_PLATFORM, "--outdir", outdir.relative_to(ROOT).as_posix(),
        "--short-build-path", "-x", f"USER_CACHE_DIR:PATH={cache.as_posix()}",
    ]
    if IS_WINDOWS:
        # Measured with this Twister version: its Windows handler reads the QEMU console
        # one byte at a time, so about 5 KiB of ztest output took over a minute to arrive
        # although the suite ran in seconds. One suite at a time roughly halved that.
        # Widen twister's per-test timeout to cover the slower console drain.
        arguments += [
            "--jobs", "1", "--timeout-multiplier", str(WINDOWS_TEST_TIMEOUT_MULTIPLIER),
        ]
    previous = report_stamp(report)
    run_with_west(tools, arguments, timeout=FIRMWARE_TEST_TIMEOUT)
    if previous and report_stamp(report) == previous:
        sys.exit("Twister did not generate a new report")
    verify_twister_report(report)
    return 0


def desktop_env(tools):
    env = os.environ.copy()
    extra = []
    if tools.get("qt"):
        extra.append(str(Path(tools["qt"]) / "bin"))
    if tools.get("mingw"):
        extra.append(tools["mingw"])
    for key in ("cmake", "ninja"):
        if tools.get(key):
            extra.append(str(Path(tools[key]).parent))
    env["PATH"] = os.pathsep.join(extra + [env.get("PATH", "")])
    if tools.get("qt"):
        env["CMAKE_PREFIX_PATH"] = tools["qt"]
    if tools.get("mingw"):
        for var, exe in (("CC", "gcc.exe"), ("CXX", "g++.exe")):
            compiler = Path(tools["mingw"]) / exe
            if compiler.is_file():
                env[var] = str(compiler)
    return env


def build_desktop(tools, profile, jobs):
    need(tools, "qt", "cmake", "ninja")
    preset = DESKTOP_PROFILES[profile]
    env = desktop_env(tools)
    run([tools["cmake"], "--preset", preset], env=env, cwd=DESKTOP)
    return run(
        [tools["cmake"], "--build", "--preset", preset, "--parallel", str(jobs)],
        env=env,
        cwd=DESKTOP,
    )


def test_desktop(tools, profile):
    need(tools, "cmake")
    ctest = Path(tools["cmake"]).with_name("ctest.exe" if IS_WINDOWS else "ctest")
    executable = str(ctest) if ctest.exists() else (shutil.which("ctest") or "ctest")
    env = desktop_env(tools)
    env["QT_QPA_PLATFORM"] = "offscreen"
    return run(
        [
            executable, "--test-dir", DESKTOP / "build" / DESKTOP_PROFILES[profile],
            "--output-on-failure", "--no-tests=error",
        ],
        env=env,
        cwd=DESKTOP,
    )


def check_clean_path(path, root, zephyr_base=None):
    """Refuse a cleanup target outside the project or inside a protected workspace."""
    try:
        if zephyr_base is None:
            zephyr_base = resolve_zephyr_base(root=root)
        check_output_path(path, root, protected_roots(zephyr_base))
    except RuntimeError as exc:
        sys.exit(str(exc))


def safe_remove(path, root=None, zephyr_base=None):
    path = Path(path)
    root = ROOT if root is None else root
    check_clean_path(path, root, zephyr_base)
    if not path.exists():
        return False
    if path.is_dir():
        shutil.rmtree(path)
    else:
        path.unlink()
    return True


def clean_firmware(firmware_dir=None, build_dir=None, root=None, zephyr_base=None):
    removed = []
    root = Path(ROOT if root is None else root)
    firmware_dir = Path(FIRMWARE if firmware_dir is None else firmware_dir)
    build_dir = Path(BUILD if build_dir is None else build_dir)
    if zephyr_base is None:
        zephyr_base = resolve_zephyr_base(root=root)
    targets = (firmware_dir / "build", build_dir / "firmware", build_dir / "cache")
    # Reject the entire operation before deleting even the first valid directory.
    for path in (build_dir, *targets):
        check_clean_path(path, root, zephyr_base)
    for path in targets:
        if safe_remove(path, root, zephyr_base):
            removed.append(path.resolve().relative_to(Path(root).resolve()).as_posix())
    if build_dir.is_dir():
        try:
            build_dir.rmdir()
            removed.append(build_dir.resolve().relative_to(Path(root).resolve()).as_posix())
        except OSError as exc:
            if exc.errno not in (errno.ENOTEMPTY, errno.EEXIST, errno.ENOENT) and (
                    getattr(exc, "winerror", None) != 145):
                raise RuntimeError(
                    f"Cannot remove firmware build directory {build_dir}: {exc}"
                ) from exc
    return removed


def clean_desktop(profile, desktop=None, root=None):
    desktop = Path(DESKTOP if desktop is None else desktop)
    root = Path(ROOT if root is None else root)
    path = Path(desktop) / "build" / DESKTOP_PROFILES[profile]
    cache = path / "CMakeCache.txt"
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("CMAKE_HOME_DIRECTORY:INTERNAL="):
                home = Path(line.split("=", 1)[1].strip())
                if home.resolve() != Path(desktop).resolve():
                    sys.exit(f"Refusing to clean desktop build configured for {home}")
                break
    return safe_remove(path, root)


def run_tests():
    return run([sys.executable, "-B", "-W", "error", "-m", "unittest", "discover",
                "-s", str(ROOT / "tools"), "-p", "test_*.py", "-v"], env=zephyr_process_env())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "action",
        choices=[
            "doctor", "init", "firmware", "firmware-rebuild", "firmware-clean", "test-firmware",
            "desktop", "desktop-rebuild", "desktop-clean", "desktop-test", "test",
        ],
    )
    parser.add_argument("--profile", choices=tuple(DESKTOP_PROFILES),
                        help="desktop build profile; desktop actions only")
    parser.add_argument("--jobs", type=int,
                        help="parallel desktop build jobs, 1 to 32; desktop actions only")
    args = parser.parse_args()
    if args.action not in DESKTOP_ACTIONS and (args.profile is not None or args.jobs is not None):
        parser.error("--profile and --jobs only apply to desktop actions")
    if args.jobs is not None and not 1 <= args.jobs <= 32:
        parser.error("--jobs must be between 1 and 32")
    profile = args.profile or "Debug"
    jobs = args.jobs if args.jobs is not None else 4
    action = args.action
    if action == "test":
        return run_tests()
    if action == "firmware-clean":
        print("Clean firmware:", clean_firmware())
        return 0
    if action == "desktop-clean":
        print(f"Clean desktop ({profile}):", clean_desktop(profile))
        return 0

    tools = find_tools()
    if action == "doctor":
        print(json.dumps(tools, ensure_ascii=False, indent=2))
        return 0
    if action == "init":
        need(tools, "zephyrBase", "sdk")
        check_zephyr_version(tools)
        print("工具环境检查通过；无需生成本地别名。")
        return 0
    if action == "firmware":
        return build_firmware(tools)
    if action == "firmware-rebuild":
        print("Clean firmware:", clean_firmware(zephyr_base=tools.get("zephyrBase")))
        return build_firmware(tools)
    if action == "test-firmware":
        return test_firmware(tools)
    if action == "desktop":
        return build_desktop(tools, profile, jobs)
    if action == "desktop-rebuild":
        print(f"Clean desktop ({profile}):", clean_desktop(profile))
        return build_desktop(tools, profile, jobs)
    if action == "desktop-test":
        return test_desktop(tools, profile)
    return 0


def cli():
    try:
        return main()
    except subprocess.CalledProcessError as exc:
        print(f"ERROR: command failed ({exc.returncode}): {exc.cmd}", file=sys.stderr)
        return exc.returncode or 1
    except (RuntimeError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(cli())
