# SPDX-License-Identifier: Apache-2.0
"""Build M5 outside the read-only Zephyr workspace, preserving M0 through M4 outputs."""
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
BUILD = ROOT / "build" / "m5"
ARTIFACTS = ROOT / "artifacts" / "m5"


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
    warnings = re.findall(r"^warning:.*", configured, re.M | re.I)
    if source.name == "integration":
        # Zephyr deliberately warns about this explicitly test-only random source.
        warnings = [w for w in warnings if w.strip() !=
                    "warning: Not secure symbol TEST_RANDOM_GENERATOR is enabled."]
    if warnings:
        raise RuntimeError("Configuration emitted a warning; inspect the configure log")
    built = run(["cmake", "--build", output, "--parallel", "4"], f"{output.name}-build.log")
    if output.name == "firmware" and re.search(r"\bwarning:", built, re.I):
        raise RuntimeError("Production compilation emitted a warning; inspect firmware-build.log")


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
    linker_map = (image / "zephyr.map").read_text(encoding="utf-8")
    ram_size = re.search(r"^\s*(0x[0-9a-fA-F]+)\s+_image_ram_size\s*=", linker_map, re.M)
    if ram_size is None:
        raise RuntimeError("Cannot determine ordinary SRAM allocation from the map")
    allocated_sram = int(ram_size[1], 16)
    for region, origin, capacity in (("RAM", 0x20020000, 384 * 1024),
                                     ("DTCM", 0x20000000, 128 * 1024)):
        declared = re.search(rf"^{region}\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+",
                             linker_map, re.M)
        if declared is None or tuple(int(value, 16) for value in declared.groups()) != (origin, capacity):
            raise RuntimeError(f"Incorrect {region} memory region in linker map")
    dtcm_size = re.search(r"^DTCM\s+0x[0-9a-fA-F]+\s+(0x[0-9a-fA-F]+)\s*$", linker_map, re.M)
    if dtcm_size is None:
        raise RuntimeError("Cannot determine DTCM allocation from the map")
    report = {
        "board": "bianliu_comm_f765vg", "version": "0.6.0-m5",
        "flash_binary_bytes": (image / "zephyr.bin").stat().st_size,
        "elf_text_bytes": text, "elf_data_bytes": data, "elf_bss_bytes": bss,
        "static_ram_bytes": data + bss,
        "ordinary_sram_origin": "0x20020000", "ordinary_sram_capacity_bytes": 384 * 1024,
        "ordinary_sram_allocated_bytes": allocated_sram,
        "ordinary_sram_remaining_bytes": 384 * 1024 - allocated_sram,
        "dtcm_origin": "0x20000000", "dtcm_capacity_bytes": 128 * 1024,
        "dtcm_allocated_bytes": int(dtcm_size[1], 16),
        "flash_budget_bytes": 384 * 1024, "static_ram_budget_bytes": 384 * 1024,
        "static_ram_warning_bytes": 320 * 1024,
        "static_ram_warning": allocated_sram > 320 * 1024,
        "boot_address": "0x08000000", "hardware_boot": "NOT_TESTED",
        "mcuboot": False,
    }
    if report["flash_binary_bytes"] > report["flash_budget_bytes"]:
        raise RuntimeError("Firmware exceeds the 384 KiB development budget")
    if max(report["static_ram_bytes"], allocated_sram) > report["static_ram_budget_bytes"]:
        raise RuntimeError("Firmware exceeds the 384 KiB ordinary SRAM capacity")
    for name in ("zephyr.elf", "zephyr.hex", "zephyr.bin", "zephyr.map", ".config", "zephyr.dts"):
        shutil.copy2(image / name, ARTIFACTS / name)
    (ARTIFACTS / "firmware-memory.json").write_text(
        json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    if report["static_ram_warning"]:
        print("RAM planning threshold reached: review stack watermarks and remaining SRAM")
    nm_tool = sdk / "gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm.exe"
    symbols = subprocess.check_output([str(nm_tool), "-S", "-n", str(image / "zephyr.elf")],
                                      text=True, encoding="utf-8")
    wanted = {"_nocache_ram_start", "_nocache_ram_end", "eth0_dma_buf", "eth0_dma_desc"}
    dma = {}
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) >= 3 and fields[-1] in wanted:
            dma[fields[-1]] = {"address": int(fields[0], 16),
                               "size": int(fields[1], 16) if len(fields) == 4 else 0}
    if set(dma) != wanted:
        raise RuntimeError(f"Cannot prove DMA placement: {dma}")
    lower = dma["_nocache_ram_start"]["address"]
    upper = dma["_nocache_ram_end"]["address"]
    for name in ("eth0_dma_buf", "eth0_dma_desc"):
        start = dma[name]["address"]
        end = start + dma[name]["size"]
        if not (0x20020000 <= lower <= start < end <= upper <= 0x20080000):
            raise RuntimeError(f"DMA region is outside non-cacheable SRAM: {dma}")
    (ARTIFACTS / "dma-placement.json").write_text(
        json.dumps({"verified": True, "symbols": dma, "hardware_stress_tested": False}, indent=2)
        + "\n", encoding="utf-8")
    verify_can_resources(image)
    verify_rs485_resources(image)
    verify_storage_resources(image)


def verify_storage_resources(image):
    dts = re.sub(r"/\*.*?\*/", "", (image / "zephyr.dts").read_text(), flags=re.S)

    def node_body(pattern, source):
        match = re.search(pattern + r"\s*\{", source)
        if match is None:
            raise RuntimeError(f"Missing compiled storage node: {pattern}")
        start = match.end()
        depth = 1
        for offset in range(start, len(source)):
            if source[offset] == "{":
                depth += 1
            elif source[offset] == "}":
                depth -= 1
                if depth == 0:
                    return source[start:offset]
        raise RuntimeError("Unbalanced compiled device tree")

    def cells(property_name, source):
        match = re.search(rf"\b{re.escape(property_name)}\s*=\s*<([^;]+)>;", source)
        return [] if match is None else [int(value, 0) for value in re.findall(
            r"0x[0-9a-fA-F]+|\b[0-9]+\b", match[1])]

    spi = node_body(r"\bspi@40003c00", dts)
    if ('status = "okay"' not in spi or any(
            f"&spi3_{signal}_{pin}" not in spi
            for signal, pin in (("sck", "pc10"), ("miso", "pc11"), ("mosi", "pc12")))):
        raise RuntimeError("SPI NOR must use SPI3 PC10/PC11/PC12")
    if not re.search(r"cs-gpios\s*=\s*<\s*&gpioa\s+0xf\s+0x1\s*>;", spi):
        raise RuntimeError("SPI NOR CS must be PA15 active low")
    nor = node_body(r"\b(?:flash|nor)@0", spi)
    if ('compatible = "jedec,spi-nor"' not in nor or cells("reg", nor) != [0]
            or cells("size", nor) != [0x10000000]
            or not re.search(r"jedec-id\s*=\s*\[\s*ef\s+40\s+19\s*\];", nor, re.I)):
        raise RuntimeError("Expected W25Q256, JEDEC EF4019, size 256 Mbit")
    if "zephyr,deferred-init;" not in nor:
        raise RuntimeError("SPI NOR native initialization must follow the read-only board probe")
    expected = {
        "reserved_head": (0, 0x40000),
        "nvs": (0x40000, 0x40000),
        "log": (0x80000, 0x600000),
        "replay": (0x680000, 0x1000000),
        "reserved_tail": (0x1680000, 0x980000),
    }
    partitions = {}
    for name, (offset, length) in expected.items():
        body = node_body(rf"\bpartition@{offset:x}", nor)
        if cells("reg", body) != [offset, length]:
            raise RuntimeError(f"Incorrect external NOR {name} partition")
        if name.startswith("reserved_") and "read-only;" not in body:
            raise RuntimeError(f"Missing reservation marker on {name}")
        partitions[name] = {"offset": hex(offset), "size_bytes": length}
    if expected["replay"][0] + expected["replay"][1] != 0x1680000:
        raise RuntimeError("Incorrect external NOR reserved tail start")
    config = (image / ".config").read_text().splitlines()
    for line in ("CONFIG_COMM_M5=y", "CONFIG_SPI_NOR_SFDP_RUNTIME=y",
                 "CONFIG_SPI_NOR_FLASH_LAYOUT_PAGE_SIZE=4096", "CONFIG_SETTINGS_NVS=y",
                 "CONFIG_SETTINGS_NVS_SECTOR_COUNT=64", "CONFIG_NVS_DATA_CRC=y",
                 "CONFIG_FILE_SYSTEM_LITTLEFS=y", "CONFIG_LOG_BACKEND_FS=y"):
        if line not in config:
            raise RuntimeError(f"Missing storage configuration: {line}")
    if "CONFIG_LOG_BACKEND_FS_AUTOSTART=y" in config or "CONFIG_NVS_INIT_BAD_MEMORY_REGION=y" in config:
        raise RuntimeError("Unexpected automatic persistent logging or NVS corruption erase")
    (ARTIFACTS / "storage-board-resources.json").write_text(json.dumps({
        "compiled_dts_verified": True, "spi": "SPI3", "address": "0x40003c00",
        "sck_pin": "PC10", "miso_pin": "PC11", "mosi_pin": "PC12",
        "cs_pin": "PA15", "cs_active_low": True, "jedec_id": "EF4019",
        "capacity_bytes": 32 * 1024 * 1024, "dt_size_unit": "bits",
        "partitions": partitions, "reserved_tail_start": "0x1680000",
        "reserved_read_only_scope": "device tree metadata; application does not write reserved areas",
        "sfdp_mode": "native runtime discovery", "page_layout_bytes": 4096,
        "deferred_init": True, "preflight": "read-only JEDEC 9F and status 05",
        "physical_flash_tested": False, "four_byte_addressing_hardware_tested": False,
    }, indent=2) + "\n", encoding="utf-8")


def verify_rs485_resources(image):
    dts = re.sub(r"/\*.*?\*/", "", (image / "zephyr.dts").read_text(), flags=re.S)
    node = re.search(r"\bserial@40011000\s*\{(.*?)\};", dts, re.S)
    if node is None:
        raise RuntimeError("Missing compiled USART1 node")
    body = node[1]
    for prop, expected in (("reg", [0x40011000, 0x400]), ("clocks", [0x44, 0x10]),
                           ("interrupts", [37, 0]), ("current-speed", [19200])):
        match = re.search(rf"\b{prop}\s*=([^;]+);", body)
        values = [] if match is None else [int(n, 0) for n in re.findall(
            r"0x[0-9a-fA-F]+|\b[0-9]+\b", match[1])]
        if values != expected:
            raise RuntimeError(f"Incorrect USART1 {prop}: {values}")
    if ('status = "okay"' not in body or '&usart1_tx_pb14' not in body
            or '&usart1_rx_pb15' not in body or 'de-enable;' in body
            or 'single-wire;' in body):
        raise RuntimeError("Incorrect RS485 pinctrl/mode")
    if not re.search(r"rs485-de-gpios\s*=\s*<\s*&gpiod\s+0x8\s+0x0\s*>;", dts):
        raise RuntimeError("RS485 DE must be PD8 active high")
    config = (image / ".config").read_text().splitlines()
    for line in ("CONFIG_COMM_M4=y", "CONFIG_UART_INTERRUPT_DRIVEN=y",
                 "CONFIG_UART_USE_RUNTIME_CONFIGURE=y"):
        if line not in config:
            raise RuntimeError(f"Missing RS485 configuration: {line}")
    for line in ("CONFIG_MODBUS=y", "CONFIG_UART_ASYNC_API=y", "CONFIG_UART_CONSOLE=y"):
        if line in config:
            raise RuntimeError(f"Unexpected RS485/console configuration: {line}")
    (ARTIFACTS / "rs485-board-resources.json").write_text(json.dumps({
        "compiled_dts_verified": True, "uart": "USART1", "address": "0x40011000",
        "clock_bus": "APB2", "clock_mask": "0x10", "irq": 37,
        "tx_pin": "PB14", "rx_pin": "PB15", "de_pin": "PD8", "de_active_high": True,
        "baudrate": 19200, "format": "8N1", "native_api": "UART interrupt/GPIO/CRC",
        "physical_interfaces_tested": False, "de_waveform_tested": False,
        "rx_timestamp_source": "software ISR byte completion; cycle32 unfolded",
    }, indent=2) + "\n", encoding="utf-8")


def verify_can_resources(image):
    dts = re.sub(r"/\*.*?\*/", "", (image / "zephyr.dts").read_text(), flags=re.S)
    expected = (
        ("can1", 0x40006400, 1 << 25, (19, 20, 21, 22), "pd0", "pd1"),
        ("can2", 0x40006800, (1 << 25) | (1 << 26), (63, 64, 65, 66), "pb5", "pb6"),
        ("can3", 0x40003400, 1 << 13, (104, 105, 106, 107), "pb3", "pb4"),
    )
    resources = {}
    for name, address, clock_mask, irqs, rx_pin, tx_pin in expected:
        match = re.search(rf"\bcan@{address:x}\s*\{{(.*?)\}};", dts, re.S)
        if match is None:
            raise RuntimeError(f"Missing compiled CAN node: {name}")
        body = match.group(1)

        def cells(property_name):
            value = re.search(rf"\b{property_name}\s*=([^;]+);", body)
            if value is None:
                raise RuntimeError(f"Missing {name} property {property_name}")
            return [int(n, 0) for n in re.findall(r"0x[0-9a-fA-F]+|\b[0-9]+\b", value[1])]

        if (cells("reg") != [address, 0x400] or cells("clocks") != [0x40, clock_mask]
                or cells("interrupts") != [v for irq in irqs for v in (irq, 0)]
                or cells("bitrate") != [500000] or 'status = "okay"' not in body
                or f"&{name}_rx_{rx_pin}" not in body or f"&{name}_tx_{tx_pin}" not in body):
            raise RuntimeError(f"Unexpected compiled CAN resources: {name}")
        if name == "can2" and cells("master-can-reg") != [0x40006400]:
            raise RuntimeError("CAN2 shared-filter master address is incorrect")
        resources[name] = {"address": hex(address), "clock_bus": "APB1",
                           "clock_mask": hex(clock_mask), "irqs": irqs,
                           "rx_pin": rx_pin.upper(), "tx_pin": tx_pin.upper(),
                           "filter_master": "can1" if name == "can2" else name}
    config = (image / ".config").read_text()
    for line in ("CONFIG_CAN_STM32_BXCAN_MAX_STD_ID_FILTERS=2",
                 "CONFIG_CAN_STM32_BXCAN_MAX_EXT_ID_FILTERS=1", "CONFIG_COMM_M3=y"):
        if line not in config.splitlines():
            raise RuntimeError(f"Unexpected CAN configuration: {line}")
    (ARTIFACTS / "can-board-resources.json").write_text(json.dumps({
        "compiled_dts_verified": True, "resources": resources,
        "standard_filters_per_controller": 2, "extended_filters_per_controller": 1,
        "application_standard_filters_per_controller": 1,
        "application_extended_filters_per_controller": 0,
        "physical_interfaces_tested": False, "shared_filter_clock_hardware_tested": False,
    }, indent=2) + "\n", encoding="utf-8")


def test_suite(zephyr_base, suite):
    output = BUILD / suite
    configure(TESTS / suite, output, "mps2/an385", zephyr_base)
    result = run(["cmake", "--build", output, "--target", "run"], f"{suite}-qemu.log",
                 timeout=60, completion_marker="PROJECT EXECUTION SUCCESSFUL")
    if "PROJECT EXECUTION SUCCESSFUL" not in result:
        raise RuntimeError("QEMU did not report successful execution")
    passed = re.findall(r"PASS - (test_\w+)", result)
    if not passed:
        raise RuntimeError("No individual passing tests were found")
    summary = {"platform": "mps2/an385", "emulator": "qemu", "result": "PASS",
               "passed": len(passed), "tests": passed, "physical_interfaces_tested": False}
    if suite == "usb":
        summary["backend"] = "test-only device backend; same production USB adapter/router code"
        summary["usb_bus_emulated"] = False
        summary["enumeration_tested"] = False
    if suite == "can_multi":
        summary["backend"] = "three independent native Zephyr CAN loopback devices"
        summary["bxcan_registers_emulated"] = False
        summary["shared_filter_clock_hardware_tested"] = False
    if suite == "rs485":
        summary["backend"] = "test-only UART/DE backend; production RS485 link/router/codec"
        summary["uart_tc_emulated"] = False
        summary["rs485_bus_emulated"] = False
        summary["de_waveform_tested"] = False
    if suite == "storage":
        summary["backend"] = "native flash simulator, settings/NVS and LittleFS"
        summary["flash_capacity_bytes"] = 512 * 1024
        summary["partition_layout"] = "scaled test layout; production geometry checked separately"
        summary["spi_bus_emulated"] = False
        summary["physical_power_loss_tested"] = False
    shutil.copy2(output / "zephyr/.config", ARTIFACTS / f"{suite}.config")
    (ARTIFACTS / f"{suite}-summary.json").write_text(
        json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return summary


def test_all(zephyr_base):
    suites = {suite: test_suite(zephyr_base, suite) for suite in
              ("core", "integration", "usb", "can_multi", "rs485", "storage")}
    summary = {"result": "PASS", "passed": sum(s["passed"] for s in suites.values()),
               "suites": suites, "physical_interfaces_tested": False}
    (ARTIFACTS / "test-summary.json").write_text(
        json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    run([sys.executable, APP / "scripts/host_tool.py", "selftest"], "host-tool-selftest.log")
    vectors = ARTIFACTS / "vectors"
    vectors.mkdir(exist_ok=True)
    run([sys.executable, APP / "scripts/rs485_tool.py", "selftest"], "rs485-tool-selftest.log")
    run([sys.executable, APP / "scripts/rs485_tool.py", "vectors", "--output", vectors],
        "rs485-vectors.log")
    run([sys.executable, APP / "scripts/usb_tool.py", "selftest"], "usb-tool-selftest.log")
    run([sys.executable, APP / "scripts/usb_tool.py", "vectors", "--output", vectors],
        "usb-vectors.log")
    run([sys.executable, APP / "scripts/host_tool.py", "can-encode", "--id", "0x1234",
         "--flags", "1", "--hex", "00 7F 80 FF", "--token", "165",
         "--output", vectors / "can-4bytes.json"], "vector-4bytes.log")
    run([sys.executable, APP / "scripts/host_tool.py", "can-encode", "--id", "0x1234",
         "--length", "1024", "--output", vectors / "can-1024.json"], "vector-1024.log")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=("all", "firmware", "test", "integration", "usb", "can", "rs485", "storage"), default="all")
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
        test_all(args.zephyr_base)
    if args.mode == "integration":
        test_suite(args.zephyr_base, "integration")
    if args.mode == "usb":
        test_suite(args.zephyr_base, "usb")
    if args.mode == "can":
        test_suite(args.zephyr_base, "can_multi")
    if args.mode == "rs485":
        test_suite(args.zephyr_base, "rs485")
    if args.mode == "storage":
        test_suite(args.zephyr_base, "storage")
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
    files = sorted(path for path in ARTIFACTS.rglob("*") if path.is_file()
                   and path.name != "SHA256SUMS.txt")
    hashes = [f"{hashlib.sha256(path.read_bytes()).hexdigest()}  "
              f"{path.relative_to(ARTIFACTS).as_posix()}" for path in files]
    (ARTIFACTS / "SHA256SUMS.txt").write_text("\n".join(hashes) + "\n", encoding="ascii")
    print(f"Artifacts: {ARTIFACTS}")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
