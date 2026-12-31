# SPDX-License-Identifier: GPL-3.0-or-later
"""Discover tools, build or clean firmware and desktop targets, and run repository checks."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "firmware"
DESKTOP = ROOT / "desktop"
BUILD = ROOT / "build"
EXPECTED_ZEPHYR = "4.5.1"
DESKTOP_PROFILES = {"Debug": "debug", "Release": "release"}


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


def tool_paths():
    """Resolve shared defaults and optional machine overrides relative to the project."""
    paths = {}
    for name in (".bianliu.json", ".bianliu.local.json"):
        config = ROOT / name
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
            paths[key] = ROOT / os.path.expanduser(value) if value else None
    return paths


def find_tools():
    paths = tool_paths()
    qt_root = (os.environ.get("BIANLIU_QT_ROOT") or paths.get("qtRoot")
               or f"{os.environ.get('SystemDrive', 'C:')}/Qt")
    zephyr_base = first_path(
        "BIANLIU_ZEPHYR_BASE",
        [os.environ.get("ZEPHYR_BASE"), paths.get("zephyrBase")],
        "VERSION",
    )
    sdk_root = first_path(
        "BIANLIU_SDK_ROOT",
        [os.environ.get("ZEPHYR_SDK_INSTALL_DIR"), paths.get("sdk")],
        "gnu/arm-zephyr-eabi/bin",
    )
    env_script = first_path("BIANLIU_ENV_SCRIPT", [paths.get("envScript")])
    qt = first_path(
        "BIANLIU_QT_DIR",
        [os.environ.get("QT_ROOT_DIR"), paths.get("qt"), f"{qt_root}/6.12.0/mingw_64"],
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
            sys.exit(f"Missing {name}; set {hints.get(name, name)} or run tools/dev.py doctor")


def run(command, env=None, cwd=ROOT):
    print("Running:", subprocess.list2cmdline([str(arg) for arg in command]), flush=True)
    return subprocess.run(
        [str(arg) for arg in command], cwd=str(cwd), env=env, check=True
    ).returncode


def firmware_env(tools):
    env = os.environ.copy()
    env.update(
        PYTHONDONTWRITEBYTECODE="1",
        GIT_OPTIONAL_LOCKS="0",
        ZEPHYR_BASE=Path(tools["zephyrBase"]).as_posix(),
        ZEPHYR_SDK_INSTALL_DIR=Path(tools["sdk"]).as_posix(),
        ZEPHYR_TOOLCHAIN_VARIANT="zephyr",
    )
    return env


def build_firmware(tools):
    need(tools, "zephyrBase", "sdk")
    if tools.get("zephyrVersion") != EXPECTED_ZEPHYR:
        sys.exit(
            f"Expected Zephyr {EXPECTED_ZEPHYR}, found {tools.get('zephyrVersion') or 'unknown'}; "
            "set BIANLIU_ZEPHYR_BASE or ZEPHYR_BASE"
        )
    script = Path(__file__).with_name("build_firmware.py")
    if os.name == "nt" and tools.get("envScript"):
        def quote(value):
            return "'" + str(value).replace("'", "''") + "'"

        code = (
            f". {quote(tools['envScript'])} | Out-Null; "
            f"& {quote(sys.executable)} -B {quote(script)} "
            f"--zephyr-base {quote(tools['zephyrBase'])} --sdk {quote(tools['sdk'])}"
        )
        env = os.environ.copy()
        env["PYTHONDONTWRITEBYTECODE"] = "1"
        env["GIT_OPTIONAL_LOCKS"] = "0"
        return run(
            ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", code],
            env=env,
        )
    return run(
        [
            sys.executable, "-B", str(script),
            "--zephyr-base", tools["zephyrBase"], "--sdk", tools["sdk"],
        ],
        env=firmware_env(tools),
    )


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
    ctest = Path(tools["cmake"]).with_name("ctest.exe" if os.name == "nt" else "ctest")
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


def is_redirected(path):
    path = Path(path)
    if path.is_symlink():
        return True
    isjunction = getattr(os.path, "isjunction", None)
    return bool(isjunction and isjunction(path))


def safe_remove(path, root=ROOT):
    path = Path(path)
    root = Path(root).resolve()
    if not path.exists():
        return False
    resolved = path.resolve()
    try:
        relative = resolved.relative_to(root)
    except ValueError:
        sys.exit(f"Refusing to remove a path outside the project: {path}")
    if relative == Path("."):
        sys.exit(f"Refusing to remove the project root: {path}")
    current = root
    for part in relative.parts:
        current = current / part
        if is_redirected(current):
            sys.exit(f"Refusing to remove a redirected path: {current}")
    if is_redirected(path):
        sys.exit(f"Refusing to remove a redirected path: {path}")
    if path.is_dir():
        shutil.rmtree(path)
    else:
        path.unlink()
    return True


def clean_firmware(firmware_dir=FIRMWARE, build_dir=BUILD, root=ROOT):
    removed = []
    firmware_dir = Path(firmware_dir)
    build_dir = Path(build_dir)
    for path in (firmware_dir / "build", build_dir / "firmware", build_dir / "cache"):
        if safe_remove(path, root):
            removed.append(path.resolve().relative_to(Path(root).resolve()).as_posix())
    if build_dir.is_dir():
        try:
            build_dir.rmdir()
            removed.append(build_dir.resolve().relative_to(Path(root).resolve()).as_posix())
        except OSError:
            pass
    return removed


def clean_desktop(profile, desktop=DESKTOP, root=ROOT):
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
    env = os.environ.copy()
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    return run(
        [
            sys.executable, "-B", "-W", "error", "-m", "unittest", "discover",
            "-s", str(ROOT / "tools"), "-p", "test_*.py", "-v",
        ],
        env=env,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "action",
        choices=[
            "doctor", "init", "firmware", "firmware-rebuild", "firmware-clean",
            "desktop", "desktop-rebuild", "desktop-clean", "desktop-test", "test",
        ],
    )
    parser.add_argument("--profile", choices=tuple(DESKTOP_PROFILES), default="Debug")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 32:
        parser.error("--jobs must be between 1 and 32")
    tools = find_tools()
    action = args.action
    if action == "doctor":
        print(json.dumps(tools, ensure_ascii=False, indent=2))
        return 0
    if action == "init":
        need(tools, "zephyrBase", "sdk")
        if tools.get("zephyrVersion") != EXPECTED_ZEPHYR:
            sys.exit(f"Expected Zephyr {EXPECTED_ZEPHYR}, found {tools.get('zephyrVersion') or 'unknown'}")
        print("工具环境检查通过；无需生成本地别名。")
        return 0
    if action == "firmware":
        return build_firmware(tools)
    if action == "firmware-rebuild":
        print("Clean firmware:", clean_firmware())
        return build_firmware(tools)
    if action == "firmware-clean":
        print("Clean firmware:", clean_firmware())
        return 0
    if action == "desktop":
        return build_desktop(tools, args.profile, args.jobs)
    if action == "desktop-rebuild":
        print(f"Clean desktop ({args.profile}):", clean_desktop(args.profile))
        return build_desktop(tools, args.profile, args.jobs)
    if action == "desktop-clean":
        print(f"Clean desktop ({args.profile}):", clean_desktop(args.profile))
        return 0
    if action == "desktop-test":
        return test_desktop(tools, args.profile)
    if action == "test":
        return run_tests()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except subprocess.CalledProcessError as exc:
        print(f"ERROR: command failed ({exc.returncode}): {exc.cmd}", file=sys.stderr)
        sys.exit(exc.returncode or 1)
