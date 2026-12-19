#!/usr/bin/env python3
"""GhostFrame modern CMake + Ninja + Clang-MSVC build runner."""
import argparse
import ctypes
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
BUILD_DIR = os.path.join(ROOT, "build")
GEN_INCLUDE = os.path.join(BUILD_DIR, "generated", "include")
def find_vcvars() -> str:
    override = os.environ.get("GF_VCVARS")
    if override and os.path.isfile(override):
        return override
    vswhere = os.path.join(
        os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
        "Microsoft Visual Studio", "Installer", "vswhere.exe",
    )
    if os.path.isfile(vswhere):
        try:
            root = subprocess.check_output(
                [vswhere, "-latest", "-products", "*", "-property", "installationPath"],
                text=True, encoding="utf-8", errors="ignore",
            ).strip()
        except subprocess.CalledProcessError:
            root = ""
        if root:
            candidate = os.path.join(root, "VC", "Auxiliary", "Build", "vcvars64.bat")
            if os.path.isfile(candidate):
                return candidate
    candidates = []
    for base in (os.environ.get("ProgramFiles", r"C:\Program Files"),
                 os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")):
        for pattern in ("Microsoft Visual Studio/*/*/VC/Auxiliary/Build/vcvars64.bat",
                        "Microsoft Visual Studio/*/VC/Auxiliary/Build/vcvars64.bat"):
            candidates.extend(glob.glob(os.path.join(base, *pattern.split("/"))))
    if not candidates:
        raise RuntimeError(
            "Could not find vcvars64.bat. Install the MSVC build tools or set GF_VCVARS to its path."
        )
    return max(candidates, key=os.path.getmtime)


VCVARS = find_vcvars()


def find_clang_tools() -> tuple[str, str]:
    """Prefer the Clang bundled with Visual Studio.

    The MSVC STL shipped with current Visual Studio releases rejects older
    standalone Clang builds outright, so resolving ``clang`` from PATH can
    silently select an incompatible toolchain.  The LLVM component installed
    next to vcvars is matched to that STL and is the supported compiler here.
    """
    override_cc = os.environ.get("GF_CLANG")
    override_cxx = os.environ.get("GF_CLANGXX")
    if override_cc and override_cxx and os.path.isfile(override_cc) and os.path.isfile(override_cxx):
        return override_cc, override_cxx

    install_root = os.path.abspath(os.path.join(os.path.dirname(VCVARS), "..", "..", ".."))
    llvm_bin = os.path.join(install_root, "VC", "Tools", "Llvm", "x64", "bin")
    cc = os.path.join(llvm_bin, "clang.exe")
    cxx = os.path.join(llvm_bin, "clang++.exe")
    if os.path.isfile(cc) and os.path.isfile(cxx):
        return cc, cxx

    import shutil

    cc = shutil.which("clang")
    cxx = shutil.which("clang++")
    if not cc or not cxx:
        raise RuntimeError(
            "Could not find Clang. Install the Visual Studio C++ Clang tools "
            "or set GF_CLANG/GF_CLANGXX to the compiler paths."
        )
    return cc, cxx


def load_vcvars_env() -> dict[str, str]:
    out = subprocess.check_output(
        f'call "{VCVARS}" >nul && set',
        shell=True,
        text=True,
        encoding="utf-8",
        errors="ignore",
    )
    env = os.environ.copy()
    for line in out.splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            env[k] = v
    return env


def read_raw_shader(path: str, symbol: str) -> str:
    text = open(os.path.join(ROOT, path), "r", encoding="utf-8").read()
    m = re.findall(r"\b" + re.escape(symbol) + r'\b(?:\[\])?\s*=\s*R"\((.*?)\)";', text, re.S)
    if len(m) != 1:
        raise RuntimeError(f"Shader {symbol} missing in {path}")
    return m[0]


def fnv1a_key(src: bytes, entry: str, target: str, flags: int) -> int:
    v = 0xCBF29CE484222325
    for b in src + b"\0" + entry.encode() + b"\0" + target.encode() + b"\0" + flags.to_bytes(4, "little"):
        v = ((v ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return v


def compile_hlsl_system(src: bytes, entry: str, target: str, flags: int) -> bytes:
    d3d = ctypes.WinDLL(os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32", "d3dcompiler_47.dll"))
    d3d.D3DCompile.restype = ctypes.c_long
    d3d.D3DCompile.argtypes = [
        ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p,
        ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint,
        ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_void_p),
    ]
    blob = ctypes.c_void_p()
    err = ctypes.c_void_p()
    hr = d3d.D3DCompile(src, len(src), None, None, None, entry.encode(), target.encode(), flags, 0, ctypes.byref(blob), ctypes.byref(err))
    def vcall(p, idx, restype):
        vt = ctypes.cast(ctypes.cast(p, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
        return ctypes.WINFUNCTYPE(restype, ctypes.c_void_p)(vt[idx])(p)
    if err.value:
        vcall(err, 2, ctypes.c_ulong)
    if hr != 0 or not blob.value:
        raise RuntimeError(f"D3DCompile failed for {entry}/{target}: 0x{hr & 0xFFFFFFFF:08x}")
    data = ctypes.string_at(vcall(blob, 3, ctypes.c_void_p), vcall(blob, 4, ctypes.c_size_t))
    vcall(blob, 2, ctypes.c_ulong)
    return data


def generate_precompiled_shaders() -> None:
    os.makedirs(GEN_INCLUDE, exist_ok=True)
    header = os.path.join(GEN_INCLUDE, "ce_precompiled_shaders.h")
    sources = {
        "conversion": ("mediaengine/video/video_color_conversion_shader.h", "kRgbColorConversionShaderSource"),
        "packed": ("mediaengine/video/packed_p010_shader.h", "kPackedP010ShaderSource"),
        "patch": ("mediaengine/video/yuv_overlay_patch_shader.h", "kYuvOverlayPatchShaderSource"),
        "patch_packed_define": ("mediaengine/video/yuv_overlay_patch_shader.h", "kYuvOverlayPatchPackedDefine"),
        "cursor": ("mediaengine/video/cursor_renderer.cpp", "CURSOR_SHADER_SOURCE"),
        "scaler": ("mediaengine/video/frame_scaler_shader.h", "kFrameScalerShaderSource"),
    }
    texts = {k: read_raw_shader(p, s) for k, (p, s) in sources.items()}
    reqs = [
        (["conversion"], [("VS_Main", "vs_4_0"), ("PS_Main", "ps_4_0"), ("PS_P010Y", "ps_4_0"), ("PS_P010UV", "ps_4_0"), ("PS_YuvY", "ps_4_0"), ("PS_YuvUV", "ps_4_0")], 0),
        (["conversion", "packed"], [("VS_Main", "vs_4_0"), ("PS_Main", "ps_4_0"), ("PS_P010Y", "ps_4_0"), ("PS_P010UV", "ps_4_0"), ("PS_YuvY", "ps_4_0"), ("PS_YuvUV", "ps_4_0"), ("PS_PackSdrP010", "ps_4_0"), ("PS_PackHdrP010", "ps_4_0")], 0),
        (["conversion", "packed"], [("VS_Main", "vs_4_0"), ("PS_UnpackP010Y", "ps_4_0"), ("PS_UnpackP010UV", "ps_4_0")], 0),
        (["conversion", "packed", "patch"], [("VS_Main", "vs_5_0"), ("PS_PatchLuma", "ps_5_0"), ("PS_PatchChroma", "ps_5_0")], 0),
        (["patch_packed_define", "conversion", "packed", "patch"], [("PS_PatchLuma", "ps_5_0"), ("PS_PatchChroma", "ps_5_0")], 0),
        (["scaler"], [("VS_Main", "vs_4_0"), ("PS_ScaleH", "ps_4_0"), ("PS_ScaleV", "ps_4_0")], 0),
        (["cursor"], [("VS_Main", "vs_4_0"), ("PS_Main", "ps_4_0")], 0),
    ]
    seen, compiled = set(), []
    for parts, entries, flags in reqs:
        src = "".join(texts[p] for p in parts).encode("utf-8")
        for e, t in entries:
            key = fnv1a_key(src, e, t, flags)
            if key not in seen:
                seen.add(key)
                compiled.append((key, len(src), e, t, flags, compile_hlsl_system(src, e, t, flags)))
    out = ["#pragma once\n#include <cstddef>\n#include <cstdint>\n\nnamespace ce::precompiled_shaders::generated {\n\n",
           "struct Entry { uint64_t key; size_t sourceLength; const char* entry; const char* target; uint32_t flags; const uint8_t* data; size_t size; };\n\n"]
    for i, (_k, _l, _e, _t, _f, payload) in enumerate(compiled):
        out.append(f"inline constexpr uint8_t kShader{i}[] = {{\n")
        for off in range(0, len(payload), 16):
            out.append("    " + ", ".join(f"0x{b:02x}" for b in payload[off:off+16]) + ",\n")
        out.append("};\n")
    out.append(f"\ninline constexpr size_t kEntryCount = {len(compiled)};\ninline constexpr Entry kEntries[] = {{\n")
    for i, (k, l, e, t, f, _p) in enumerate(compiled):
        out.append(f'    {{0x{k:016x}ull, {l}u, "{e}", "{t}", {f}u, kShader{i}, sizeof(kShader{i})}},\n')
    out.append("};\n\n}  // namespace ce::precompiled_shaders::generated\n")
    content = "".join(out)
    if not os.path.exists(header) or open(header, "r", encoding="utf-8").read() != content:
        open(header, "w", encoding="utf-8", newline="").write(content)
        print(f"Generated {len(compiled)} precompiled HLSL shaders -> {header}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Configure and build GhostFrame with CMake/Ninja.")
    parser.add_argument(
        "build_type",
        nargs="?",
        default="Release",
        choices=("Debug", "Release", "RelWithDebInfo", "MinSizeRel"),
        help="CMake build configuration (default: Release)",
    )
    parser.add_argument(
        "--target",
        action="append",
        dest="targets",
        metavar="NAME",
        help="build only this CMake target; may be repeated (default: all targets)",
    )
    parser.add_argument(
        "-j", "--jobs",
        type=int,
        default=os.cpu_count() or 8,
        metavar="N",
        help="maximum parallel build jobs (default: CPU count)",
    )
    args = parser.parse_args(argv)
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")

    generate_precompiled_shaders()
    env = load_vcvars_env()
    cc, cxx = find_clang_tools()
    env["PATH"] = os.path.dirname(cxx) + os.pathsep + env.get("PATH", "")
    # Point CMake at the vcpkg tree used for this checkout. An explicit
    # GF_VCPKG_ROOT wins; otherwise the in-repo vcpkg (build/vcpkg) is used
    # when present, and CMakeLists' own default applies if neither exists.
    vcpkg_root = os.environ.get("GF_VCPKG_ROOT")
    if not vcpkg_root:
        local_vcpkg = os.path.join(ROOT, "build", "vcpkg", "installed", "x64-windows-static-md")
        if os.path.isdir(local_vcpkg):
            vcpkg_root = local_vcpkg
    vcpkg_args = [f"-DVCPKG_ROOT={vcpkg_root.replace(os.sep, '/')}"] if vcpkg_root else []
    # ccache (when installed) turns the expensive full rebuilds -- e.g. after
    # touching a widely-included header like common/config/config.h -- into
    # cache hits. First build populates the cache; later builds reuse it.
    # Disable with GF_NO_CCACHE=1.
    launcher_args = []
    if not os.environ.get("GF_NO_CCACHE"):
        ccache = shutil.which("ccache")
        if ccache:
            # Without sloppiness, ccache's direct mode gets ~0% hits here: the
            # build tree is recreated and header mtimes/ctimes shift, so every
            # cache key misses and ccache falls back to the slow preprocessed
            # mode. These three make direct hits stable on Windows.
            env.setdefault("CCACHE_SLOPPINESS", "file_stat_matches,include_file_ctime,include_file_mtime")
            launcher_args = [
                f"-DCMAKE_C_COMPILER_LAUNCHER={ccache}",
                f"-DCMAKE_CXX_COMPILER_LAUNCHER={ccache}",
            ]
            print(f"ccache enabled: {ccache} (GF_NO_CCACHE=1 disables)")
    cfg = subprocess.run(
        [
            "cmake",
            "-S", ROOT,
            "-B", BUILD_DIR,
            "-G", "Ninja",
            f"-DCMAKE_BUILD_TYPE={args.build_type}",
            f"-DCMAKE_C_COMPILER={cc}",
            f"-DCMAKE_CXX_COMPILER={cxx}",
            "-DCMAKE_RC_COMPILER=rc",
            *vcpkg_args,
            *launcher_args,
        ],
        cwd=ROOT,
        env=env,
    )
    if cfg.returncode != 0:
        return cfg.returncode
    build_cmd = ["cmake", "--build", BUILD_DIR, "--parallel", str(args.jobs)]
    if args.targets:
        build_cmd.extend(["--target", *args.targets])
    bld = subprocess.run(build_cmd, cwd=ROOT, env=env)
    return bld.returncode


if __name__ == "__main__":
    raise SystemExit(main())
