# SPDX-License-Identifier: GPL-3.0-or-later
"""Check repository configuration contracts without building or touching hardware."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
PROJECT_LICENSE = "GPL-3.0-or-later"
SPDX_LINE = re.compile(r"SPDX-License-Identifier:\s*GPL-3\.0-or-later")
OWN_ROOTS = ("firmware", "tests", "tools", "desktop")
EXPECTED_LICENSED_SOURCES = (
    "firmware/src/main.c",
    "tests/message/src/main.c",
    "tests/router/src/main.c",
    "tools/dev.py",
    "desktop/src/main.cpp",
)
NON_SOURCE_NAMES = {".gitignore"}
NON_SOURCE_SUFFIXES = {".md", ".json", ".rst", ".txt"}
HASH_COMMENT_SUFFIXES = {
    ".py", ".sh", ".bash", ".yml", ".yaml", ".conf", ".cmake", ".mk", ".ps1",
}
SLASH_COMMENT_SUFFIXES = {
    ".c", ".h", ".cpp", ".cc", ".cxx", ".hpp", ".hh", ".hxx", ".inl",
    ".dts", ".dtsi", ".overlay", ".ld", ".lds",
}
ASSEMBLY_COMMENT_MARKERS = ("/*", "//", "@", ";")
GIT_ENV_NAMES = {
    "GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY",
    "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_CEILING_DIRECTORIES",
    "GIT_DISCOVERY_ACROSS_FILESYSTEM",
}


def is_own_source(relative):
    if relative.parts[:2] == ("desktop", "third_party"):
        return False
    if relative.name == "CMakeLists.txt":
        return True
    return (relative.name not in NON_SOURCE_NAMES
            and relative.suffix.lower() not in NON_SOURCE_SUFFIXES)


def comment_markers(relative):
    suffix = relative.suffix.lower()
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
    if stripped.startswith("*"):
        stripped = stripped[1:].lstrip()
    return stripped


def _first_comment_lines(text, markers):
    lines = text.lstrip("\ufeff").splitlines()
    if not lines:
        return []
    start = 1 if lines[0].startswith("#!") else 0
    if start >= len(lines):
        return []
    first = lines[start].lstrip()
    if not first:
        return []
    if "/*" in markers and first.startswith("/*"):
        remainder = first[2:]
        if "*/" in remainder:
            return [remainder.split("*/", 1)[0]]
        collected = [remainder]
        for line in lines[start + 1:]:
            stripped = line.strip()
            if "*/" in stripped:
                collected.append(_strip_block_prefix(stripped.split("*/", 1)[0]))
                break
            collected.append(_strip_block_prefix(stripped))
        return collected
    for marker in markers:
        if marker == "/*":
            continue
        if first.startswith(marker):
            collected = [first[len(marker):]]
            for line in lines[start + 1:]:
                stripped = line.lstrip()
                matching = next(
                    (item for item in markers if item != "/*" and stripped.startswith(item)),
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


def _generated_export_path(relative):
    parts = relative.parts
    if "__pycache__" in parts or relative.suffix.lower() == ".pyc":
        return True
    if len(parts) >= 3 and parts[0] == "firmware":
        return parts[1] == "build" or parts[1].startswith(("build-", "build_"))
    if len(parts) >= 3 and parts[0] == "desktop":
        return parts[1].startswith("build")
    return False


def _walk_export_files(root):
    for base in OWN_ROOTS:
        base_dir = root / base
        if not base_dir.is_dir():
            continue
        for path in sorted(base_dir.rglob("*")):
            if path.is_file() and not _generated_export_path(path.relative_to(root)):
                yield path


def _run_git(root, *args):
    env = {
        name: value for name, value in os.environ.items()
        if name not in GIT_ENV_NAMES and not name.startswith("GIT_CONFIG_")
    }
    return subprocess.run(
        [
            "git", "-c", f"safe.directory={root.resolve().as_posix()}",
            "-C", str(root), *args,
        ],
        check=True, capture_output=True, env=env,
    )


def _git_tracked_files(root):
    if not (root / ".git").exists():
        return None
    try:
        completed = _run_git(root, "ls-files", "-z", "--", *OWN_ROOTS)
        names = completed.stdout.decode("utf-8").split("\0")
    except (OSError, subprocess.CalledProcessError, UnicodeDecodeError):
        return None
    return [root / name for name in names if name]


def own_source_files(root=ROOT):
    tracked = _git_tracked_files(root)
    candidates = tracked if tracked is not None else list(_walk_export_files(root))
    sources = [
        path for path in candidates
        if path.is_file() and is_own_source(path.relative_to(root))
    ]
    return sorted(sources, key=lambda path: path.relative_to(root).as_posix())


def license_violations(root=ROOT):
    wrong = []
    for path in own_source_files(root):
        relative = path.relative_to(root)
        try:
            text = path.read_text(encoding="utf-8-sig")
        except (OSError, UnicodeDecodeError):
            wrong.append(f"{relative.as_posix()} (not readable UTF-8 text)")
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

    def test_zephyr_dependencies_installed_before_export(self):
        workflow = self.read(".github/workflows/build-release.yml")
        commands = [line.strip() for line in workflow.splitlines()]
        install = commands.index(
            'python -m pip install -r "$(west config manifest.path)/scripts/requirements.txt"'
        )
        self.assertLess(install, commands.index("west zephyr-export"))

    def test_gitee_mirror_workflow(self):
        mirror = self.read(".github/workflows/mirror-gitee.yml")
        self.assertIn("GITEE_TOKEN", mirror)
        self.assertIn("https://gitee.com/", mirror)
        self.assertIn("push --dry-run", mirror)
        self.assertIn("tags: ['**']", mirror)

    def test_own_sources_declare_the_project_license(self):
        tracked = {path.relative_to(ROOT).as_posix() for path in own_source_files(ROOT)}
        for expected in EXPECTED_LICENSED_SOURCES:
            self.assertIn(expected, tracked)
        self.assertEqual(license_violations(ROOT), [])

    def test_license_policy_matches_repository_files(self):
        license_text = self.read("LICENSE")
        self.assertIn("GNU GENERAL PUBLIC LICENSE", license_text)
        self.assertIn("Version 3, 29 June 2007", license_text)
        readme = self.read("README.md")
        self.assertIn(f"本仓库自有代码采用 {PROJECT_LICENSE}", readme)
        self.assertIn("`desktop/third_party/ElaWidgetTools/`", readme)
        self.assertIn("MIT License", readme)
        desktop_readme = self.read("desktop/README.md")
        self.assertIn(PROJECT_LICENSE, desktop_readme)
        self.assertIn("third_party/ElaWidgetTools/", desktop_readme)
        upstream = self.read("desktop/UPSTREAM.md")
        self.assertIn("MIT License", upstream)
        self.assertIn(PROJECT_LICENSE, upstream)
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
        self.assertTrue((ROOT / "tests/README.md").is_file())
        self.assertFalse((ROOT / "tests/core").exists())


class LicenseContractFixtures(unittest.TestCase):
    def test_accepts_supported_comment_forms(self):
        license_line = f"SPDX-License-Identifier: {PROJECT_LICENSE}"
        cases = [
            ("firmware/src/main.c", f"/* {license_line} */\nint main(void) {{ return 0; }}\n"),
            (
                "firmware/src/main.c",
                f"/*\n * Copyright Example\n * {license_line}\n */\n",
            ),
            ("desktop/src/main.cpp", f"// {license_line}\nint main() {{}}\n"),
            ("tools/dev.py", f"# {license_line}\nprint('ok')\n"),
            (
                "tools/dev.py",
                f"#!/usr/bin/env python3\n# -*- coding: utf-8 -*-\n# {license_line}\n",
            ),
            ("tools/dev.py", f"\ufeff# {license_line}\n"),
            ("firmware/boards/example/board.dtsi", f"// {license_line}\n"),
            ("firmware/boards/example/fragment.overlay", f"/* {license_line} */\n"),
            ("firmware/src/start.S", f"/* {license_line} */\n"),
            ("firmware/boards/example/linker.ld", f"/* {license_line} */\n"),
            ("tools/build/helper.sh", f"# {license_line}\n"),
            ("tools/helper.hpp", f"// {license_line}\n"),
            (
                "desktop/CMakeLists.txt",
                f"# {license_line}\ncmake_minimum_required(VERSION 3.16)\n",
            ),
            ("firmware/Kconfig.example", f"# {license_line}\n"),
            ("firmware/boards/example/board_defconfig", f"# {license_line}\n"),
        ]
        for name, text in cases:
            with self.subTest(name=name, text=text):
                self.assertTrue(declares_project_license(text, Path(name)))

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
        ]
        for name, text in cases:
            with self.subTest(name=name, text=text):
                self.assertFalse(declares_project_license(text, Path(name)))

    def test_export_fixture_checks_source_types_and_build_dirs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            valid = {
                "firmware/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tests/message/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tools/dev.py": "# SPDX-License-Identifier: GPL-3.0-or-later\n",
                "tools/build/helper.py": "# SPDX-License-Identifier: GPL-3.0-or-later\n",
                "desktop/src/main.cpp": "// SPDX-License-Identifier: GPL-3.0-or-later\n",
            }
            ignored = {
                "firmware/build/primary/generated.c": "",
                "firmware/build-debug/generated.c": "",
                "desktop/build-debug/generated.cpp": "",
                "tools/__pycache__/dev.py": "",
                "tests/README.md": "# docs\n",
                "tools/values.json": "{}\n",
                "desktop/third_party/ElaWidgetTools/ElaWidgetTools/Thing.cpp": "",
            }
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
            missing.write_text(
                "// SPDX-License-Identifier: GPL-3.0-or-later\n", encoding="utf-8"
            )
            self.assertEqual(license_violations(root), [])

    def test_git_mode_ignores_untracked_scratch(self):
        if shutil.which("git") is None:
            self.skipTest("git is not installed")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tracked = {
                "firmware/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tests/message/src/main.c": "/* SPDX-License-Identifier: GPL-3.0-or-later */\n",
                "tools/dev.py": "# SPDX-License-Identifier: GPL-3.0-or-later\n",
                "desktop/src/main.cpp": "// SPDX-License-Identifier: GPL-3.0-or-later\n",
            }
            for name, text in tracked.items():
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            try:
                _run_git(root, "init", "-q")
                _run_git(root, "add", "--", *tracked)
            except (OSError, subprocess.CalledProcessError) as error:
                self.skipTest(f"git fixture unavailable: {error}")
            scratch = root / "tools/local_scratch.py"
            scratch.write_text("# temporary scratch without license\n", encoding="utf-8")
            self.assertEqual(
                [path.relative_to(root).as_posix() for path in own_source_files(root)],
                sorted(tracked),
            )
            self.assertEqual(license_violations(root), [])
            _run_git(root, "add", "--", "tools/local_scratch.py")
            self.assertEqual(license_violations(root), ["tools/local_scratch.py"])


if __name__ == "__main__":
    unittest.main()
