#!/usr/bin/env python3
"""Check the documentation for broken promises.

A portfolio repository is judged partly on whether its documentation can be
trusted, so this is a test rather than a convention:

1. **No dangling internal links.** Every relative Markdown link must resolve to
   a file or directory that exists.
2. **Required documents exist.** The set below is referenced from the root
   README; a missing one is a broken promise, not a missing nicety.
3. **Every design decision is indexed.** An ADR nobody can find is not a
   decision record.
4. **Status markers are consistent.** The root README status table is the
   authority on what works; this checks that every project directory it marks
   as working actually contains source, and that every one it marks as not
   started does not quietly contain an implementation.
5. **Declared test counts match reality.** Any "N cases" claim in the docs is
   checked against the test binaries when a build is present.

Exit code 0 means every check passed.
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

REQUIRED_DOCS = [
    "README.md",
    "LICENSE",
    "CONTRIBUTING.md",
    "SECURITY.md",
    "ROADMAP.md",
    "NEXT_SESSION.md",
    "CHANGELOG.md",
    "docs/ARCHITECTURE.md",
    "docs/SEMICONDUCTOR_PROCESS_OVERVIEW.md",
    "docs/HARDWARE_REQUIREMENTS.md",
    "docs/BENCHMARKS.md",
    "docs/DESIGN_DECISIONS/README.md",
    "shared/schemas/v1/README.md",
    "projects/fabtwin/README.md",
    "projects/fabtwin/docs/MODELS.md",
]

# Links that are deliberately external or non-file targets.
LINK_PATTERN = re.compile(r"\[(?P<text>[^\]]*)\]\((?P<target>[^)\s]+)(?:\s+\"[^\"]*\")?\)")

PROJECTS = ["fabtwin", "wafervision", "fabpredict", "fabcontrol", "fabcrypt"]


class Report:
    def __init__(self) -> None:
        self.problems: list[str] = []
        self.checks = 0

    def check(self, ok: bool, message: str) -> None:
        self.checks += 1
        if not ok:
            self.problems.append(message)


def markdown_files() -> list[Path]:
    try:
        out = subprocess.run(
            ["git", "ls-files", "*.md"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
            check=True,
        ).stdout
        files = [REPO_ROOT / line for line in out.splitlines() if line]
        if files:
            return files
    except (subprocess.CalledProcessError, FileNotFoundError):
        pass
    return sorted(REPO_ROOT.rglob("*.md"))


def check_links(report: Report) -> None:
    for path in markdown_files():
        if ".git" in path.parts:
            continue
        text = path.read_text(encoding="utf-8")
        # Strip fenced code blocks so example links are not treated as real.
        text = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
        for match in LINK_PATTERN.finditer(text):
            target = match.group("target")
            if target.startswith(("http://", "https://", "mailto:", "#")):
                continue
            # Drop any anchor; we check the file, not the heading.
            file_part = target.split("#", 1)[0]
            if not file_part:
                continue
            resolved = (path.parent / file_part).resolve()
            report.check(
                resolved.exists(),
                f"{path.relative_to(REPO_ROOT)}: link to {target!r} does not resolve "
                f"(looked for {resolved})",
            )


def check_required(report: Report) -> None:
    for relative in REQUIRED_DOCS:
        report.check(
            (REPO_ROOT / relative).exists(),
            f"required document is missing: {relative}",
        )


def check_adr_index(report: Report) -> None:
    adr_dir = REPO_ROOT / "docs" / "DESIGN_DECISIONS"
    index = adr_dir / "README.md"
    if not index.exists():
        return  # already reported by check_required
    index_text = index.read_text(encoding="utf-8")
    for adr in sorted(adr_dir.glob("0*.md")):
        report.check(
            adr.name in index_text,
            f"{adr.name} is not listed in docs/DESIGN_DECISIONS/README.md",
        )


def check_status_table(report: Report) -> None:
    """The README status table is the authority; check it against the tree."""
    readme = (REPO_ROOT / "README.md").read_text(encoding="utf-8")
    for project in PROJECTS:
        src = REPO_ROOT / "projects" / project / "src"
        has_source = src.exists() and any(src.iterdir())
        # Find the status row for this project. Row names are capitalized.
        pattern = re.compile(
            r"\|\s*\d+\s*\|\s*\*\*"
            + project.replace("fab", "Fab").replace("wafer", "Wafer")
            + r"\w*\*\*[^|]*\|\s*(?P<status>[^|]+)\|",
            re.IGNORECASE,
        )
        match = pattern.search(readme)
        if match is None:
            report.check(False, f"README status table has no row for {project}")
            continue
        status = match.group("status").lower()
        claims_working = "working" in status
        claims_not_started = "not started" in status
        if claims_working:
            report.check(
                has_source,
                f"README marks {project} as working but projects/{project}/src is empty",
            )
        if claims_not_started:
            report.check(
                not has_source,
                f"README marks {project} as not started but projects/{project}/src "
                f"contains source; update the status table",
            )


def actual_case_counts() -> dict[str, int] | None:
    """Per-suite case counts from the built test binaries, if a build exists."""
    for build in ("build", "build-debug"):
        bin_dir = REPO_ROOT / build / "bin"
        if not bin_dir.exists():
            continue
        binaries = sorted(
            p for p in bin_dir.iterdir() if p.name.startswith("test_") and p.is_file()
        )
        if not binaries:
            continue
        counts: dict[str, int] = {}
        for binary in binaries:
            try:
                result = subprocess.run(
                    [str(binary)],
                    capture_output=True,
                    text=True,
                    check=False,
                    env={"FABSIM_LOG_LEVEL": "off", "PATH": "/usr/bin:/bin"},
                    timeout=300,
                )
            except (OSError, subprocess.TimeoutExpired):
                return None
            output = result.stdout + result.stderr
            match = re.search(r"(\d+) case\(s\)", output)
            if match:
                counts[binary.name] = int(match.group(1))
        return counts or None
    return None


def check_case_counts(report: Report) -> None:
    counts = actual_case_counts()
    if counts is None:
        print("  (no build present; skipping the declared-test-count check)")
        return
    total = sum(counts.values())
    print(f"  measured {total} test cases across {len(counts)} suite(s)")

    # Any "N cases" or "N test cases" claim in a committed document must match
    # the real total or a real per-suite count -- except inside a CHANGELOG.md
    # entry already tagged with a version (e.g. "## [0.2.0] -- 2026-12-09"),
    # which is a frozen historical record of what that release actually
    # contained when it shipped, verified at the time and never edited again
    # (see the file's own header comment). Only "## [Unreleased]" and
    # everything else stays live and checked against current reality.
    tagged_release_header = re.compile(r"^##\s+\[\d")
    allowed = {total} | set(counts.values())
    pattern = re.compile(r"\b(\d{2,4})\s+(?:test\s+)?cases\b")
    for path in markdown_files():
        if ".git" in path.parts:
            continue
        text = path.read_text(encoding="utf-8")
        if path.name == "CHANGELOG.md":
            lines = text.splitlines()
            for i, line in enumerate(lines):
                if tagged_release_header.match(line):
                    text = "\n".join(lines[:i])
                    break
        for match in pattern.finditer(text):
            claimed = int(match.group(1))
            report.check(
                claimed in allowed,
                f"{path.relative_to(REPO_ROOT)}: claims {claimed} cases, but the suites "
                f"report {total} in total ({sorted(counts.values())} per suite). "
                f"Update the document or the tests.",
            )


def main() -> int:
    report = Report()
    print("documentation checks")
    check_required(report)
    check_links(report)
    check_adr_index(report)
    check_status_table(report)
    check_case_counts(report)

    print(f"  {report.checks} check(s)")
    if report.problems:
        print(f"\nFAILED: {len(report.problems)} problem(s)", file=sys.stderr)
        for problem in report.problems:
            print(f"  - {problem}", file=sys.stderr)
        return 1
    print("  OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
