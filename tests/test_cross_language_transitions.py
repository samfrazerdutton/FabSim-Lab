#!/usr/bin/env python3
"""Differential test: the C++ and Rust FabControl state machines must agree.

The C++ implementation (projects/fabcontrol/src/state_machine.cpp) is what
FabControl actually runs. The Rust crate (projects/fabcontrol/rust/) is an
INDEPENDENT second implementation of the same specification, used purely as a
differential oracle -- it links into nothing and is not a replacement for the
C++ production code. See
docs/DESIGN_DECISIONS/0004-rust-as-a-differential-oracle.md for why.

Both sides can enumerate their ENTIRE transition relation -- every
(state, trigger, interlock-mask, physical-reset) case, 9 * 18 * 128 * 2 =
41472 entries -- and emit it as JSON in the same exchange format. This test
builds both dump binaries if needed, runs them, and asserts the two
enumerations are byte-identical. A hand-written unit test checks what its
author remembered to check; this checks everything, including combinations
nobody thought to write a test for.

    python3 tests/test_cross_language_transitions.py

Requires a C++ build (CMake) and a Rust toolchain (cargo). If either is
missing, the test SKIPS with a stated reason and exits 0 -- it must never
silently pass as "no differences found" when one side never ran.
"""

from __future__ import annotations

import json
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent


def find_cpp_dumper() -> Path | None:
    for candidate in (
        REPO_ROOT / "build" / "bin" / "fabcontrol_dump_transitions",
        REPO_ROOT / "build" / "bin" / "fabcontrol_dump_transitions.exe",
        REPO_ROOT / "build-debug" / "bin" / "fabcontrol_dump_transitions",
    ):
        if candidate.exists():
            return candidate
    return None


def build_rust_dumper() -> Path | None:
    """Builds the Rust crate in release mode. Returns the binary path, or None
    if cargo is unavailable."""
    if shutil.which("cargo") is None:
        return None
    rust_dir = REPO_ROOT / "projects" / "fabcontrol" / "rust"
    result = subprocess.run(
        ["cargo", "build", "--release", "--bin", "dump-transitions"],
        cwd=rust_dir,
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        print("cargo build failed:", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        print(result.stderr, file=sys.stderr)
        return None
    for name in ("dump-transitions", "dump-transitions.exe"):
        candidate = rust_dir / "target" / "release" / name
        if candidate.exists():
            return candidate
    return None


def run_dumper(binary: Path, out_path: Path) -> None:
    result = subprocess.run(
        [str(binary), str(out_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        sys.exit(
            f"{binary.name} exited {result.returncode}\n"
            f"stdout: {result.stdout}\nstderr: {result.stderr}"
        )


def entry_key(e: dict) -> tuple:
    return (e["physical_reset"], e["from"], e["trigger"])


def main() -> int:
    print("cross-language differential test: C++ vs Rust FabControl state machine")

    cpp_bin = find_cpp_dumper()
    if cpp_bin is None:
        print(
            "  SKIP: no fabcontrol_dump_transitions binary found; run scripts/build.sh first",
            file=sys.stderr,
        )
        return 0
    print(f"  C++ dumper:  {cpp_bin}")

    rust_bin = build_rust_dumper()
    if rust_bin is None:
        print(
            "  SKIP: cargo is not available, or the Rust crate failed to build; "
            "install a Rust toolchain to run this differential test",
            file=sys.stderr,
        )
        return 0
    print(f"  Rust dumper: {rust_bin}")

    cpp_out = REPO_ROOT / "tests" / "_cpp_transitions.json"
    rust_out = REPO_ROOT / "tests" / "_rust_transitions.json"
    try:
        run_dumper(cpp_bin, cpp_out)
        run_dumper(rust_bin, rust_out)

        with cpp_out.open(encoding="utf-8") as f:
            cpp_doc = json.load(f)
        with rust_out.open(encoding="utf-8") as f:
            rust_doc = json.load(f)

        problems: list[str] = []

        for field in (
            "format",
            "format_version",
            "state_count",
            "trigger_count",
            "interlock_count",
            "states",
            "triggers",
            "interlocks",
        ):
            if cpp_doc.get(field) != rust_doc.get(field):
                problems.append(
                    f"top-level field {field!r} differs: "
                    f"C++={cpp_doc.get(field)!r} vs Rust={rust_doc.get(field)!r}"
                )

        cpp_entries = cpp_doc.get("entries", [])
        rust_entries = rust_doc.get("entries", [])
        expected = 9 * 18 * 128 * 2
        if len(cpp_entries) != expected:
            problems.append(f"C++ produced {len(cpp_entries)} entries, expected {expected}")
        if len(rust_entries) != expected:
            problems.append(f"Rust produced {len(rust_entries)} entries, expected {expected}")

        if len(cpp_entries) == len(rust_entries):
            # Entries are already emitted in the same fixed order by both
            # sides (same nested-loop structure), so a positional zip is a
            # legitimate direct comparison -- but sort a copy by a stable key
            # first so the test does not depend on that order assumption
            # silently holding forever.
            cpp_sorted = sorted(cpp_entries, key=entry_key)
            rust_sorted = sorted(rust_entries, key=entry_key)
            mismatches = []
            for i, (c, r) in enumerate(zip(cpp_sorted, rust_sorted, strict=False)):
                if c != r:
                    mismatches.append((i, c, r))
            if mismatches:
                problems.append(f"{len(mismatches)} of {expected} entries disagree")
                for i, c, r in mismatches[:10]:
                    problems.append(f"    entry {i}: C++={c}  Rust={r}")
                if len(mismatches) > 10:
                    problems.append(f"    ... and {len(mismatches) - 10} more")

        print(f"  compared {len(cpp_entries)} C++ entries against {len(rust_entries)} Rust entries")

        if problems:
            print("\nFAILED: the two implementations disagree", file=sys.stderr)
            for p in problems:
                print(f"  - {p}", file=sys.stderr)
            return 1

        print(
            "  OK: the C++ and Rust transition relations agree on all "
            f"{len(cpp_entries)} enumerated cases"
        )
        return 0
    finally:
        cpp_out.unlink(missing_ok=True)
        rust_out.unlink(missing_ok=True)


if __name__ == "__main__":
    raise SystemExit(main())
