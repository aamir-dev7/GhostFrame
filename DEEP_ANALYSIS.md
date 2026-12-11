# GhostFrame — Deep Analysis (bugs, user-facing problems, best solutions)

Scope: full repo as of commit `58f07ac` plus the fixes applied in this pass.
Method: source audit of every subsystem (installer, elevation service, frontend/UI,
runtime, injection, hook DLL, Vulkan layer, media engine, sensors, build/packaging),
pattern scans (ANSI APIs, `catch(...)`, `INFINITE` waits, `TerminateProcess`, hard-coded
paths), artifact inspection (`dist/GhostFrameSetup.exe` payload listing, Authenticode
status, SHA256 check), git history review of the last 4 fix commits, and a real rebuild.

> Honesty note up front: **no fix in software has literally zero trade-offs.** Below,
> "best solution" means the lowest-risk option that removes the user problem without
> opening a worse one (security, stability, or maintainability). Where a trade-off was
> unavoidable, it is stated next to the recommendation.

## 1. Project shape (why the risk is concentrated where it is)

| Area | Files | ~Lines (C++) | Risk profile |
|---|---:|---:|---|
| `hook/` (injected into games) | 892 | 229k | **Highest.** A bug here crashes the *game*, not just the recorder. |
| `ghostframe/` (host roles, capture) | 217 | 46k | Media/inject helper processes |
| `mediaengine/` (encoders, muxer, audio) | 193 | 43k | Recording integrity |
| `common/` (config, IPC, logging, crash) | 230 | 36k | Cross-cutting |
| `runtime/` (C API, engine, hotkeys) | 96 | 13k | Lifecycle |
| `installer/`, `frontend/`, `elevationservice/` | 70 | 11k | First-run experience |

Total tracked source ≈ 378k lines. The injected hook is ~60% of the codebase — every
quality investment matters most there. Fresh-clone build currently requires:
`python build.py` (the CMake path), VS2022 bundled Clang, Ninja, and a pre-populated
`C:/vcpkg/installed/x64-windows-static-md` (no `vcpkg.json` pin — see P2-9).

What is already well done (keep it): transactional installer with rollback
(`installer/engine_install.cpp` staged `.cenew`/`.cebak` swap), elevation-service
client authentication (peer image + SID + elevation checks in
`elevationservice/service_security.cpp`), settings validation with diagnostics and
atomic commit, hotkey ownership model with a low-level-hook fallback
(`runtime/desktop/hotkey_input_hook.cpp`), crash-safe MKV finalization flags,
20-session log retention (`runtime/platform/diagnostics_session.cpp`), and
CFG/ASLR/NX linker flags in `CMakeLists.txt`.

---

## 2. P0 — must fix before wider release

### P0-1. Settings cannot be saved from a Program Files install (non-admin)
**Symptom:** User installs to `C:\Program Files\GhostFrame`, runs the app normally
(not as admin), changes any setting in the Alt+Z drawer or adds a manual game →
toast `config.ini could not be replaced (Windows error 5)`. Works on the dev
machine (writable folder) and when run as admin — which is how this survives QA.
**Root cause:** `SettingsStore::Transact`/`UpdateManualGame` write a sibling temp
file (`config.ini.tmp-<pid>`, `runtime/settings/settings_store.cpp` `TempPath()`)
then `MoveFileEx` it over `config.ini`. Setup grants Users *Modify on the file*
(`installer/engine_install.cpp`, `GrantUsersModify(path, false)`) but **not create
rights in the folder**. Creating the temp file is what fails.
**Best solution (applied):** keep the atomic temp+rename path; if it fails, fall
back to an in-place rewrite of `config.ini` (needs only the file rights setup
already granted), then read-back-verify (existing `PublishCommit` check).
**Deliberately not done:** granting Users write on the install folder — that would
let any standard user replace the hook/service DLLs and escalate to SYSTEM via the
service. Long-term clean fix: move per-user config to
`%LOCALAPPDATA%\GhostFrame\config.ini` with one-time migration (see roadmap).

### P0-2. Failed/degraded recordings were reported as clean saves
**Symptom:** Recording ends with dropped video frames, dropped audio, or a failed
finalization — the UI still says `Saved: <file>`.
**Root cause:** `FinalizationOutcome` (`runtime/core/engine.cpp`) ignored the
`kFlagVideoDegraded`/`kFlagAudioDegraded` flags on saved results, and
`HandleFinalized` (`frontend/ui/ghostframe_ui.cpp`) dropped the event message and
picked the "Saved:" branch whenever a path existed, success or not.
**Best solution (applied):** degraded saves now carry a composed message
("some video frames were dropped; some audio was dropped") with status still
`CE_OK` (a usable file must not trigger helper respawn/recovery), failed
finalizations show the real reason ("finalization failed" / "media helper ended
without a result"), and the frontend renders `Saved with issues: …` /
`<reason>: <file>` instead of a clean-save claim.

### P0-3. `--no-autostart` was silently ignored (forced in the last commit)
**Symptom:** Silent/unattended installs (`GhostFrameSetup.exe /S --no-autostart`)
still registered logon autostart. The CLI help still advertises `--no-autostart`.
**Root cause:** commit `58f07ac` made autostart "required" in three places
(wizard checkbox locked on, `GoNext` OR-ing the bit, `RunInstall` OR-ing the bit),
overriding the documented flag.
**Best solution (applied):** interactive wizard keeps the locked-on required
autostart (product decision: a resident recorder should start with Windows), but an
**explicit** opt-out (`--no-autostart` / `optionsOff`) is now honored in both the
wizard and `RunInstall`. Unattended deployments on shared machines can decline.

---

## 3. P1 — serious user-facing problems

### P1-1. CPU sensors can never work in the shipped build (dead bridge)
**Symptom:** CPU temperature, package power, core clocks stay blank forever —
even with the elevation service installed or running as admin, contrary to what
`config.ini.template` promised.
**Root cause:** `ghostframe/sensors/sensor_plugin.cpp` is a stub
(`LibreHardwareMonitorPlugin::Start()` always returns `false`,
`ParseBridgeMessage` always fails). The real bridge files the legacy build
references (`sensor_bridge_host.cpp`, `sensor_bridge_lhm.cpp`, `pawnio_setup*.cpp`,
`tools/build/build_lhm_plugin.py`) **do not exist in the repo**, and the release
packager (`tools/package_release.py`) ships no `plugins/LibreHardwareMonitor/*`
files at all — even though `tools/build/build_installer.py` *requires*
`plugins/LibreHardwareMonitor/PawnIO_setup.exe` in the payload. GPU temperature/
clocks via the native NVML path do work.
**Best solution:** pick one, deliberately:
(a) implement the bridge for real — you already have the trust scaffolding
(SHA-256 pinning in `ghostframe/elevation/elevation_runtime.cpp`
`ValidateSensorRuntime`, the service protocol in `elevationservice/`), so add the
CLR host or a native PawnIO client and ship the pinned files through
`package_release.py`; or (b) remove the dead backend/UI promises and keep native
NVML sensors only.
Applied now: template wording corrected so it no longer promises what the build
cannot do. Shipping a half-feature that looks broken is worse than either option.

### P1-2. No disk-space guard — recordings can fill the drive and die silently
**Symptom:** Long `Original`-preset recordings (4K high-refresh AV1/HEVC +
lossless FLAC is easily 50–150 GB/hour) run until the volume is full; the muxer
then fails mid-recording. There is no preflight check and no low-space warning
anywhere (`GetDiskFreeSpace*` exists only in the installer).
**Best solution:** (1) at record start, check free space on the output volume and
warn if below a sane floor (e.g. < 2 GB hard-stop, < 10 GB advisory toast);
(2) check periodically in the media loop and, on exhaustion, stop *gracefully* —
finalize what exists (MKV clusters are already crash-safe) and toast
"disk full — recording saved up to <time>"; (3) show projected size/hour next to
the preset so users see the cost before committing. Estimation from the chosen
bitrate is unreliable for VBR/original, so treat (1) as advisory and (2) as the
real protection.

### P1-3. Non-ANSI paths break startup and config (very common user class)
**Symptom:** Install/portable folder or user profile containing characters the
active code page cannot represent (Hindi, Chinese, Japanese, Cyrillic, emoji
folders, many Asian Windows installs) → startup fails with
`CE_E_PACKAGE` ("path cannot be expressed in the Windows code page"), or config
values silently degrade: paths become `?` with only a log warning
(`common/config/config_text_encoding.cpp`).
**Root cause:** 130 ANSI-API call sites (`CreateFileA`, `GetPrivateProfileStringA`,
…); the runtime deliberately refuses non-representable package paths
(`runtime/api/runtime_package.cpp` `EncodingExact()`).
**Best solution (phased):** 1) ship an UTF-8 active-code-page manifest
(`activeCodePage` = UTF-8) on the exe — makes `*A` APIs UTF-8 system-wide, one
manifest change, biggest win first; 2) migrate the config loader (the remaining
real bottleneck) to wide APIs — settings storage is already wide; 3) audit IPC
string fields for the rest. Until then the current explicit error is at least
honest — keep it, but localize the guidance ("move GhostFrame to `C:\GhostFrame`").

### P1-4. Game auto-detection regressions
**Symptom:** (a) The last fix commit removed the DWM-cloaked window check —
windows on other virtual desktops / suspended UWP apps are now detection
candidates, and a WGC attempt on a cloaked window records black. (b) A
hard-coded `freebuff.exe` exclusion (an unrelated app name) was added — and it
overrode even explicit user choices: manually adding that exe still wouldn't show
it. (c) Heuristic remains prone to false positives (fullscreen browser video,
WebGL/3D desktop apps look like games).
**Best solution:** Applied: heuristic exclusions (incl. the known-non-game list)
now only suppress *auto-detection*; manual list / profile / whitelist / selected
target always win. Still to decide: restore the cloaked check for
non-whitelisted candidates (hook capture of a cloaked process can be legitimate,
so apply it to the WGC path, not the inject path).

### P1-5. Injection can get users banned — and the UI never warns them
**Symptom:** Choosing Game Mode or adding a manual game injects a DLL (and
registers an implicit Vulkan layer entry) into competitive/anti-cheat titles
(EAC, BattlEye, Vanguard). The safety guidance exists only as `config.ini`
comments most users never open. A ban is the worst possible outcome for a
recorder.
**Good news:** injection is already allow-list driven (whitelist/profile/target
only, `runtime/inject/game_detection.cpp`, `ghostframe/injection/`), and
`dll_injection=never` + WGC/DXGI profiles exist.
**Best solution:** (1) one-time per-exe consent in the UI the first time a game
would be injected: plain language — "GhostFrame loads a DLL into this game.
Never use with multiplayer anti-cheat games; WGC capture records safely without
injection." (2) Ship a small built-in blocklist of known anti-cheat-heavy
executables that defaults to WGC with injection blocked (user-overridable).
(3) Never auto-escalate a WGC profile to inject on update.

### P1-6. The hook DLL is part of every injected game — stability blast radius
**Symptom:** Any fault in present/swapchain interception crashes the game itself.
`hook/` is 60% of the codebase, and indirection is deep (MinHook replacement,
IAT patching, `TerminateProcess`/`NtTerminateProcess` hooks for dump capture in
`hook/runtime/main_fatal_hooks.cpp` — powerful, but itself AV/anti-cheat-visible).
**Best solution:** (1) a documented kill-switch the hook checks before installing
anything (env `DISABLE_GHOSTFRAME_HOOK=1` + config flag — the Vulkan layer already
has the env pattern); (2) per-game safe profiles shipped as data, updated between
releases without a reinstall; (3) keep the current discipline (no work under
loader lock in `DllMain`, deferred hook thread) and add the smoke tests in P3-1 so
regressions are caught before users' games crash. The existing crash-dump gating
is a good foundation — don't weaken it.

### P1-7. Unsigned binaries → SmartScreen, AV false positives, support burden
**Verified:** `GhostFrameSetup.exe`, `GhostFrame.exe`, `ghostframe_hook_x64.dll`
are all `NotSigned`. Combined with injection + a low-level keyboard hook + a
SYSTEM service, this is exactly the profile reputation systems punish.
**Best solution:** Authenticode-sign all shipped binaries in
`tools/package_release.py` (OV at minimum, EV preferred; timestamped), verify
signatures post-sign in the existing PE-hardening step, keep publishing SHA256
(current `dist/SHA256SUMS.txt` does match the artifacts — verified). Until then,
the README's "More info → Run anyway" guidance is the honest interim answer.

---

## 4. P2 — quality problems users will hit

### P2-1. Missing WebView2 → invisible app (portable installs)
Without the WebView2 Runtime the overlay never renders; the only feedback is a
one-time modal (`frontend/ui/webview_host.cpp`). On de-bloated/LTSC Windows 10 the
app looks broken and Alt+Z does nothing. **Best:** surface it persistently —
readiness detail "WebView2 Runtime missing — install" + a tray action that opens
the Microsoft installer page; the Setup preflight already checks, so this is
mainly a portable-ZIP gap.

### P2-2. Hand-rolled JSON on both sides of the UI bridge
`JsonField` (`frontend/ui/ghostframe_ui.cpp`) searched raw substrings (first match
wins) and dropped `\uXXXX` escapes entirely — unicode game names/paths could
corrupt. State JSON hard-coded `encoder:"auto"` / `audioCodec:"flac"` regardless
of config, and `ApplySettingsEdits` silently rewrote codec edits to auto/FLAC.
**Applied:** `\uXXXX` decoding incl. surrogate pairs; state now reports the real
`Video.encoder`/`Audio.codec`; settings edits pass through and are rejected by
the existing validator with a diagnostic toast instead of silent rewriting.
Remaining (acceptable): a single-header JSON lib behind the frontend only would
be cleaner long-term, but the bridge is local and UI-controlled — the current
parser is now correct for its inputs.

### P2-3. Hotkey conflicts are invisible
Registration failures (e.g. Alt+Z owned by NVIDIA App, F9 taken) are log-only
(`runtime/desktop/hotkey_input_hook.cpp`); ownership is tracked but never shown.
User symptom: "hotkey stopped working." **Best:** include owned/total counts and
the conflicting combos in the readiness detail and as badges on the Settings
shortcut rows, with a suggested free alternative. The LL-hook fallback for
`RIDEV_NOHOTKEYS` apps is good design — keep it.

### P2-4. Region screenshot misaligns on mixed-DPI multi-monitor setups
The snip window is sized from `SM_*VIRTUALSCREEN` metrics, which are scaled to
the primary monitor's DPI; on a 150% secondary monitor the captured rectangle
does not match the dragged rectangle. **Best:** build the snip surface per-monitor
(`EnumDisplayMonitors` + `GetDpiForWindow` scale) and stitch in physical pixels,
or capture the monitor under the cursor.

### P2-5. "Fullscreen" overlay expectation vs exclusive fullscreen
The Alt+Z drawer is a normal topmost window — it cannot appear over a true
exclusive-fullscreen game (the display is owned by the game). README implies
fullscreen support; in practice it is borderless-windowed that works. **Best:**
document borderless, and when the foreground game is exclusive-fullscreen show a
one-time hint. (The injected in-game HUD is unaffected and works either way.)

### P2-6. Dead/misleading UI commands
`set_codec`/`set_audio_codec` had no caller in the HTML and ignored their
payloads. Applied: they now honor `encoder`/`codec` (validated downstream),
ready for future dropdowns. The settings header "Audio (Lossless FLAC)" remains a
product choice, not a bug.

### P2-7. Default log level is `trace` (`config.ini.template:762`)
Bounded by design (ring buffers, 20-session retention — verified), but trace
logging from inside games costs formatting/IO during gameplay on weak disks and
grows support noise. **Best:** default `info`; keep trace one config line away
and add a tray "Export diagnostics (.zip)" so support still gets deep logs on
demand.

### P2-8. SDK/release versioning inconsistencies
`tools/package_release.py` hard-codes SDK `PACKAGE_VERSION "2.0.0"` while the app
is `0.1.2` (`common/build_version.h`) — `find_package(GhostFrame 0.1.2)` reports
incompatible. The legacy pipeline also *requires* `sdk/samples/*` that the real
packager never ships. **Best:** generate the SDK version from `build_version.h`;
ship the samples or drop the requirement.

### P2-9. Two build systems, one of them broken; build not reproducible
The supported path is `build.py` + CMake. `tools/build/*` is a second full
pipeline referencing 11 files that don't exist (`pawnio_setup*.cpp`,
`sensor_bridge_*.cpp`, `clr_interop.cpp`, `tools/build/build_lhm_plugin.py`, …)
and is called out as current in several comments. Separately: `CMakeLists.txt`
defaults `VCPKG_ROOT` to `C:/vcpkg/...`, there is no `vcpkg.json` pin (FFmpeg
ABI drift breaks links silently), and the precompiled-shader header is generated
only by `build.py` — a pure `cmake -S . -B build` configure fails.
**Best:** delete or quarantine `tools/build/` (keep `tools/package_release.py`,
`installer_payload.py`, verify scripts), add `vcpkg.json` + toolchain file, move
shader generation into a CMake custom command, and build on CI (below) so
"works on my machine" stops being the test suite.

---

## 5. P3 — polish / hardening

- **P3-1 No automated tests or CI.** No `add_test`, no `.github/workflows`.
  The DX9–DX12/Vulkan test apps under `tools/build` aren't wired into CMake.
  Best first tests (cheap, high value): settings commit round-trip incl. the
  Program-Files fallback; JSON field parser incl. `\u` escapes; installer
  `--verify-payload`/`--extract` smoke; headless runtime create→record→finalize
  against a test app. Then a Windows CI job running exactly `python build.py`.
- **P3-2 Fixed:** elapsed timer now shows `H:MM:SS` past one hour (was `61:23`);
  clip resolution no longer rejects legit filenames containing `..`
  (`a..b.mkv`) — leaf-segment validation instead of substring rejection.
- **P3-3 Pause/replay use well-known global event names**
  (`Local\GhostFrame_TogglePause`, `…_SaveReplay`): any same-user process can
  trigger them. Low risk (same user), but the PID-scoped naming pattern already
  used for media-ready events (`runtime/core/engine.cpp`) should be applied here
  for consistency.
- **P3-4 No confirmation when quitting mid-recording.** Tray → Close ends the
  recording immediately (it does finalize safely). Best: confirm dialog when
  LIVE ("Recording in progress — stop and save?"), since tray misclicks happen.
- **P3-5 WebView2 defense-in-depth:** no `NavigationStarting` guard — the host
  only ever serves a local string, so risk is minimal, but cancelling non-`data:`
  navigations is one handler and removes a whole class if the HTML ever gains
  remote content.
- **P3-6 `WaitForPriorInstance` force-kills a prior controller after 5 s**
  (`frontend/app/frontend_main.cpp`). Acceptable for the restart-as-admin flow,
  but if the prior instance was mid-finalize the kill can orphan a recording
  tail. Prefer posting the normal shutdown event first (already exists) and only
  terminating after a longer grace.

---

## 6. Fixes applied in this pass (built & verified)

| # | Finding | Files |
|---|---|---|
| P0-1 | config.ini temp-file fallback to in-place write (Program Files) | `runtime/settings/settings_store.cpp` |
| P0-2 | degraded/failed finalization messaging end-to-end | `runtime/core/engine.cpp`, `frontend/ui/ghostframe_ui.cpp/.h`, `frontend/app/frontend_main.cpp` |
| P0-3 | explicit `--no-autostart` honored (wizard + silent + engine) | `installer/setup.h`, `engine_install.cpp`, `main.cpp`, `ui_wizard.cpp` |
| P1-1 | sensor template no longer promises unavailable CPU sensors | `ghostframe/config.ini.template` |
| P1-4 | whitelist/manual/profile always beats heuristic exclusions | `runtime/inject/game_detection.cpp` |
| P2-2 | `\uXXXX` JSON decoding; truthful encoder/codec state; no silent rewriting | `frontend/ui/ghostframe_ui.cpp` |
| P3-2 | elapsed H:MM:SS; `..`-in-filename clip paths allowed (leaf-checked) | `frontend/ui/ghostframe_ui.cpp` |

Verification: `python build.py --target ghostframe_core --target GhostFrame
--target ghostframe_setup_stub --target GhostFrame_uninstall` — **41/41 steps
succeeded**, all four artifacts relinked. Not yet runtime-tested in a GUI session;
manual checklist before release: (1) non-admin Program Files install → change a
setting + add a manual game in the drawer; (2) force a degraded save (encoder
overload) → expect "Saved with issues"; (3) silent install with `--no-autostart`
on a VM → no Run entry; (4) add a game whose name has non-ASCII characters.

## 7. Recommended order of attack (next)

1. **Sign the binaries** and add the sign step to `package_release.py` (P1-7) — unblocks reputation, AV, SmartScreen.
2. **Disk-space guard** in the media loop + record-start advisory (P1-2) — prevents the only "lost my recording" class that finalization can't save.
3. **Per-exe injection consent + anti-cheat blocklist (default WGC)** (P1-5) — a ban is unrecoverable; everything else here is recoverable.
4. **UTF-8 codepage manifest**, then config-loader wide migration (P1-3) — one manifest line likely fixes most of the non-ANSI installs.
5. **CI + first 4 smoke tests** (P3-1) and **delete/quarantine `tools/build`** (P2-9) — stops regressions from reaching users again.
6. **Config to `%LOCALAPPDATA%`** with migration (P0-1 long-term), hotkey-conflict surfacing (P2-3), WebView2-missing status (P2-1), region-snip per-monitor fix (P2-4).
7. **Decide the sensor bridge**: implement it properly or remove the dead backend (P1-1). Half-features cost more support than they return.

---

## 8. Recorder UX audit (round 2: process picker, preview, start latency, A/V integrity, drawer perf)

Scope of this pass: the recorder selection flow end-to-end — process enumeration
(`runtime/inject/game_detection.cpp`), target sync (`runtime/core/engine.cpp`,
`SyncGameModeTarget`), media-side target arming (`ghostframe/media/
media_main_start_targets.cpp` + `_loop.cpp`), recording start barrier
(`common/capture/capture_policy/cfr_startup.h`), start lifecycle
(`runtime/core/recording_owner.*`), and the drawer UI path
(`frontend/ui/ghostframe_ui.cpp`, `frontend/ui/ui_assets.h`). Third-party code
(FFmpeg, WebView2, vcpkg deps) excluded as requested.

### Findings from this round (all fixed unless marked otherwise)

1. **Alt+Z slide-out lag — root cause found.** Every state push (drawer show +
   the 1 s refresh timer) ran `ce_games_query` AND the new process query
   synchronously on the UI thread. `QueryWindowProcesses`/detection opens every
   windowed process and walks its module list (`EnumProcessModulesEx`) — tens of
   processes, hundreds of ms on busy systems, right at first paint. Fixed with a
   2.5 s TTL scan cache (`RefreshScanCaches`); show/timer reuse the last scan.
   The drawer now paints from cache and the scan never blocks the open path
   more than once per 2.5 s.
2. **Preview not appearing + "recording won't start when target is minimized"
   were the same bug.** A minimized window renders nothing (rect at
   -32000,-32000): PrintWindow/BitBlt capture black, so no preview frame; and
   WGC window capture of an iconic window produces no frames, so the start
   sat in "Starting" until the watchdog killed it. Fixed: the media helper
   now auto-restores an iconic target (`SW_RESTORE`, ≤500 ms wait) before
   arming WGC — same behavior OBS applies to window sources with no image.
   The preview scan skips iconic windows and keeps the last good frame.
3. **Preview encode bug** (previous round): `CreateNewFrame` options bag was
   passed as `nullptr` into `Initialize`, failing every JPEG encode; and the
   CSS kept the img at `display:none`. Both fixed; preview refresh tightened
   to 1 s while the drawer is open.
4. **Start latency chain, measured from session logs:** the WGC pre-live
   barrier was 24 frames × frame interval (2.4 s at 10 fps target) of pure
   dropped-frame sleep — cut to 2 frames. The one-time AVSync audio-loopback
   probe (~1.06 s, `cache=memory+session`) is the remaining first-start cost;
   it directly buys audio/video alignment (measured 17.6 ms render latency)
   and is cached for every later start. Left enabled deliberately; a
   `--sync-probe off` style opt-out is the documented follow-up, not silently
   removed.
5. **Stuck-Starting forever is now impossible:** a start request that never
   reaches live is expired by a 5 s watchdog (`TakeStartTimeout`/
   `AbortStalledStart`), helpers stopped, explicit failure surfaced to the UI.
6. **Corrupt file / audio drift protection (already in place, verified):**
   crash-safe MKV finalization, degraded-save flags now surface in the UI
   ("Saved with issues"), AVSync auto-delay compensation, CFR barrier for a
   steady first cadence. No quality-reducing shortcut was added.
7. **Main screen declutter (applied):** Quality / FPS / Bitrate / Resolution
   rows moved out of the main drawer into a dedicated "Capture & Quality"
   sub-view (beginners see one Open button; advanced users open the tab).
   Matches the existing Games/Settings sub-view pattern.
8. **Pin feature fully removed** (previous round) — UI, JS, engine command,
   C API, wrapper; the dead `Capture.target_processes` config path was removed
   with it so an old INI cannot resurrect it.
9. **Build time:** ccache direct mode was getting 0% hits (`hash_dir`/stat
   sloppiness on Windows); `build.py` now sets
   `CCACHE_SLOPPINESS=file_stat_matches,include_file_ctime,include_file_mtime`.
   Measured: config.h-touch rebuild 292 TUs in ~13 s warm, ~49 s cold, full
   clean ~150 s; ccache config fix targets the warm path staying warm.

### Still open (recommended next, not applied here)
- Background-thread process scan (fully off the UI thread) — the TTL cache
  bounds the cost, but a worker thread would remove even the periodic spike.
- AVSync probe pre-warm during media standby so even the first start is
  sub-300 ms.
- Exclusive-fullscreen preview: PrintWindow/BitBlt stay black for true
  exclusive-FS DXGI games; a WGC-side snapshot would fix the thumbnail but is
  not worth a second capture session for a confirmation aid.

### Addendum (probe-verified): why the preview never appeared — 3 chained bugs
A standalone native probe (PrintWindow → luminance → WIC JPEG, identical to the
app path) run against a live `explorer.exe` window proved capture works
(1920×1080, luminance ≈ 41) but the JPEG encode failed — exposing the true
chain that kept the preview dead end-to-end:
1. `PublishReadiness` reported `target_pid` **only in game mode**, so the
   drawer's preview gate (`targetPid != 0`) never opened for desktop window
   selections — the preview code was never even called. Fixed: both modes
   report their selected target.
2. `CreateNewFrame`'s options bag was passed as `nullptr` to
   `frame->Initialize` — every encode failed before any pixels were written.
3. The JPEG encoder does not support 32bpp BGRA; `SetPixelFormat` returns
   24bpp BGR, and the `pixelFormat != 32bppBGRA → fail` check (copied from the
   PNG screenshot path, where BGRA is legal) rejected every frame. Fixed by
   accepting the format WIC picks and converting BGRA→BGR when needed.
After fixes, the probe produces a valid `data:image/jpeg;base64` payload
(~34 KB for a 1080p window): **preview pipeline verified end-to-end**, and the
same fix is compiled into `GhostFrame.exe` (shipped setup checksums match).
