#!/usr/bin/env python3
"""One-command GhostFrame release: bump -> build -> package -> verify.

This is the only supported way to cut a release (see RELEASING.md and
AGENTS.md). It exists so a maintainer (or any AI agent) never has to remember
the steps, and so every release contains the autoupdate manifest
(`dist/latest.json`) with the correct hash for the exact setup bytes.

Usage:
    python tools/release.py                 # bump patch version, build, package, verify
    python tools/release.py 0.2.0           # release a specific version
    python tools/release.py 0.2.0 --notes "What changed"
    python tools/release.py --skip-build    # repackage + verify existing build/bin
    python tools/release.py --no-bump       # package current version as-is
    python tools/release.py --publish       # also create the GitHub release with gh

After a successful run, upload the files listed under "READY TO PUBLISH"
to the GitHub release (RELEASING.md has the step-by-step), or pass
--publish to let `gh` do that, if it is installed and logged in.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"
VERSION_HEADER = ROOT / "common" / "build_version.h"
sys.path.insert(0, str(ROOT))

from tools.package_release import read_version, sha256  # noqa: E402


def parse_version(text: str) -> tuple[int, int, int]:
    parts = text.strip().split(".")
    if len(parts) != 3 or not all(part.isdigit() for part in parts):
        raise SystemExit(f"version must look like 0.1.3, got: {text!r}")
    return int(parts[0]), int(parts[1]), int(parts[2])


def bump_header(version: str, build: int) -> None:
    text = VERSION_HEADER.read_text(encoding="ascii")
    timestamp = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    replacements = (
        (r'#define BUILD_NUMBER \d+', f"#define BUILD_NUMBER {build}"),
        (r'#define CAPTURE_VERSION "[^"]+"', f'#define CAPTURE_VERSION "{version}"'),
        (r'#define CAPTURE_VERSION_WIDE L"[^"]+"', f'#define CAPTURE_VERSION_WIDE L"{version}"'),
        (r'#define BUILD_TIMESTAMP "[^"]+"', f'#define BUILD_TIMESTAMP "{timestamp}"'),
    )
    for pattern, replacement in replacements:
        text, count = re.subn(pattern, replacement.replace("\\", "\\\\"), text, count=1)
        if count != 1:
            raise SystemExit(f"could not update {pattern} in {VERSION_HEADER}")
    VERSION_HEADER.write_text(text, encoding="ascii")
    print(f"version -> {version} (build {build})")


def run(command: list[str], env: dict[str, str] | None = None) -> None:
    print(f"\n$ {' '.join(command)}", flush=True)
    completed = subprocess.run(command, cwd=ROOT, env=env)
    if completed.returncode != 0:
        raise SystemExit(f"command failed ({completed.returncode}): {' '.join(command)}")


def verify(version: str, build: int) -> dict:
    setup = DIST / "GhostFrameSetup.exe"
    latest_path = DIST / "latest.json"
    if not setup.is_file() or not latest_path.is_file():
        raise SystemExit(f"release artifacts missing in {DIST}")
    latest = json.loads(latest_path.read_text(encoding="ascii"))
    if latest.get("version") != version or latest.get("build") != build:
        raise SystemExit(f"latest.json version/build mismatch: {latest.get('version')} ({latest.get('build')})")
    if latest.get("setupSha256", "").lower() != sha256(setup).lower():
        raise SystemExit("latest.json setupSha256 does not match GhostFrameSetup.exe - do not publish")
    if latest.get("setupSize") != setup.stat().st_size:
        raise SystemExit("latest.json setupSize does not match GhostFrameSetup.exe - do not publish")
    print("\n$ dist/GhostFrameSetup.exe --verify-payload", flush=True)
    completed = subprocess.run([str(setup), "--verify-payload"], cwd=ROOT, timeout=300)
    if completed.returncode != 0:
        raise SystemExit(f"setup payload verification failed ({completed.returncode})")
    print("verify: latest.json hash/size OK, setup payload OK")
    return latest


def print_ready(version: str, notes: str) -> None:
    zip_name = f"GhostFrame-{version}-win64-portable.zip"
    files = ["GhostFrameSetup.exe", "latest.json", zip_name, "SHA256SUMS.txt"]
    print("\n================ READY TO PUBLISH ================")
    print(f"Version : {version}")
    print(f"Tag     : v{version}")
    print("Upload these files from dist/ to the GitHub release:")
    for name in files:
        path = DIST / name
        size = f" ({path.stat().st_size} bytes)" if path.is_file() else "  <-- MISSING"
        print(f"  - {name}{size}")
    print("Steps: see RELEASING.md (tag v%s, title 'GhostFrame %s', mark as latest)" % (version, version))
    if notes:
        print(f"Notes   : {notes}")


def publish(version: str, notes: str) -> None:
    gh = shutil.which("gh")
    if not gh:
        raise SystemExit(
            "gh (GitHub CLI) not found. Install it once (winget install GitHub.cli), "
            "run 'gh auth login', then re-run with --publish - or upload manually per RELEASING.md."
        )
    zip_name = f"GhostFrame-{version}-win64-portable.zip"
    assets = [str(DIST / name) for name in ("GhostFrameSetup.exe", "latest.json", zip_name, "SHA256SUMS.txt")]
    command = [
        gh, "release", "create", f"v{version}", *assets,
        "--title", f"GhostFrame {version}",
        "--notes", notes or f"GhostFrame {version}",
        "--latest",
    ]
    run(command)
    print(f"published: https://github.com/aamir-dev7/GhostFrame/releases/tag/v{version}")


def main(argv: list[str] | None = None) -> int:
    import argparse

    parser = argparse.ArgumentParser(description="Bump, build, package and verify a GhostFrame release.")
    parser.add_argument("version", nargs="?", help="version to release, e.g. 0.1.3 (default: bump patch)")
    parser.add_argument("--notes", default="", help="release notes (stored in latest.json and the GitHub release)")
    parser.add_argument("--skip-build", action="store_true", help="reuse existing build/bin outputs")
    parser.add_argument("--no-bump", action="store_true", help="package the version currently in build_version.h")
    parser.add_argument("--publish", action="store_true", help="also create the GitHub release via gh")
    args = parser.parse_args(argv)
    if args.version and args.no_bump:
        parser.error("give either a version or --no-bump, not both")

    current_version, current_build = read_version()
    if args.no_bump:
        version, build = current_version, current_build
        print(f"keeping version {version} (build {build})")
    else:
        if args.version:
            parse_version(args.version)
            version = args.version
        else:
            major, minor, patch = parse_version(current_version)
            version = f"{major}.{minor}.{patch + 1}"
        build = current_build + 1
        bump_header(version, build)

    if not args.skip_build:
        run([sys.executable, str(ROOT / "build.py")])

    env = dict(os.environ)
    if args.notes:
        env["GF_RELEASE_NOTES"] = args.notes
    run([sys.executable, str(ROOT / "tools" / "package_release.py")], env=env)

    verify(version, build)
    # The header must still describe exactly what was packaged.
    if read_version() != (version, build):
        raise SystemExit("build_version.h changed during packaging - re-run the release")
    print_ready(version, args.notes)

    if args.publish:
        publish(version, args.notes)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
