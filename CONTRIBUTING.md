# Contributing to GhostFrame

Thank you for helping improve **GhostFrame**!

## Licensing Agreement (Inbound = Outbound)

GhostFrame is licensed under **GNU GPL-3.0-or-later** with **Section 7(b)** attribution preservation terms (see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)).

By submitting a pull request or patch, you agree that your contribution is licensed under **GNU GPL-3.0-or-later** and preserves upstream attribution notices in [`NOTICE`](NOTICE).

## Development Setup (Windows x64)

### Prerequisites
- Windows 10 (2004+) or Windows 11 (x64)
- Visual Studio 2022 with Desktop C++ + bundled Clang/LLVM (`clang++`) & Ninja
- CMake 3.24+
- `vcpkg` (`x64-windows-static-md` triplet installed at `C:/vcpkg/installed/x64-windows-static-md`)
- Python 3.10+ (for shader compilation, build helpers, and installer payload packing)

### Build
```powershell
python build.py
```

Outputs are placed in `build/bin/`.

## Coding Guidelines
- Keep capture-path, encoder-thread, and UI-thread mutex hold times near zero — never block hot audio/video loops on disk flushes or synchronous IPC.
- Guard optional Windows features cleanly so standard Windows 10 and multi-GPU / iGPU+dGPU configurations degrade gracefully rather than failing at startup.
- Keep `config.ini.template` comments accurate whenever adding or tuning configuration keys.
