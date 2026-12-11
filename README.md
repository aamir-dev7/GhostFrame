<div align="center">

<img src="assets/branding/gf_readme_banner.png" alt="GhostFrame — Zero-Overhead GPU Capture Engine" width="100%" />

<br/><br/>

[![License: GPL v3+](https://img.shields.io/badge/License-GPL--3.0--or--later-ff2638?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-1e2433?style=for-the-badge&logo=windows)](https://github.com/aamir-dev7/GhostFrame)
[![Language](https://img.shields.io/badge/C%2B%2B-20%20%7C%20DirectX%20%7C%20Vulkan-1e2433?style=for-the-badge)](CMakeLists.txt)
[![Hardware](https://img.shields.io/badge/GPU-NVENC%20%C2%B7%20AMF%20%C2%B7%20QuickSync-1e2433?style=for-the-badge)](#hardware--cross-pc-compatibility)

**Native C++20 GPU capture and recording engine for Windows — built for high-FPS gameplay fidelity, near-zero frame-time impact, lossless multi-track audio, and a hardware-excluded `Alt+Z` side drawer that is created hidden at startup.**

[Interface](#interface--installer) · [Installation](#plug-and-play-installation) · [Architecture](#architecture-highlights) · [Comparison](#technical-comparison) · [Shortcuts](#default-hotkeys) · [Build Guide](#building-from-source) · [License](#license--attribution)

</div>

---

## Interface & Installer

<div align="center">
  <img src="assets/branding/gf_ui_showcase.png" alt="GhostFrame Alt+Z Side Drawer and VS Code-Style Installer Preview" width="100%" />
  <br />
  <sub><b>Left:</b> Live <code>Alt+Z</code> Obsidian Glass Drawer (Game / Desktop capture modes, Original preset, Recent Recordings). <b>Right:</b> Native Win32/Direct2D dark setup wizard (<code>GhostFrameSetup.exe</code>) with preflight checks.</sub>
</div>

<details>
<summary>View standalone Alt+Z Overlay close-up &amp; Release verification notes</summary>

<div align="center">
  <img src="assets/branding/gf_overlay_ui.png" alt="GhostFrame Alt+Z Overlay Close-Up" width="340" />
</div>

- **Hardware-Excluded Capture (`WDA_EXCLUDEFROMCAPTURE`)**: The `Alt+Z` drawer, status pills, and degradation alerts remain invisible to game and desktop recordings.
- **PE Security Mitigations**: Built with `/DYNAMICBASE` (ASLR), `/HIGHENTROPYVA`, and `/NXCOMPAT` across the main binary, hook DLLs, elevation service, uninstaller, and setup stub.
- **SmartScreen Notice (Open-Source Unsigned Binary)**: Community builds downloaded from GitHub Releases are not yet Authenticode-signed. Windows SmartScreen may show *"Windows protected your PC"* on first launch until community reputation builds; click **More info → Run anyway** after verifying the SHA-256 checksum on the Releases page.

</details>

---

## Architecture Highlights

- **Same-Device Retained-YUV Pipeline** — Keeps captured textures resident on the encoding GPU in packed NV12/P010 (`wgc_retained_yuv=true`, `wgc_retained_packed_p010=true`) to minimize VRAM bandwidth and eliminate costly CPU readbacks.
- **Native Multi-API Game Hooking + WGC / DXGI Fallback** — Direct GPU swapchain capture for Direct3D 11, Direct3D 12, Vulkan (`VK_LAYER_GhostFrame_overlay`), OpenGL, and legacy D3D, paired seamlessly with Windows Graphics Capture (`WGC`) and DXGI Desktop Duplication when anti-cheat or borderless windows require non-injected capture.
- **Process-Isolated Resilience & Crash-Safe Muxing** — Helper capture, injection, and media encoding processes run isolated from the UI host and write 1-second Matroska (`.mkv`) clusters, preserving recordings even during game crashes or sudden power loss.
- **Hardware-Excluded `Alt+Z` Overlay & Status HUD** — Sleek WebView2 side drawer and anti-aliased floating status pills protected with `WDA_EXCLUDEFROMCAPTURE`, ensuring GhostFrame controls and notifications never appear inside your final video or screenshots.
- **Sample-Accurate Lossless Audio + RAM Instant Replay** — Captures system output, microphone, and isolated per-app audio in 24-bit `FLAC` (plus `AAC` / `ALAC` / `Opus` / `PCM`) alongside a zero-disk-wear memory ring buffer (`Alt+F10`) that only touches storage when saved.
- **Universal Vendor Auto-Probing** — Automatically probes **NVIDIA NVENC**, **AMD AMF**, **Intel Quick Sync**, and **Windows Media Foundation** software fallback across single-GPU, Optimus/hybrid laptops, and low-end systems.

---

## Technical Comparison

| Capability | **GhostFrame** | OBS Studio | NVIDIA App / ShadowPlay | Bandicam | Xbox Game Bar |
|---|:---:|:---:|:---:|:---:|:---:|
| **GPU Vendors** (NVIDIA / AMD / Intel / Hybrid) | **All** (NVENC, AMF, QSV, MF) | All | NVIDIA only | All | All |
| **Native Vulkan / DX12 Swapchain + WGC** | **Yes** (Implicit Layer + WGC) | Yes | Driver-level | Partial | UWP / WGC only |
| **Default Lossless Audio (`FLAC` 24-bit)** | **Yes (Default)** | Optional PCM (AAC default) | AAC only | MP3 / AAC / WAV | AAC only |
| **Overlay Excluded from Video (`WDA`)** | **Always** (Drawer + Status HUD) | N/A | Partial | N/A | Yes |
| **In-Game Side Drawer Hotkey** | **`Alt+Z`** (Instant WebView2) | None built-in | `Alt+Z` | None | `Win+G` |
| **Crash-Safe 1s MKV Cluster Recovery** | **Yes (Default)** | Remux / Fragmented opt-in | No | Limited | No |
| **Zero-Disk RAM Instant Replay** | **Yes** (`Alt+F10`, 512 MB cap) | Replay Buffer (opt-in) | Temp disk cache writes | No | Temp capture |
| **Process-Isolated Media Worker** | **Yes** (crash-isolated) | Single-process | Driver service | Single-process | System host |
| **Plug-and-Play Autostart + Service** | **Native Installer** (elevated service) | Manual / Portable | Heavy telemetry suite | Service | OS built-in |
| **HDR 10-bit PQ + Simultaneous SDR Tonemap** | **Yes** (Video + Dual AVIF/PNG) | Complex config | Basic HDR | Limited | Basic SDR/HDR |
| **High-FPS `Original` Bitrate Scaling** | **Auto-scaled up to 240+ FPS** | Manual bitrate | Capped presets | Manual | Fixed low cap |
| **Per-Game Auto Profile & Active Switch** | **Yes** (Live process detection) | Manual scenes | Game-only | Window/Game toggle | Active window only |
| **Account / Login / Telemetry Requirement** | **None (100% Offline)** | None | Optional / Telemetry | Watermark on free | Microsoft Account |
| **License & Source Model** | **GPL-3.0-or-later Open Source** | GPL-2.0 Open Source | Proprietary | Commercial Paid | Proprietary |

---

## Plug-and-Play Installation

1. Download the latest **`GhostFrameSetup.exe`** from [Releases](https://github.com/aamir-dev7/GhostFrame/releases).
2. Run setup — it installs into `C:\Program Files\GhostFrame` with locked hook DLL permissions, registers the **GhostFrame Elevation Service** for helper isolation and elevated capture support, and requires **minimized logon autostart**. GhostFrame starts in the tray without opening the overlay; the `Alt+Z` drawer window and its WebView2 document are created hidden during controller startup, so the first open only resumes and positions an existing surface instead of paying cold WebView creation cost.
3. Prefer manual execution? The portable ZIP runs directly from any writable folder. Non-admin runs fall back to WGC desktop capture and do not install the elevation service.

---

## Default Hotkeys

| Action | Default Shortcut | Notes |
|---|:---:|---|
| **Toggle GhostFrame Overlay** | `Alt + Z` | Opens side drawer over desktop or borderless/fullscreen games |
| **Start / Stop Recording** | `F9` | Customizable in Overlay → Settings |
| **Pause / Resume Recording** | `Ctrl + P` | Clean single-file pause/resume |
| **Save Instant Replay** | `Alt + F10` | Saves trailing RAM buffer immediately |
| **Full Screenshot** | `Ctrl + 0` | HDR saves dual native PQ AVIF + tonemapped PNG |
| **Region Screenshot** | `Ctrl + Shift + S` | Or hold Screenshot tile for 1 second |

---

## Hardware & Cross-PC Compatibility

- **NVIDIA (GTX 10 / RTX 20 / 30 / 40 / 50)**: Native **AV1 / HEVC / H.264 NVENC**. The `Original` preset is quality-first at every refresh rate: `p6`, multipass `qres`, spatial AQ, and temporal AQ stay enabled. There is no hidden high-refresh downgrade.
- **AMD Radeon (RX 5000 / 6000 / 7000+)**: Native **AV1 / HEVC / H.264 AMF** with automatic 10-bit rate-control safety coercion (`vbr_peak`).
- **Intel Arc & Iris Xe / UHD**: Native **Quick Sync (`_qsv`)** via oneVPL direct D3D11 surface mapping with thermal/power headroom presets.
- **Optimus / Hybrid Laptops & Low-End Systems**: Automatic cross-adapter WGC handoff when display and render GPUs differ, plus **Software H.264 Media Foundation** fallback if no hardware encoder exists.
- **Requirements**: Windows 10 (2004+ recommended for `WDA_EXCLUDEFROMCAPTURE`) or Windows 11 (x64), Edge WebView2 Runtime, and the VC++ 2015–2022 Redistributable. Setup checks for both at install time.

---

### Known Limitations

- CPU temperature, package power, and per-core clock sensors require a kernel driver that GhostFrame does not ship. The sensors helper reports GPU telemetry through NVML and reports unavailable CPU sensors explicitly instead of inventing values.
- Hardware capture is vendor-specific: NVENC on NVIDIA, AMF on AMD, and Quick Sync on Intel. The Microsoft Media Foundation H.264 encoder remains the software fallback.
- `Original` mode follows the display refresh rate and is the heaviest quality profile. Sustained 4K high-refresh recording still depends on the GPU and the selected codec; verify your own workload before relying on a fixed duration.
- The application is not Authenticode-signed. Verify the SHA-256 published with each release before running it.

---

## Building from Source

```powershell
# 1. Clone repository
git clone https://github.com/aamir-dev7/GhostFrame.git
cd GhostFrame

# 2. Ensure CMake, Ninja, VS 2022 Clang-MSVC, and vcpkg (x64-windows-static-md) are installed
python build.py
```

All compiled executables (`GhostFrame.exe`, `ghostframe_core.dll`, `ghostframe_media.dll`, `ghostframe_hook_x64.dll`, Vulkan layers, `ghostframe_elevation_service.exe`, and installer binaries) are output to `build/bin/`.

---

## Repository Structure

```text
GhostFrame/
├── assets/branding/       # Official Skull+GF marks, README banner, and social preview
├── common/                # Shared config, lock-free logging, IPC, display & security policy
├── elevationservice/      # Windows elevation service for sensors & timing traces
├── frontend/              # Tray shell & WebView2 Alt+Z drawer UI
├── ghostframe/            # Host runtime, DXGI/WGC capture, hook injection & shortcuts
├── hook/                  # DirectX / OpenGL / Vulkan implicit layer capture & overlay hooks
├── installer/             # Native dark VS Code-style setup & uninstaller wizard
├── mediaengine/           # FFmpeg muxer, NVENC/AMF/QSV/MF encoder selector & WASAPI audio
├── runtime/               # C API controller, game detection & floating status HUD
└── tools/                 # Shader compilers, installer LZMS packer & build automation
```

---

## License & Attribution

GhostFrame is free, open-source software licensed under the **[GNU General Public License v3.0 or later](LICENSE)** (`GPL-3.0-or-later`) with **Section 7(b) Additional Attribution Terms** (see [`NOTICE`](NOTICE)).

- Anyone redistributing binaries, modified versions, or derivative applications **must keep their source code open under `GPL-3.0-or-later`**.
- All forks and derivative releases **must retain original copyright and attribution to GhostFrame & [Aamir Khan (@aamir-dev7)](https://github.com/aamir-dev7)**.

<div align="center">
<sub>Built by <a href="https://github.com/aamir-dev7">Aamir Khan (@aamir-dev7)</a> · Protected under GNU GPL-3.0-or-later</sub>
</div>
