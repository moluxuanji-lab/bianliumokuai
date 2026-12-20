# SPDX-License-Identifier: GPL-3.0-or-later
"""Package firmware build artifacts and SHA-256 checksums for a tagged release."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import sys


ROOT = Path(__file__).resolve().parents[1]
ARTIFACTS = (
    ("zephyr.elf", "firmware.elf"),
    ("zephyr.hex", "firmware.hex"),
    ("zephyr.bin", "firmware.bin"),
)


def project_version(root=ROOT):
    header = Path(root) / "firmware" / "include" / "router.h"
    try:
        text = header.read_text(encoding="utf-8")
    except OSError as exc:
        raise SystemExit(f"Cannot read {header}: {exc}") from None
    match = re.search(r'#define\s+COMM_APP_VERSION\s+"([^"]+)"', text)
    if not match:
        raise SystemExit(f"COMM_APP_VERSION not found in {header}")
    return match.group(1)


def normalize_tag(tag):
    return tag[1:] if tag.startswith("v") else tag


def find_source(source, name):
    direct = Path(source) / name
    if direct.is_file():
        return direct
    matches = sorted(Path(source).rglob(name))
    if len(matches) == 1:
        return matches[0]
    raise SystemExit(f"Expected exactly one {name} in {source}; found {len(matches)}")


def package_firmware(source, output, tag=None, root=ROOT):
    source = Path(source)
    output = Path(output)
    if tag is not None:
        expected = normalize_tag(tag)
        actual = project_version(root)
        if expected != actual:
            raise SystemExit(f"Tag {tag} does not match COMM_APP_VERSION {actual}")
    if not source.is_dir():
        raise SystemExit(f"Missing firmware build directory: {source}")
    resolved = []
    for src_name, dst_name in ARTIFACTS:
        src = find_source(source, src_name)
        if src.is_symlink() or src.stat().st_size == 0:
            raise SystemExit(f"Invalid or empty build artifact: {src}")
        resolved.append((src, dst_name))
    managed = {dst for _, dst in ARTIFACTS} | {"SHA256SUMS.txt"}
    if output.exists():
        if not output.is_dir():
            raise SystemExit(f"Output path is not a directory: {output}")
        unexpected = sorted(path.name for path in output.iterdir() if path.name not in managed)
        if unexpected:
            raise SystemExit(f"Refusing to write into {output}: unexpected entries {unexpected}")
    else:
        output.mkdir(parents=True)
    sums = []
    for src, dst_name in resolved:
        dst = output / dst_name
        shutil.copyfile(src, dst)
        digest = hashlib.sha256(dst.read_bytes()).hexdigest()
        sums.append(f"{digest}  {dst_name}\n")
    (output / "SHA256SUMS.txt").write_bytes("".join(sums).encode("ascii"))
    return sorted(managed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", default="firmware/build/primary/zephyr")
    parser.add_argument("--output", default="dist")
    parser.add_argument("--tag", help="Release tag such as v0.1.0; must match COMM_APP_VERSION")
    args = parser.parse_args()
    package_firmware(args.input, args.output, args.tag)
    print(f"Release assets written to {args.output}")


if __name__ == "__main__":
    main()
