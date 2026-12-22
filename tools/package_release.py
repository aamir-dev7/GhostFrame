#!/usr/bin/env python3
"""Assemble the GhostFrame release: setup executable, portable ZIP, checksums."""

from __future__ import annotations

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "build" / "bin"
BUILD = ROOT / "build"
DIST = ROOT / "dist"

if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools import installer_payload  # noqa: E402


def read_version() -> tuple[str, int]:
    text = (ROOT / "common" / "build_version.h").read_text(encoding="ascii")
    version = re.search(r'#define CAPTURE_VERSION "([^"]+)"', text)
    build = re.search(r"#define BUILD_NUMBER (\d+)", text)
    if not version or not build:
        raise SystemExit("common/build_version.h does not define CAPTURE_VERSION and BUILD_NUMBER")
    return version.group(1), int(build.group(1))


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def require(path: Path) -> Path:
    if not path.is_file():
        raise SystemExit(f"release file is missing: {path}")
    return path


def require_dir(path: Path) -> Path:
    if not path.is_dir():
        raise SystemExit(f"release directory is missing: {path}")
    return path


def generate_import_library(def_path: Path, output: Path) -> None:
    candidates = [shutil.which("llvm-dlltool.exe"), shutil.which("llvm-dlltool")]
    candidates.extend(str(path) for path in (ROOT / "build").rglob("llvm-dlltool.exe"))
    if os.environ.get("GF_LLVM_DLLTOOL"):
        candidates.insert(0, os.environ["GF_LLVM_DLLTOOL"])
    tool = next((candidate for candidate in candidates if candidate and Path(candidate).is_file()), None)
    if not tool:
        raise SystemExit("llvm-dlltool.exe was not found; set GF_LLVM_DLLTOOL")
    output.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([tool, "-m", "i386:x86-64", "-d", str(def_path), "-l", str(output)], check=True)


def stage_runtime(stage: Path, portable: bool) -> list[tuple[str, bytes]]:
    """Copy the complete runtime, docs and SDK; return payload-ready files."""
    names = (
        "GhostFrame.exe",
        "ghostframe_core.dll",
        "ghostframe_media.dll",
        "ghostframe_hook_x64.dll",
        "ghostframe_elevation_service.exe",
        "VK_LAYER_GhostFrame_gate.dll",
        "VK_LAYER_GhostFrame_overlay.dll",
    )
    if not portable:
        names += ("GhostFrame_uninstall.exe",)
    for name in names:
        shutil.copy2(require(BIN / name), stage / name)

    config = require(ROOT / "ghostframe" / "config.ini.template").read_text(encoding="utf-8")
    (stage / "config.ini").write_text(config, encoding="utf-8", newline="\r\n")

    for name in ("README.md", "LICENSE", "NOTICE"):
        shutil.copy2(require(ROOT / name), stage / name)

    # App-local VC++ runtime (the app is built with the dynamic CRT) and the
    # WebView2 evergreen bootstrapper, so an installed or portable copy runs on
    # a PC that never installed either one.
    for pattern in ("vcruntime140*.dll", "msvcp140*.dll", "concrt140.dll", "MicrosoftEdgeWebview2Setup.exe"):
        for extra in sorted(BIN.glob(pattern)):
            shutil.copy2(extra, stage / extra.name)

    sdk = stage / "sdk"
    sdk.mkdir()
    shutil.copy2(require(ROOT / "sdk" / "README.md"), sdk / "README.md")
    shutil.copytree(require_dir(ROOT / "sdk" / "cmake"), sdk / "lib" / "cmake" / "ghostframe")
    shutil.copytree(require_dir(ROOT / "include" / "ghostframe"), sdk / "include" / "ghostframe")
    shutil.copy2(require(BUILD / "lib" / "ghostframe_core.lib"), sdk / "lib" / "ghostframe_core.lib")
    shutil.copy2(require(ROOT / "runtime" / "api" / "ghostframe_core.def"), sdk / "lib" / "ghostframe_core.def")
    generate_import_library(sdk / "lib" / "ghostframe_core.def", sdk / "lib" / "libghostframe_core.dll.a")
    (sdk / "lib" / "cmake" / "ghostframe" / "GhostFrameConfigVersion.cmake").write_text(
        "set(PACKAGE_VERSION \"2.0.0\")\n"
        "if(PACKAGE_VERSION VERSION_LESS PACKAGE_FIND_VERSION)\n"
        "set(PACKAGE_VERSION_COMPATIBLE FALSE)\n"
        "else()\n"
        "set(PACKAGE_VERSION_COMPATIBLE TRUE)\n"
        "if(PACKAGE_FIND_VERSION STREQUAL PACKAGE_VERSION)\n"
        "set(PACKAGE_VERSION_EXACT TRUE)\n"
        "endif()\n"
        "endif()\n",
        encoding="ascii",
    )

    files: list[tuple[str, bytes]] = []
    for path in sorted(stage.rglob("*")):
        if path.is_file():
            files.append((path.relative_to(stage).as_posix(), path.read_bytes()))
    return files


def make_setup(stage: Path, output: Path) -> None:
    stub = require(BIN / "ghostframe_setup_stub.exe").read_bytes()
    files = [(path.relative_to(stage).as_posix(), path.read_bytes()) for path in sorted(stage.rglob("*")) if path.is_file()]
    data = installer_payload.assemble(stub, files)
    installer_payload.verify(data, files)
    temporary = output.with_suffix(".exe.tmp")
    temporary.write_bytes(data)
    os.replace(temporary, output)


def make_zip(stage: Path, output: Path, version: str) -> None:
    temporary = output.with_suffix(".zip.tmp")
    top = f"GhostFrame-{version}-win64"
    with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(stage.rglob("*")):
            if path.is_file():
                archive.write(path, f"{top}/{path.relative_to(stage).as_posix()}")
    os.replace(temporary, output)


def prune_old_dist(keep: set[str]) -> list[Path]:
    removed: list[Path] = []
    if not DIST.is_dir():
        return removed
    for path in DIST.iterdir():
        if not path.is_file() or path.name in keep:
            continue
        if path.suffix.lower() in (".exe", ".zip") or path.name.startswith("SHA256SUM"):
            path.unlink()
            removed.append(path)
    return removed


def main() -> int:
    version, build_number = read_version()
    DIST.mkdir(exist_ok=True)
    setup_name = "GhostFrameSetup.exe"
    zip_name = f"GhostFrame-{version}-win64-portable.zip"
    sums_name = "SHA256SUMS.txt"

    with tempfile.TemporaryDirectory(prefix="ghostframe-package-", dir=BUILD) as temporary:
        install_root = Path(temporary) / "install"
        portable_root = Path(temporary) / "portable"
        install_root.mkdir()
        portable_root.mkdir()
        stage_runtime(install_root, portable=False)
        stage_runtime(portable_root, portable=True)

        setup_path = DIST / setup_name
        zip_path = DIST / zip_name
        make_setup(install_root, setup_path)
        make_zip(portable_root, zip_path, version)

    setup_path = DIST / setup_name
    zip_path = DIST / zip_name
    setup_sha = sha256(setup_path)
    zip_sha = sha256(zip_path)
    sums = DIST / sums_name
    sums.write_text(
        f"{setup_sha}  {setup_name}\n"
        f"{zip_sha}  {zip_name}\n",
        encoding="ascii",
    )
    # Autoupdate manifest, consumed by the in-app updater
    # (common/update/update_policy.h). The field names are a contract between
    # this script and already-installed apps: never rename them, and never
    # hand-edit the generated file (the hash must match the exact setup bytes).
    # The setup URL is pinned to this release's tag so the bytes downloaded
    # are the bytes the hash describes, even if a newer release appears later.
    latest = {
        "version": version,
        "build": build_number,
        "setupUrl": f"https://github.com/aamir-dev7/GhostFrame/releases/download/v{version}/{setup_name}",
        "setupSha256": setup_sha.lower(),
        "setupSize": setup_path.stat().st_size,
        "portableZip": zip_name,
        "portableSha256": zip_sha.lower(),
        "portableSize": zip_path.stat().st_size,
        "mandatory": False,
        "channel": os.environ.get("GF_RELEASE_CHANNEL", "stable"),
        "notes": os.environ.get("GF_RELEASE_NOTES", ""),
    }
    latest_path = DIST / "latest.json"
    latest_path.write_text(json.dumps(latest, indent=2) + "\n", encoding="ascii")
    removed = prune_old_dist({setup_name, zip_name, sums_name, "latest.json"})
    for path in removed:
        print(f"removed stale release file: {path.name}")
    print(f"GhostFrame {version} (build {build_number})")
    print(f"setup:    {setup_path} ({setup_path.stat().st_size} bytes)")
    print(f"portable: {zip_path} ({zip_path.stat().st_size} bytes)")
    print(f"checksums: {sums}")
    print(f"latest:   {latest_path} (autoupdate manifest - upload with the setup)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
