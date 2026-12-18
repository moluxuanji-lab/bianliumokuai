# SPDX-License-Identifier: Apache-2.0
"""Build outside the read-only Zephyr workspace and collect verifiable M0 artifacts."""
import argparse
import hashlib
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


ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "firmware"
TESTS = ROOT / "tests"
DOCS = ROOT / "docs"
BUILD = ROOT / "build" / "m0"
ARTIFACTS = ROOT / "artifacts" / "m0"


def run(command, log_name, timeout=600, completion_marker=None):
    print("Running:", subprocess.list2cmdline([str(arg) for arg in command]), flush=True)
    process = subprocess.Popen(
        [str(arg) for arg in command], cwd=APP, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, stdin=subprocess.PIPE if completion_marker else None,
        text=True, encoding="utf-8", errors="replace",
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
            if completion_marker and completion_marker in line:
                # Standard QEMU mux exit: Ctrl+A, x. The Ztest marker decides success.
                try:
                    process.stdin.write("\x01x")
                    process.stdin.flush()
                    process.stdin.close()
                except BrokenPipeError:
                    pass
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
        (ARTIFACTS / log_name).write_text("".join(lines), encoding="utf-8")
        raise RuntimeError(f"Timed out after {timeout}s: {command[0]}") from None
    output = "".join(lines)
    (ARTIFACTS / log_name).write_text(output, encoding="utf-8")
    if process.returncode != 0:
        raise RuntimeError(f"Command failed ({process.returncode}); see {log_name}")
    return output


def configure(source, output, board, zephyr_base):
    configured = run([
        "cmake", "-S", source.as_posix(), "-B", output.as_posix(), "-G", "Ninja",
        f"-DBOARD={board}", f"-DZEPHYR_BASE={zephyr_base.as_posix()}",
        f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
        f"-DUSER_CACHE_DIR={(BUILD / 'cache').as_posix()}", "-DBUILD_VERSION=v4.5.0",
    ], f"{output.name}-configure.log")
    if re.search(r"^warning:", configured, re.M | re.I):
        raise RuntimeError("Configuration emitted a warning; inspect the configure log")
    run(["cmake", "--build", output, "--parallel", "4"], f"{output.name}-build.log")


def build_firmware(zephyr_base, sdk):
    output = BUILD / "firmware"
    configure(APP, output, "bianliu_comm_f765vg", zephyr_base)
    image = output / "zephyr"
    size_tool = sdk / "gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-size.exe"
    size_output = run([size_tool, image / "zephyr.elf"], "firmware-size.log")
    numbers = re.search(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+\d+\s+[0-9a-f]+\s+", size_output, re.M)
    if numbers is None:
        raise RuntimeError("Cannot parse GNU size output")
    text, data, bss = map(int, numbers.groups())
    report = {
        "board": "bianliu_comm_f765vg", "version": "0.1.0-m0",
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
    for name in ("zephyr.elf", "zephyr.hex", "zephyr.bin", "zephyr.map", ".config", "zephyr.dts"):
        shutil.copy2(image / name, ARTIFACTS / name)
    (ARTIFACTS / "firmware-memory.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))


def test_core(zephyr_base):
    output = BUILD / "tests"
    configure(TESTS / "core", output, "mps2/an385", zephyr_base)
    result = run(["cmake", "--build", output, "--target", "run"], "tests-qemu.log",
                 timeout=60, completion_marker="PROJECT EXECUTION SUCCESSFUL")
    if "PROJECT EXECUTION SUCCESSFUL" not in result:
        raise RuntimeError("QEMU did not report successful execution")
    passed = re.findall(r"PASS - (test_\w+)", result)
    if not passed:
        raise RuntimeError("No individual passing tests were found")
    summary = {"platform": "mps2/an385", "emulator": "qemu", "result": "PASS",
               "passed": len(passed), "tests": passed, "physical_interfaces_tested": False}
    shutil.copy2(output / "zephyr/.config", ARTIFACTS / "tests.config")
    (ARTIFACTS / "test-summary.json").write_text(
        json.dumps(summary, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("all", "firmware", "test"), default="all")
    parser.add_argument("--zephyr-base", type=Path, required=True)
    parser.add_argument("--sdk", type=Path, required=True)
    args = parser.parse_args()
    source_workspace = args.zephyr_base.resolve().parents[1]
    readonly_root = Path("C:/Users/JINGJINGPENG/zephyr_workspace").resolve()
    if (APP.is_relative_to(readonly_root) or APP.is_relative_to(source_workspace)
            or args.zephyr_base.resolve().is_relative_to(APP)):
        raise RuntimeError("Application/build must be outside the read-only Zephyr workspace")
    if (args.zephyr_base / "VERSION").read_text().splitlines()[:3] != [
        "VERSION_MAJOR = 4", "VERSION_MINOR = 5", "PATCHLEVEL = 0",
    ]:
        raise RuntimeError("This application baseline requires Zephyr 4.5.0")
    os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
    os.environ["GIT_OPTIONAL_LOCKS"] = "0"
    os.environ["ZEPHYR_BASE"] = args.zephyr_base.as_posix()
    os.environ["ZEPHYR_SDK_INSTALL_DIR"] = args.sdk.as_posix()
    os.environ["ZEPHYR_TOOLCHAIN_VARIANT"] = "zephyr"
    ARTIFACTS.mkdir(parents=True, exist_ok=True)
    BUILD.mkdir(parents=True, exist_ok=True)
    if args.mode in ("all", "test"):
        test_core(args.zephyr_base)
    if args.mode in ("all", "firmware"):
        build_firmware(args.zephyr_base, args.sdk)
    sources = []
    for base, names in ((APP, ("src", "include", "boards", "scripts")),
                        (TESTS, ("",)), (DOCS, ("",))):
        for name in names:
            directory = base / name if name else base
            sources.extend(path for path in directory.rglob("*") if path.is_file())
    sources.extend(APP / name for name in ("CMakeLists.txt", "Kconfig", "prj.conf"))
    sources.extend(ROOT / name for name in ("README.md", "AGENTS.md"))
    fingerprints = {path.relative_to(ROOT).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                    for path in sorted(sources)}
    (ARTIFACTS / "source-sha256.json").write_text(
        json.dumps(fingerprints, indent=2) + "\n", encoding="utf-8")
    files = sorted(path for path in ARTIFACTS.iterdir() if path.is_file()
                   and path.name != "SHA256SUMS.txt")
    hashes = [f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}" for path in files]
    (ARTIFACTS / "SHA256SUMS.txt").write_text("\n".join(hashes) + "\n", encoding="ascii")
    print(f"Artifacts: {ARTIFACTS}")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
