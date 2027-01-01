# SPDX-License-Identifier: GPL-3.0-or-later
"""Check repository configuration contracts without building or touching hardware."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools"))
import dev


PROJECT_LICENSE = "GPL-3.0-or-later"
SPDX_LINE = re.compile(r"SPDX-License-Identifier:\s*GPL-3\.0-or-later")
OWN_ROOTS = ("firmware", ".github", "tests", "tools", "prototype", "desktop")
BUILD_DIR_ROOTS = {"firmware", "tests", "desktop"}
EXPECTED_LICENSED_SOURCES = (
    "firmware/src/main.c",
    ".github/workflows/build-release.yml",
    "tests/message/src/main.c",
    "tests/router/src/main.c",
    "tools/dev.py",
    "prototype/index.html",
    "desktop/src/main.cpp",
)
NON_SOURCE_NAMES = {".gitignore", ".gitkeep", ".gitattributes", ".editorconfig"}
NON_SOURCE_SUFFIXES = {
    ".md", ".rst", ".txt", ".json", ".pdf",
    ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico", ".tif", ".tiff",
    ".ttf", ".otf", ".woff", ".woff2", ".eot",
    ".bin", ".elf", ".hex", ".o", ".a", ".so", ".dll", ".exe", ".lib",
    ".zip", ".gz", ".7z",
}
HASH_COMMENT_SUFFIXES = {
    ".py", ".sh", ".bash", ".yml", ".yaml", ".conf", ".cmake", ".mk", ".ps1",
}
SLASH_COMMENT_SUFFIXES = {
    ".c", ".h", ".cpp", ".cc", ".cxx", ".hpp", ".hh", ".hxx", ".inl",
    ".dts", ".dtsi", ".overlay", ".ld", ".lds",
}
MARKUP_COMMENT_SUFFIXES = {".html", ".htm", ".xml", ".svg", ".qrc", ".ui", ".xaml"}
ASSEMBLY_COMMENT_MARKERS = ("/*", "//", "@", ";")
GIT_TIMEOUT_SECONDS = 30


def is_own_source(relative):
    if relative.parts[:2] == ("desktop", "third_party"):
        return False
    if relative.name == "CMakeLists.txt":
        return True
    return (relative.name not in NON_SOURCE_NAMES
            and relative.suffix.lower() not in NON_SOURCE_SUFFIXES)


def comment_markers(relative):
    suffix = relative.suffix.lower()
    if suffix in MARKUP_COMMENT_SUFFIXES:
        return ("<!--",)
    if suffix == ".s":
        return ASSEMBLY_COMMENT_MARKERS
    if (relative.name == "CMakeLists.txt" or relative.name.startswith("Kconfig")
            or relative.name.endswith("_defconfig") or suffix in HASH_COMMENT_SUFFIXES):
        return ("#",)
    if suffix in SLASH_COMMENT_SUFFIXES:
        return ("/*", "//")
    return ("/*", "//", "#")


def _strip_block_prefix(line):
    stripped = line.strip()
    if stripped.startswith(("*", "!")):
        stripped = stripped[1:].lstrip()
    return stripped


def _first_comment_lines(text, markers):
    """Return normalized first-comment lines; shebang and XML/HTML preamble are allowed."""
    lines = text.lstrip("\ufeff").splitlines()
    if not lines:
        return []
    start = 1 if lines[0].startswith("#!") else 0
    if "<!--" in markers and start < len(lines):
        preamble = lines[start].lstrip().lower()
        if preamble.startswith(("<?xml", "<!doctype")) and preamble.rstrip().endswith(">"):
            start += 1
    if start >= len(lines):
        return []
    first = lines[start].lstrip()
    if not first:
        return []
    if "/*" in markers and first.startswith("/*"):
        remainder = first[2:]
        if "*/" in remainder:
            return [_strip_block_prefix(remainder.split("*/", 1)[0])]
        collected = [_strip_block_prefix(remainder)]
        for line in lines[start + 1:]:
            stripped = line.strip()
            if "*/" in stripped:
                collected.append(_strip_block_prefix(stripped.split("*/", 1)[0]))
                return collected
            collected.append(_strip_block_prefix(stripped))
        return []
    if "<!--" in markers and first.startswith("<!--"):
        remainder = first[4:]
        if "-->" in remainder:
            return [remainder.split("-->", 1)[0]]
        collected = [remainder]
        for line in lines[start + 1:]:
            stripped = line.strip()
            if "-->" in stripped:
                collected.append(stripped.split("-->", 1)[0])
                return collected
            collected.append(stripped)
        return []
    for marker in markers:
        if marker in ("/*", "<!--"):
            continue
        if first.startswith(marker):
            collected = [first[len(marker):]]
            for line in lines[start + 1:]:
                stripped = line.lstrip()
                matching = next(
                    (item for item in markers
                     if item not in ("/*", "<!--") and stripped.startswith(item)),
                    None,
                )
                if matching is None:
                    break
                collected.append(stripped[len(matching):])
            return collected
    return []


def declares_project_license(text, relative):
    return any(
        SPDX_LINE.fullmatch(line.strip())
        for line in _first_comment_lines(text, comment_markers(relative))
    )


def _is_build_dir_name(name):
    return name == "build" or name.startswith(("build-", "build_"))


def _generated_dir(relative_dir):
    parts = relative_dir.parts
    if not parts:
        return False
    if "__pycache__" in parts:
        return True
    if parts[0] in BUILD_DIR_ROOTS:
        return any(_is_build_dir_name(part) for part in parts[1:])
    return False


def _generated_file_path(relative):
    if relative.suffix.lower() == ".pyc" or "__pycache__" in relative.parts:
        return True
    return _generated_dir(relative.parent)


def _walk_export_files(root):
    for base in OWN_ROOTS:
        base_dir = root / base
        if not base_dir.is_dir():
            continue
        for current, dirs, files in os.walk(base_dir, topdown=True, followlinks=False):
            current_path = Path(current)
            kept_dirs = []
            for name in sorted(dirs):
                directory = current_path / name
                if directory.is_symlink():
                    continue
                if _generated_dir(directory.relative_to(root)):
                    continue
                kept_dirs.append(name)
            dirs[:] = kept_dirs
            for name in sorted(files):
                path = current_path / name
                if path.is_symlink() or not path.is_file():
                    continue
                relative = path.relative_to(root)
                if _generated_file_path(relative):
                    continue
                yield path


def _run_git(root, *args):
    env = {name: value for name, value in os.environ.items() if not name.startswith("GIT_")}
    env["GIT_CONFIG_NOSYSTEM"] = "1"
    env["GIT_CONFIG_GLOBAL"] = os.devnull
    env["GIT_TERMINAL_PROMPT"] = "0"
    return subprocess.run(
        [
            "git", "-c", f"safe.directory={root.resolve().as_posix()}",
            "-C", str(root), *args,
        ],
        check=True, capture_output=True, env=env, timeout=GIT_TIMEOUT_SECONDS,
    )


def _git_tracked_files(root):
    if not (root / ".git").exists():
        return None
    try:
        completed = _run_git(root, "ls-files", "-z", "--", *OWN_ROOTS)
    except subprocess.CalledProcessError as error:
        stderr = error.stderr.decode("utf-8", errors="replace").strip() if error.stderr else ""
        raise RuntimeError(f"git ls-files failed in {root}: {stderr or error}") from error
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError(f"git ls-files unavailable in {root}: {error}") from error
    try:
        names = completed.stdout.decode("utf-8").split("\0")
    except UnicodeDecodeError as error:
        raise RuntimeError(f"git ls-files returned non-UTF-8 paths in {root}") from error
    return [root / name for name in names if name]


def own_source_files(root=ROOT):
    tracked = _git_tracked_files(root)
    candidates = tracked if tracked is not None else list(_walk_export_files(root))
    sources = []
    for path in candidates:
        if not path.is_file() or path.is_symlink():
            continue
        relative = path.relative_to(root)
        if _generated_file_path(relative) or not is_own_source(relative):
            continue
        sources.append(path)
    return sorted(sources, key=lambda path: path.relative_to(root).as_posix())


def license_violations(root=ROOT):
    wrong = []
    for path in own_source_files(root):
        relative = path.relative_to(root)
        try:
            raw = path.read_bytes()
        except OSError as error:
            wrong.append(f"{relative.as_posix()} (unreadable: {error})")
            continue
        try:
            text = raw.decode("utf-8-sig")
        except UnicodeDecodeError:
            wrong.append(f"{relative.as_posix()} (not UTF-8 text)")
            continue
        if not declares_project_license(text, relative):
            wrong.append(relative.as_posix())
    return wrong


class RepositoryContract(unittest.TestCase):
    def read(self, relative):
        return (ROOT / relative).read_text(encoding="utf-8")

    def test_extension_recommendations(self):
        recommendations = json.loads(self.read(".vscode/extensions.json"))["recommendations"]
        self.assertIn("Ac6.zephyr-workbench", recommendations)
        self.assertIn("Ac6.devicetree-manager-for-zephyr", recommendations)

    def test_real_board_policy_in_contribution_docs(self):
        contributing = self.read(".github/CONTRIBUTING.md")
        self.assertIn("实板验收要求", contributing)
        self.assertIn("当前提交", contributing)
        self.assertIn("阻塞合并", contributing)
        self.assertNotIn("QEMU", contributing)
        template = self.read(".github/pull_request_template.md")
        self.assertIn("| 实板验收 | 未执行 | 待填 | 是 |", template)
        self.assertIn("当前提交的实板通过证据", template)
        self.assertNotIn("QEMU", template)

    def test_ci_and_release_workflow(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("v*", workflow)
        self.assertIn("tools/release.py", workflow)
        self.assertIn("tools/dev.py test", workflow)
        self.assertIn("gh release create", workflow)
        self.assertIn("SHA256SUMS.txt", workflow)
        self.assertIn("ctest", workflow)

    def test_firmware_check_runs_all_module_suites(self):
        workflow = self.read(".github/workflows/build-release.yml")
        firmware = workflow.split("\n  firmware:\n", 1)[1].split("\n  desktop:\n", 1)[0]
        self.assertIn("for module in message router startup; do", firmware)
        self.assertIn('west build -b native_sim/native/64 -d "$build_dir" "$GITHUB_WORKSPACE/tests/$module"', firmware)
        self.assertIn('timeout 60s "$build_dir/zephyr/zephyr.exe"', firmware)
        self.assertIn("PROJECT EXECUTION SUCCESSFUL", firmware)
        self.assertIn("x86_64-zephyr-elf", firmware)
        self.assertIn("tools/dev.py test-firmware", firmware)
        self.assertIn(
            "hosttools/sysroots/x86_64-pokysdk-linux/usr/bin/qemu-system-i386",
            firmware,
        )
        sdk = firmware.index("Install Zephyr SDK 1.0.1")
        twister = firmware.index("Run Twister module tests")
        build = firmware.index("Build firmware")
        self.assertLess(sdk, twister)
        self.assertLess(twister, build)
        self.assertNotIn("continue-on-error: true", firmware)

    def test_zephyr_dependencies_installed_before_export(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("tools/ci-constraints.txt", workflow)
        self.assertIn('grep -hv \'^reuse\'', workflow)
        self.assertLess(workflow.index('python -m pip install -r "$reqs"'),
                        workflow.index("west update --narrow"))
        self.assertLess(workflow.index("west update --narrow"),
                        workflow.index("west zephyr-export"))

    def test_ci_actions_and_downloads_are_pinned_and_verified(self):
        workflow = self.read(".github/workflows/build-release.yml")
        uses = re.findall(r"uses:\s*([^\s#]+)", workflow)
        self.assertTrue(uses)
        for action in uses:
            self.assertRegex(action, r"^[^@]+@[0-9a-f]{40}$")
        self.assertIn("sha256sum -c sdk.sha256", workflow)
        self.assertIn("AQT_SOURCE: \"git+https://github.com/miurahr/aqtinstall.git@4c759852b1108cc801d8e24979136b895b5155d4\"",
                      workflow)
        self.assertIn('echo "$qemu_bin" >> "$GITHUB_PATH"', workflow)
        self.assertIn('qemu_bin="$sdk_root/hosttools/sysroots/x86_64-pokysdk-linux/usr/bin"',
                      workflow)
        self.assertIn("ztest-reports", workflow)
        self.assertIn("build/twister-out/twister.json", workflow)
        self.assertEqual(workflow.count("timeout-minutes:"), workflow.count("runs-on:"))
        self.assertEqual(workflow.count("checked_out=$GITHUB_SHA"), workflow.count("runs-on:"))

    def test_release_is_a_gated_draft(self):
        workflow = self.read(".github/workflows/build-release.yml")
        self.assertIn("needs: [firmware, desktop]", workflow)
        self.assertIn("--draft", workflow)
        self.assertIn("merge-base --is-ancestor", workflow)
        self.assertNotIn("--clobber", workflow)
        self.assertIn("实板验收", workflow)

    def test_gitee_mirror_workflow(self):
        mirror = self.read(".github/workflows/mirror-gitee.yml")
        self.assertIn("GITEE_TOKEN", mirror)
        self.assertIn("https://gitee.com/", mirror)
        self.assertIn("push --dry-run", mirror)
        self.assertIn("tags: ['**']", mirror)
        self.assertIn("needs: preflight", mirror)
        self.assertIn("needs.preflight.outputs.configured == 'true'", mirror)
        self.assertIn("ls-remote --tags", mirror)
        self.assertIn("missing=1", mirror)
        self.assertIn('exit "$missing"', mirror)
        self.assertNotIn("--force", mirror)
        self.assertNotIn("ubuntu-latest", mirror)
        uses = re.findall(r"uses:\s*([^\s#]+)", mirror)
        self.assertTrue(uses)
        for action in uses:
            self.assertRegex(action, r"^[^@]+@[0-9a-f]{40}$")

    def test_actions_are_kept_up_to_date_by_dependabot(self):
        dependabot = self.read(".github/dependabot.yml")
        self.assertIn("package-ecosystem: github-actions", dependabot)
        self.assertIn("interval: monthly", dependabot)

    def test_own_sources_declare_the_project_license(self):
        tracked = {path.relative_to(ROOT).as_posix() for path in own_source_files(ROOT)}
        for expected in EXPECTED_LICENSED_SOURCES:
            self.assertIn(expected, tracked)
        self.assertEqual(license_violations(ROOT), [])

    def test_zephyr_tests_are_discoverable_and_keep_caches_in_the_project(self):
        self.assertEqual(
            dev.FIRMWARE_TEST_SUITES,
            ("tests/message", "tests/router", "tests/startup"),
        )
        self.assertEqual(
            dev.FIRMWARE_TEST_SCENARIOS,
            ("bianliu_comm.message", "bianliu_comm.router", "bianliu_comm.startup"),
        )
        for suite, scenario in zip(dev.FIRMWARE_TEST_SUITES, dev.FIRMWARE_TEST_SCENARIOS):
            with self.subTest(suite=suite):
                declaration = self.read(f"{suite}/tests.yaml")
                self.assertIn(f"{scenario}:", declaration)
                self.assertIn("qemu_x86", declaration)
                cmake = self.read(f"{suite}/CMakeLists.txt")
                self.assertIn("USER_CACHE_DIR", cmake)
                self.assertIn("build/test-cache", cmake)
        self.assertIn("tools/dev.py test-firmware", self.read("tests/README.md"))

    def test_license_policy_matches_repository_files(self):
        license_text = self.read("LICENSE")
        self.assertIn("GNU GENERAL PUBLIC LICENSE", license_text)
        self.assertIn("Version 3, 29 June 2007", license_text)
        readme = self.read("README.md")
        self.assertIn(f"本仓库自有代码采用 {PROJECT_LICENSE}", readme)
        for path in ("`firmware/`", "`.github/`", "`tests/`", "`tools/`",
                     "`prototype/`", "`desktop/`", "`desktop/third_party/`"):
            self.assertIn(path, readme)
        self.assertIn("MIT License", readme)
        self.assertIn("qt6.natvis", readme)
        desktop_readme = self.read("desktop/README.md")
        self.assertIn(PROJECT_LICENSE, desktop_readme)
        self.assertIn("third_party/", desktop_readme)
        self.assertIn("MIT License", desktop_readme)
        upstream = self.read("desktop/UPSTREAM.md")
        self.assertIn("MIT License", upstream)
        self.assertIn(PROJECT_LICENSE, upstream)
        self.assertIn("third_party/", upstream)
        self.assertIn("qt6.natvis", upstream)
        third_party = self.read("desktop/third_party/ElaWidgetTools/LICENSE")
        self.assertIn("MIT License", third_party)
        self.assertIn("Permission is hereby granted, free of charge", third_party)

    def test_feature_design_docs_exist_per_feature(self):
        expected = {
            "message.md", "router.md", "ethernet-can3.md", "usb-cdc-acm.md", "can.md",
            "rs485.md", "storage-config.md", "management-upgrade.md", "robustness.md",
        }
        actual = {path.name for path in (ROOT / "docs/feature-design").glob("*.md")}
        self.assertTrue(expected <= actual, f"missing: {sorted(expected - actual)}")
        for name in expected:
            self.assertTrue((ROOT / "docs/feature-design" / name).stat().st_size > 0)

    def test_module_tests_use_module_names(self):
        self.assertTrue((ROOT / "tests/message/src/main.c").is_file())
        self.assertTrue((ROOT / "tests/router/src/main.c").is_file())
        self.assertTrue((ROOT / "tests/startup/src/main.c").is_file())
        self.assertTrue((ROOT / "tests/README.md").is_file())
        self.assertFalse((ROOT / "tests/core").exists())

    def test_build_output_directories_are_ignored(self):
        ignored = self.read(".gitignore")
        for entry in ("/build/", "/firmware/build/", "/dist/", "/release/",
                      "/.bianliu.local.json"):
            self.assertIn(entry, ignored)


class LicenseContractFixtures(unittest.TestCase):
    def test_accepts_supported_comment_forms_and_discovers_types(self):
        license_line = f"SPDX-License-Identifier: {PROJECT_LICENSE}"
        hash_header = f"# {license_line}\n"
        slash_header = f"// {license_line}\n"
        block_header = f"/* {license_line} */\n"
        cases = [
            ("firmware/src/main.c", block_header + "int main(void) { return 0; }\n"),
            (
                "firmware/src/block.c",
                f"/*\n * Copyright Example\n * {license_line}\n */\n",
            ),
            ("firmware/include/router.h", block_header),
            ("desktop/src/main.cpp", slash_header + "int main() {}\n"),
            ("desktop/src/doxygen.cpp", f"/** {license_line} */\n"),
            ("desktop/src/bang.cpp", f"/*! {license_line} */\n"),
            ("desktop/src/helper.hpp", slash_header),
            ("tools/dev.py", hash_header + "print('ok')\n"),
            (
                "tools/shebang.py",
                f"#!/usr/bin/env python3\n# -*- coding: utf-8 -*-\n{hash_header}",
            ),
            ("tools/bom.py", f"\ufeff{hash_header}"),
            ("tools/script.bash", hash_header),
            ("tools/setup.ps1", hash_header),
            ("tools/rules.mk", hash_header),
            ("tools/component.cc", slash_header),
            ("tools/component.cxx", slash_header),
            ("tools/component.hh", slash_header),
            ("tools/component.hxx", slash_header),
            ("tools/component.inl", slash_header),
            ("firmware/boards/example/board.dts", block_header),
            ("firmware/boards/example/board.dtsi", slash_header),
            ("firmware/boards/example/fragment.overlay", block_header),
            ("firmware/src/start.S", block_header),
            ("firmware/src/asm.s", f"@ {license_line}\n"),
            ("firmware/boards/example/linker.ld", block_header),
            ("firmware/boards/example/linker.lds", block_header),
            ("tools/build/helper.sh", hash_header),
            ("desktop/CMakeLists.txt", hash_header + "cmake_minimum_required(VERSION 3.16)\n"),
            ("tests/message/CMakeLists.txt", hash_header),
            ("firmware/Kconfig", hash_header),
            ("firmware/Kconfig.example", hash_header),
            ("firmware/boards/example/board_defconfig", hash_header),
            ("firmware/boards/example/board.yml", hash_header),
            ("firmware/boards/example/board.yaml", hash_header),
            ("firmware/prj.conf", hash_header),
            ("firmware/board.cmake", hash_header),
            (".github/workflows/example.yml", hash_header),
            (
                "prototype/index.html",
                f"<!DOCTYPE html>\n<!-- {license_line} -->\n<html></html>\n",
            ),
            ("prototype/page.htm", f"<!-- {license_line} -->\n<p></p>\n"),
            (
                "prototype/diagram.svg",
                f'<?xml version="1.0"?>\n<!-- {license_line} -->\n<svg/>\n',
            ),
            (
                "desktop/forms/main.ui",
                f'<?xml version="1.0"?>\n<!-- {license_line} -->\n<ui/>\n',
            ),
            ("desktop/resources/app.qrc", f"<!-- {license_line} -->\n<RCC/>\n"),
            ("desktop/view.xaml", f"<!-- {license_line} -->\n<View/>\n"),
        ]
        for name, text in cases:
            with self.subTest(name=name, text=text):
                self.assertTrue(declares_project_license(text, Path(name)))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in cases:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                sorted(name for name, _ in cases),
            )

    def test_rejects_invalid_or_missing_declarations(self):
        cases = [
            ("tools/empty.py", ""),
            ("tools/blank.py", "\n \n"),
            ("tools/shebang_only.py", "#!/usr/bin/env python3\n"),
            (
                "firmware/src/string.c",
                'const char *s = "SPDX-License-Identifier: GPL-3.0-or-later";\n',
            ),
            ("firmware/src/custom.c", "/* SPDX-License-Identifier: GPL-3.0-or-later-CUSTOM */\n"),
            (
                "firmware/src/or.c",
                "/* SPDX-License-Identifier: GPL-3.0-or-later OR Apache-2.0 */\n",
            ),
            (
                "firmware/src/with.c",
                "/* SPDX-License-Identifier: GPL-3.0-or-later WITH Classpath-exception-2.0 */\n",
            ),
            ("firmware/src/hash.c", "# SPDX-License-Identifier: GPL-3.0-or-later\n"),
            (
                "firmware/src/second_block.c",
                "/* Copyright Example */\n/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
            ),
            (
                "firmware/src/after_code.c",
                "int value;\n// SPDX-License-Identifier: GPL-3.0-or-later\n",
            ),
            (
                "tools/script.py",
                "print('x')\n# SPDX-License-Identifier: GPL-3.0-or-later\n",
            ),
            ("tools/mit.py", "# SPDX-License-Identifier: MIT\n"),
            (
                "firmware/src/embedded.c",
                "int value; /* SPDX-License-Identifier: GPL-3.0-or-later */\n",
            ),
            (
                "firmware/src/leading_blank.c",
                "\n/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
            ),
            (
                "firmware/src/unclosed.c",
                "/*\n * SPDX-License-Identifier: GPL-3.0-or-later\n",
            ),
            (
                "desktop/src/unclosed_doxygen.cpp",
                "/** SPDX-License-Identifier: GPL-3.0-or-later\n",
            ),
            (
                "prototype/unclosed.html",
                "<!DOCTYPE html>\n<!-- SPDX-License-Identifier: GPL-3.0-or-later\n",
            ),
        ]
        for name, text in cases:
            with self.subTest(name=name, text=text):
                self.assertFalse(declares_project_license(text, Path(name)))

    def test_export_fixture_checks_source_types_and_build_dirs(self):
        license_header = "SPDX-License-Identifier: GPL-3.0-or-later"
        valid = {
            "firmware/src/main.c": f"/* {license_header} */\n",
            "tests/message/src/main.c": f"/* {license_header} */\n",
            "tools/dev.py": f"# {license_header}\n",
            "tools/build/helper.py": f"# {license_header}\n",
            "desktop/src/main.cpp": f"// {license_header}\n",
            "desktop/builders/helper.cpp": f"// {license_header}\n",
            ".github/workflows/example.yml": f"# {license_header}\n",
            "prototype/index.html": f"<!DOCTYPE html>\n<!-- {license_header} -->\n<html/>\n",
            "prototype/diagram.svg": f'<?xml version="1.0"?>\n<!-- {license_header} -->\n<svg/>\n',
            "desktop/forms/main.ui": f'<?xml version="1.0"?>\n<!-- {license_header} -->\n<ui/>\n',
            "desktop/resources/app.qrc": f"<!-- {license_header} -->\n<RCC/>\n",
            "desktop/src/doxygen.cpp": f"/** {license_header} */\n",
            "desktop/src/bang.cpp": f"/*! {license_header} */\n",
        }
        ignored = {
            "firmware/build/primary/generated.c": "",
            "firmware/build-debug/generated.c": "",
            "desktop/build-debug/generated.cpp": "",
            "tests/build/generated.c": "",
            "tests/message/build/generated.c": "",
            "tools/__pycache__/dev.py": "",
            "tests/README.md": "# docs\n",
            "prototype/DESIGN_SPEC.md": "# docs\n",
            "tools/values.json": "{}\n",
            "desktop/third_party/ElaWidgetTools/ElaWidgetTools/Thing.cpp": "",
            "desktop/assets/icon.png": "",
            "firmware/assets/font.ttf": "",
            "tools/.gitkeep": "",
        }
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in {**valid, **ignored}.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                sorted(valid),
            )
            self.assertEqual(license_violations(root), [])
            missing = root / "firmware/boards/example/new.dtsi"
            missing.parent.mkdir(parents=True, exist_ok=True)
            missing.write_text("// no license\n", encoding="utf-8")
            self.assertEqual(license_violations(root), ["firmware/boards/example/new.dtsi"])
            missing.write_text(f"// {license_header}\n", encoding="utf-8")
            self.assertEqual(license_violations(root), [])

    def test_binary_source_reports_encoding_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bad = root / "firmware/src/bad.c"
            bad.parent.mkdir(parents=True, exist_ok=True)
            bad.write_bytes(b"\xff\xfe")
            self.assertEqual(license_violations(root), ["firmware/src/bad.c (not UTF-8 text)"])

    def test_export_fixture_skips_symlinks(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "firmware/src/main.c"
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_text(
                "/* SPDX-License-Identifier: GPL-3.0-or-later */\n", encoding="utf-8"
            )
            link = root / "firmware/src/link.c"
            try:
                link.symlink_to(source)
            except (OSError, NotImplementedError):
                self.skipTest("symlink creation is not permitted on this host")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                ["firmware/src/main.c"],
            )
            link.unlink()
            link.symlink_to(root / "firmware/src/missing.c")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                ["firmware/src/main.c"],
            )
            self.assertEqual(license_violations(root), [])

    def test_git_mode_ignores_untracked_scratch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tracked = {
                "firmware/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tests/message/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tools/dev.py": "# SPDX-License-Identifier: GPL-3.0-or-later\n",
                "desktop/src/main.cpp": "// SPDX-License-Identifier: GPL-3.0-or-later\n",
                "desktop/builders/helper.cpp": "// SPDX-License-Identifier: GPL-3.0-or-later\n",
                "firmware/build/primary/generated.c": "/* generated, not a contract input */\n",
            }
            for name, text in tracked.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            _run_git(root, "init", "-q")
            _run_git(root, "add", "--", *tracked)
            expected = sorted(
                name for name in tracked if not name.startswith("firmware/build/")
            )
            scratch = root / "tools/local_scratch.py"
            scratch.write_text("# temporary scratch without license\n", encoding="utf-8")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                expected,
            )
            self.assertEqual(license_violations(root), [])
            _run_git(root, "add", "--", "tools/local_scratch.py")
            self.assertEqual(license_violations(root), ["tools/local_scratch.py"])

    def test_git_command_failures_are_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / ".git").mkdir()
            with self.assertRaises(RuntimeError) as caught:
                own_source_files(root)
            message = str(caught.exception).lower()
            self.assertIn("git ls-files failed", message)
            self.assertTrue("fatal" in message or "not a git repository" in message)


if __name__ == "__main__":
    unittest.main()
