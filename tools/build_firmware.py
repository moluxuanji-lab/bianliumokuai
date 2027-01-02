# SPDX-License-Identifier: GPL-3.0-or-later
"""Build firmware with the active Workbench build configuration and verify firmware size."""
import argparse
import json
import os
from pathlib import Path
import queue
import re
import shutil
import signal
import stat
import subprocess
import sys
import threading
import time

if __package__:
    from . import release
else:
    import release


ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "firmware"
DEFAULT_CONFIG_NAME = "primary"
DEFAULT_BOARD = "bianliu_comm_f765vg"
EXPECTED_ZEPHYR = "4.5.1"
# Kconfig prints "warning: ...", GCC prefixes each diagnostic with
# "file:line:column: warning:", dtc prints "Warning (check_name): ..." and CMake
# prints "CMake Warning at ..." or "CMake Deprecation Warning at ...".
WARNING_PATTERN = re.compile(
    r"\b(?i:warning):|CMake\s+(?:Deprecation\s+)?Warning|(?<![\w-])Warning\s*\(")
PROCESS_CLEANUP_TIMEOUT = 5


def load_workbench_config(app=APP):
    """Read the first active build configuration from firmware/.vscode/settings.json."""
    name = DEFAULT_CONFIG_NAME
    board = DEFAULT_BOARD
    sysbuild = False
    settings_path = Path(app) / ".vscode" / "settings.json"
    if settings_path.is_file():
        try:
            settings = json.loads(settings_path.read_text(encoding="utf-8"))
        except (json.JSONDecodeError, OSError) as exc:
            raise RuntimeError(f"Cannot parse Workbench settings {settings_path}: {exc}") from None
        configs = settings.get("zephyr-workbench.build.configurations") if isinstance(settings, dict) else None
        if isinstance(configs, list):
            valid = [
                item for item in configs
                if isinstance(item, dict) and isinstance(item.get("name"), str) and item["name"].strip()
            ]
            if valid:
                active = [item for item in valid if str(item.get("active", "")).lower() == "true"]
                selected = active[0] if active else valid[0]
                name = selected["name"].strip()
                if isinstance(selected.get("board"), str) and selected["board"].strip():
                    board = selected["board"].strip()
                if "sysbuild" in selected:
                    sysbuild = str(selected.get("sysbuild")).lower() == "true"
    return {"name": name, "board": board, "sysbuild": sysbuild}


def west_workspace(zephyr_base):
    base = Path(zephyr_base).resolve()
    for candidate in (base, *base.parents):
        if (candidate / ".west").is_dir():
            return candidate
    return None


def resolve_readonly_root(zephyr_base):
    override = os.environ.get("BIANLIU_READONLY_ROOT")
    if override is not None:
        return Path(override).resolve()
    zephyr_root = Path(zephyr_base).resolve()
    workspace = west_workspace(zephyr_root)
    if workspace is not None:
        return workspace.parent
    return zephyr_root.parents[1]


def build_env(zephyr_base, sdk):
    env = os.environ.copy()
    zephyr_root = Path(zephyr_base).resolve()
    sdk_root = Path(sdk).resolve()
    workspace = west_workspace(zephyr_root)
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["GIT_OPTIONAL_LOCKS"] = "0"
    env["ZEPHYR_BASE"] = str(zephyr_root)
    env["ZEPHYR_SDK_INSTALL_DIR"] = str(sdk_root)
    env["ZEPHYR_TOOLCHAIN_VARIANT"] = "zephyr"
    if workspace is not None:
        env["ZEPHYR_PROJECT_DIRECTORY"] = str(workspace)
    return env


def west_executable():
    executable = shutil.which("west") or shutil.which("west.exe")
    if not executable:
        raise RuntimeError(
            "Cannot find west on PATH; source the Zephyr environment script "
            "(BIANLIU_ENV_SCRIPT) or install west"
        )
    return executable


def find_warnings(output):
    """Return every build-output line that reports a warning in any tool's format."""
    return [line for line in output.splitlines() if WARNING_PATTERN.search(line)]


def checked_project_path(path, root):
    """Check original components before resolving links, including links back into root."""
    path = Path(path).absolute()
    root = Path(root).absolute()
    if not path.is_relative_to(root) or path == root:
        raise RuntimeError(f"Expected a path below {root}: {path}")
    relative = path.relative_to(root)
    current = root
    for part in relative.parts:
        current /= part
        if part == ".." or current.is_symlink() or (
                hasattr(os.path, "isjunction") and os.path.isjunction(current)):
            raise RuntimeError(f"Refusing redirected path: {current}")
    resolved = path.resolve()
    if resolved != root.resolve() / relative:
        raise RuntimeError(f"Unexpected resolved path: {path} -> {resolved}")
    return resolved


def protected_roots(zephyr_base=None):
    """Return workspaces whose contents project tools must never write."""
    roots = set()
    home = os.environ.get("USERPROFILE") or os.environ.get("HOME")
    if home:
        roots.add((Path(home) / "zephyr_workspace").resolve())
    if os.environ.get("BIANLIU_READONLY_ROOT"):
        roots.add(Path(os.environ["BIANLIU_READONLY_ROOT"]).resolve())
    if zephyr_base:
        base = Path(zephyr_base).resolve()
        if len(base.parents) < 2:
            raise RuntimeError(f"Invalid Zephyr source layout: {base}")
        roots.update((resolve_readonly_root(base), base.parents[1], west_workspace(base) or base))
    return roots


def check_output_path(path, root, protected):
    target = checked_project_path(path, root)
    if any(target.is_relative_to(p) or p.is_relative_to(target) for p in protected):
        raise RuntimeError(f"Build output overlaps a read-only workspace: {target}")
    return target


def check_output_tree(path, root, protected):
    """Check every existing entry below an output root without following links."""
    resolved = check_output_path(path, root, protected)
    try:
        mode = resolved.stat().st_mode
    except FileNotFoundError:
        return
    except OSError as exc:
        raise RuntimeError(f"Cannot inspect build output directory {resolved}: {exc}") from exc
    if not stat.S_ISDIR(mode):
        return
    pending = [resolved]
    while pending:
        directory = pending.pop()
        try:
            entries = list(directory.iterdir())
        except OSError as exc:
            raise RuntimeError(
                f"Cannot inspect build output directory {directory}: {exc}"
            ) from exc
        for entry in entries:
            target = check_output_path(entry, root, protected)
            try:
                mode = target.stat().st_mode
            except OSError as exc:
                raise RuntimeError(f"Cannot inspect build output entry {target}: {exc}") from exc
            if stat.S_ISDIR(mode):
                pending.append(target)


def validate_layout(zephyr_base, app=APP, readonly_root=None, outputs=()):
    """Keep the application and its outputs outside all protected workspaces."""
    zephyr_base = Path(zephyr_base).resolve()
    resolved_app = Path(app).resolve()
    protected = protected_roots(zephyr_base)
    if readonly_root:
        protected.add(Path(readonly_root).resolve())
    if zephyr_base.is_relative_to(resolved_app) or any(
            resolved_app.is_relative_to(root) for root in protected):
        raise RuntimeError("Application/build must be outside the read-only Zephyr workspace")
    for output in outputs:
        check_output_path(output, app, protected)


def cached_settings(build_dir):
    cache = Path(build_dir) / "CMakeCache.txt"
    if not cache.is_file():
        return {}
    settings = {}
    for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
        key, sep, value = line.partition("=")
        name = key.partition(":")[0]
        if sep and name in ("BOARD", "USER_CACHE_DIR", "ZEPHYR_TOOLCHAIN_CAPABILITY_CACHE_DIR"):
            settings[name] = value.strip()
    return settings


def build_command(config, build_dir, source_dir, configure=True, pristine="never"):
    command = ["west", "build", "--pristine", pristine]
    if configure:
        command += [
            "--cmake", "--board", config["board"],
            "--build-dir", str(build_dir),
        ]
        if config.get("sysbuild"):
            command.append("--sysbuild")
        command += ["--source-dir", str(source_dir)]
    else:
        command += ["--build-dir", str(build_dir)]
    return command


def _kill_process_directly(process, problems):
    try:
        process.kill()
    except OSError as exc:
        problems.append(f"direct process kill failed: {exc}")


def _terminate_process_tree(process, timeout=PROCESS_CLEANUP_TIMEOUT):
    """Terminate a timed-out process tree and return cleanup failures."""
    problems = []
    if os.name == "nt":
        try:
            completed = subprocess.run(
                ["taskkill", "/PID", str(process.pid), "/T", "/F"],
                capture_output=True, timeout=timeout, check=False,
            )
        except (OSError, subprocess.TimeoutExpired) as exc:
            problems.append(f"taskkill failed: {exc}")
        else:
            if completed.returncode != 0:
                detail = (completed.stderr or b"").decode("utf-8", errors="replace").strip()
                problems.append(
                    f"taskkill exited {completed.returncode}" + (f": {detail}" if detail else "")
                )
        if problems:
            _kill_process_directly(process, problems)
    else:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        except OSError as exc:
            problems.append(f"process-group kill failed: {exc}")
            _kill_process_directly(process, problems)
    try:
        process.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        problems.append(f"process still running after {timeout}s cleanup wait")
        _kill_process_directly(process, problems)
        try:
            process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            problems.append(f"process did not exit within {timeout}s after direct kill")
    return problems


def run_process(command, timeout=None, env=None, cwd=APP):
    """Stream command output and return its exit code plus text; kill its process tree on timeout."""
    args = [str(arg) for arg in command]
    print("Running:", subprocess.list2cmdline(args), flush=True)
    options = {}
    if os.name != "nt":
        options["start_new_session"] = True
    process = subprocess.Popen(
        args, cwd=str(cwd), env=env, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace", **options,
    )
    lines = []
    incoming = queue.Queue()

    def read_output():
        try:
            for line in process.stdout:
                incoming.put(line)
        finally:
            try:
                close = getattr(process.stdout, "close", None)
                if close is not None:
                    close()
            except OSError:
                pass
            finally:
                incoming.put(None)

    reader = threading.Thread(target=read_output, daemon=True)
    reader.start()
    deadline = None if timeout is None else time.monotonic() + timeout
    timed_out = False
    try:
        try:
            while True:
                wait = 0.1
                if deadline is not None:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        timed_out = True
                        break
                    wait = min(wait, remaining)
                try:
                    line = incoming.get(timeout=wait)
                except queue.Empty:
                    continue
                if line is None:
                    break
                lines.append(line)
                print(line, end="", flush=True)
            if not timed_out:
                if deadline is None:
                    process.wait()
                else:
                    process.wait(timeout=max(0, deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            timed_out = True
    except BaseException as exc:
        problems = _terminate_process_tree(process, timeout=PROCESS_CLEANUP_TIMEOUT)
        reader.join(timeout=1)
        if problems and hasattr(exc, "add_note"):
            exc.add_note("Process cleanup failed: " + "; ".join(problems))
        raise
    if timed_out:
        problems = _terminate_process_tree(process, timeout=PROCESS_CLEANUP_TIMEOUT)
        reader.join(timeout=1)
        message = f"Timed out after {timeout}s: {args[0]}"
        if problems:
            message += "; cleanup failed: " + "; ".join(problems)
        raise RuntimeError(message)
    return process.returncode, "".join(lines)


def run(command, timeout=600, env=None):
    """Run a bounded build command and return its captured output when it succeeds."""
    returncode, output = run_process(command, timeout=timeout, env=env, cwd=APP)
    if returncode != 0:
        raise RuntimeError(f"Command failed ({returncode}): {command[0]}")
    return output


def size_tool_for(sdk):
    size_dir = Path(sdk) / "gnu/arm-zephyr-eabi/bin"
    names = (
        ("arm-zephyr-eabi-size.exe", "arm-zephyr-eabi-size") if os.name == "nt"
        else ("arm-zephyr-eabi-size", "arm-zephyr-eabi-size.exe")
    )
    for name in names:
        candidate = size_dir / name
        if candidate.is_file():
            return candidate
    raise RuntimeError(f"Missing arm-zephyr-eabi-size in {size_dir}")


def app_version():
    """The same parser release.py uses, so the build report and a release can never disagree."""
    return release.project_version(ROOT)


def build_firmware(zephyr_base, sdk):
    checked_project_path(APP, ROOT)
    config = load_workbench_config(APP)
    if Path(config["name"]).name != config["name"] or config["name"] == "..":
        raise RuntimeError(f"Invalid Workbench build configuration name: {config['name']}")
    build_dir = APP / "build" / config["name"]
    cache = build_dir / "CMakeCache.txt"
    image = build_dir / "zephyr"
    default_cache = APP / "build" / "workbench-cache"
    validate_layout(zephyr_base, app=APP, outputs=(build_dir, cache, image, default_cache))
    configure = not cache.is_file()
    pristine = "never"
    settings = cached_settings(build_dir)
    if settings.get("BOARD") and settings["BOARD"] != config["board"]:
        configure = True
        pristine = "always"
        settings = {}
    # CMake keeps explicit cache locations across incremental builds.
    user_cache = Path(settings.get("USER_CACHE_DIR", default_cache))
    capability_cache = Path(settings.get("ZEPHYR_TOOLCHAIN_CAPABILITY_CACHE_DIR",
                                         user_cache / "ToolchainCapabilityDatabase"))
    protected = protected_roots(zephyr_base)
    for directory in (user_cache, capability_cache):
        if not directory.is_absolute():
            raise RuntimeError(f"Expected absolute CMake cache path: {directory}")
        check_output_path(directory, APP / "build", protected)
    check_output_tree(build_dir, APP, protected)
    for directory in (user_cache, capability_cache):
        check_output_tree(directory, APP / "build", protected)
    command = build_command(config, build_dir, APP, configure=configure, pristine=pristine)
    command[0] = west_executable()
    env = build_env(zephyr_base, sdk)
    output = run(command, env=env)
    warnings = find_warnings(output)
    if warnings:
        raise RuntimeError(
            f"Build emitted {len(warnings)} warning line(s); inspect the output above. "
            f"First: {warnings[0].strip()}")
    size_output = run([size_tool_for(sdk), image / "zephyr.elf"], env=env)
    numbers = re.search(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+\d+\s+[0-9a-f]+\s+", size_output, re.M)
    if numbers is None:
        raise RuntimeError("Cannot parse GNU size output")
    text, data, bss = map(int, numbers.groups())
    report = {
        "board": config["board"], "version": app_version(),
        "flash_binary_bytes": (image / "zephyr.bin").stat().st_size,
        "elf_text_bytes": text, "elf_data_bytes": data, "elf_bss_bytes": bss,
        "static_ram_bytes": data + bss,
        "flash_budget_bytes": 384 * 1024, "static_ram_budget_bytes": 256 * 1024,
        "boot_address": "0x08000000", "hardware_boot": "NOT_TESTED",
        "mcuboot": False,
    }
    if report["flash_binary_bytes"] > report["flash_budget_bytes"]:
        raise RuntimeError("Firmware exceeds the 384 KiB development budget")
    if report["static_ram_bytes"] > report["static_ram_budget_bytes"]:
        raise RuntimeError("Firmware exceeds the 256 KiB static RAM budget")
    print(json.dumps(report, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zephyr-base", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    args = parser.parse_args()
    validate_layout(args.zephyr_base)
    if (args.zephyr_base / "VERSION").read_text(encoding="utf-8").splitlines()[:3] != [
        "VERSION_MAJOR = 4", "VERSION_MINOR = 5", "PATCHLEVEL = 1",
    ]:
        raise RuntimeError("This application baseline requires Zephyr 4.5.1")
    build_firmware(args.zephyr_base, args.sdk)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
