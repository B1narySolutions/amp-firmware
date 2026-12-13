#!/usr/bin/env python3
"""Fails when a document names something that no longer exists.

In every tracked Markdown file: relative links, `paths/in/backticks` and `make targets` must exist.
In code and scripts: so must any docs/*.md they point to. A path may be relative to the file, to its
firmware's folder (seed/ or touchscreen/) or to the repository. Run with make check-docs.
"""

import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Generated or downloaded, so absent from a fresh clone.
ABSENT = re.compile(r"(^|/)(build|libs|logs|\.venv|results|managed_components|models/(local|download|golden))(/|$)|(^|/)(sdkconfig|compile_commands\.json)$")
# Paths in the amp-hardware repository.
ELSEWHERE = re.compile(r"^(legacy/|audio-board/)")
PATH = re.compile(r"^[\w.-]*(/[\w.-]+)*/?$")


def tracked():
    out = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True, check=True)
    return [ROOT / line for line in out.stdout.splitlines() if (ROOT / line).is_file()]


def bases(doc):
    """Where a path written in doc may start from."""
    folder = ROOT / doc.relative_to(ROOT).parts[0]
    return [doc.parent, ROOT] + ([folder] if folder.is_dir() else [])


def exists(doc, path):
    return any((base / path).exists() for base in bases(doc))


def make_targets():
    makefiles = [ROOT / "Makefile", ROOT / "seed/Makefile"]
    return {target for makefile in makefiles for target in re.findall(r"^([\w-]+):", makefile.read_text(), re.M)}


def problems_in_markdown(doc, text):
    for link in re.findall(r"\]\(([^)\s]+)\)", text):
        path = link.split("#")[0]
        if path and not re.match(r"[a-z]+:", link) and not exists(doc, path):
            yield f"link to {link}"
    for code in re.findall(r"`([^`\n]+)`", text):
        # Paths: anything with a slash and a file extension or a trailing slash.
        looks_like_path = "/" in code and PATH.match(code) and (code.endswith("/") or re.search(r"\.\w+$", code))
        if looks_like_path and not code.startswith("/") and not ABSENT.search(code) and not ELSEWHERE.match(code) and not exists(doc, code):
            yield f"path {code}"
        target = re.match(r"make ([a-z][\w-]*)", code)
        if target and target.group(1) not in make_targets():
            yield f"make target {target.group(1)}"


def problems_in_code(source, text):
    for path in re.findall(r"(?<![\w/])((?:[\w.-]+/)*docs/[\w.-]+\.md)\b", text):
        if not exists(source, path):
            yield f"document {path}"


def problems(path, text):
    return problems_in_markdown(path, text) if path.suffix == ".md" else problems_in_code(path, text)


def main():
    failures = 0
    for path in tracked():
        if path.suffix in (".png", ".patch", ".wav"):
            continue
        for problem in problems(path, path.read_text(encoding="utf-8", errors="replace")):
            print(f"{path.relative_to(ROOT)}: no such {problem}")
            failures += 1
    print(f"{failures} dead reference(s) in the docs." if failures else "No dead references in the docs.")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
