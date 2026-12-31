# SPDX-License-Identifier: GPL-3.0-or-later
"""Build firmware with the active Workbench build configuration and verify firmware size."""
import argparse
import json
import os
from pathlib import Path
import queue
import re
import shutil
import subprocess
import sys
import threading
import time


ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "firmware"
DEFAULT_CONFIG_NAME = "primary"
DEFAULT_BOARD = "bianliu_comm_f765vg"
EXPECTED_ZEPHYR = "4.5.1"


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


def validate_layout(zephyr_base, app=APP):
    zephyr_base = Path(zephyr_base).resolve()
    app = Path(app).resolve()
    source_workspace = zephyr_base.parents[1]
    protected_root = resolve_readonly_root(zephyr_base)
    if (app.is_relative_to(protected_root) or app.is_relative_to(source_workspace)
            or zephyr_base.is_relative_to(app)):
        raise RuntimeError("Application/build must be outside the read-only Zephyr workspace")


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
        raise RuntimeError("Cannot find west on PATH; source .zinstaller/env.ps1 or install west")
    return executable


def cached_board(build_dir):
    cache = Path(build_dir) / "CMakeCache.txt"
    if not cache.is_file():
        return ""
    for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("BOARD:STRING="):
            return line.split("=", 1)[1].strip()
    return ""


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


def run(command, timeout=600, env=None):
    print("Running:", subprocess.list2cmdline([str(arg) for arg in command]), flush=True)
    process = subprocess.Popen(
        [str(arg) for arg in command], cwd=APP, env=env, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace",
    )
    lines = []
    incoming = queue.Queue()

    def read_output():
        try:
            for line in process.stdout:
                incoming.put(line)
        finally:
            incoming.put(None)

    threading.Thread(target=read_output, daemon=True).start()
    deadline = time.monotonic() + timeout
    timed_out = False
    try:
        while True:
            if time.monotonic() >= deadline:
                timed_out = True
                break
            try:
                line = incoming.get(timeout=0.1)
            except queue.Empty:
                continue
            if line is None:
                break
            lines.append(line)
            print(line, end="", flush=True)
        if not timed_out:
            process.wait(timeout=max(1, deadline - time.monotonic()))
    except subprocess.TimeoutExpired:
        timed_out = True
    if timed_out:
        if os.name == "nt":
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True, check=False)
        else:
            process.kill()
        process.wait()
        raise RuntimeError(f"Timed out after {timeout}s: {command[0]}") from None
    output = "".join(lines)
    if process.returncode != 0:
        raise RuntimeError(f"Command failed ({process.returncode}): {command[0]}")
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
    header = APP / "include" / "router.h"
    try:
        text = header.read_text(encoding="utf-8")
    except OSError:
        return "0.1.0"
    match = re.search(r'#define\s+COMM_APP_VERSION\s+"([^"]+)"', text)
    return match.group(1) if match else "0.1.0"


def build_firmware(zephyr_base, sdk):
    config = load_workbench_config()
    build_dir = APP / "build" / config["name"]
    cache = build_dir / "CMakeCache.txt"
    configure = not cache.is_file()
    pristine = "never"
    if not configure:
        existing_board = cached_board(build_dir)
        if existing_board and existing_board != config["board"]:
            configure = True
            pristine = "always"
    command = build_command(config, build_dir, APP, configure=configure, pristine=pristine)
    command[0] = west_executable()
    env = build_env(zephyr_base, sdk)
    output = run(command, env=env)
    if re.search(r"^warning:", output, re.M | re.I):
        raise RuntimeError("Build emitted a warning; inspect the output above")
    image = build_dir / "zephyr"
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
    if (args.zephyr_base / "VERSION").read_text().splitlines()[:3] != [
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
