# GhostFrame — instructions for AI agents and contributors

GhostFrame is a native C++20 Windows capture/recording app (`GhostFrame.exe`
tray controller + `ghostframe_core.dll` runtime + hook/media/elevation-service
DLLs/exes). The maintainer vibe-codes with AI: **when asked to build a new
setup/release, follow the release protocol below end-to-end and finish by
telling the maintainer exactly which files to upload to GitHub Releases.**
Do not make them memorize commands.

## Build basics

- Build: `python build.py` (CMake + Ninja + Clang/MSVC; outputs in `build/bin/`).
- Package a release installer: `python tools/package_release.py`
  (writes `dist/GhostFrameSetup.exe`, portable zip, `SHA256SUMS.txt`,
  `latest.json`). Never hand-copy binaries into `dist/`.
- Verify a setup payload without installing: `dist\GhostFrameSetup.exe --verify-payload`.
- The version of record is `common/build_version.h`
  (`CAPTURE_VERSION`, `BUILD_NUMBER`). The installer, the app and
  `latest.json` all derive from it — bump it only through `tools/release.py`.

## Release protocol (mandatory for any AI cutting a release)

Run exactly this, in order:

```
python tools/release.py <version> --notes "<what changed>"
```

e.g. `python tools/release.py 0.1.3 --notes "Fixed X, added Y"`. With no
version argument it bumps the patch version. `tools/release.py`:

1. Bumps `common/build_version.h` (version + build number + timestamp),
2. builds everything (`python build.py`),
3. packages `dist/` including generating `latest.json` (see below),
4. verifies `latest.json` hash/size against the real setup bytes and runs
   `--verify-payload`.

If any step fails, fix the cause and re-run; never paper over a failed
verification. Afterwards, tell the maintainer the short upload checklist from
`RELEASING.md` (tag `v<version>`, title, the 4 files to upload, "latest
release" ticked, not a pre-release). Only claim the GitHub release is
*published* if you actually ran with `--publish` (requires `gh` CLI +
`gh auth login`) and confirmed it; otherwise say the files are **ready to
upload** and list them.

Useful variants: `--skip-build` (repackage existing `build/bin`),
`--no-bump` (repackage current version), `--publish` (create the GitHub
release automatically via `gh release create`).

## Autoupdate contract (do not break)

Installed apps self-update semi-silently. This works only if every release
keeps the contract:

- Every GitHub release **must** contain both `GhostFrameSetup.exe` (exact,
  fixed file name — never version-suffixed) and `latest.json` from the same
  `dist/` run. Missing either one breaks updates.
- Apps fetch `https://github.com/aamir-dev7/GhostFrame/releases/latest/download/latest.json`
  (constant `kLatestJsonUrl` in `common/update/update_policy.h`). The tag of
  a release must be `v<version>` matching `latest.json`, and the release must
  be marked **latest** (not a pre-release), or `latest/download/` will not
  serve it.
- `latest.json` fields are a frozen contract between
  `tools/package_release.py`, `common/update/update_policy.h`, and
  already-installed apps: `version`, `build`, `setupUrl`, `setupSha256`,
  `setupSize`, `portableZip`, `portableSha256`, `portableSize`, `mandatory`,
  `notes`. Never rename/remove fields; never hand-edit `dist/latest.json`
  (hash must match the exact setup bytes).
- The in-app updater (`frontend/app/updater.cpp`) checks in the background,
  downloads to `%TEMP%\GhostFrameUpdate`, verifies size + SHA-256 +
  `--verify-payload`, then waits for the user to click the tray item. Only
  then does it launch the setup silently (`/S --launch`, one UAC prompt).
  Never install over a running recording; never add network work to
  capture/hot paths.

## Autostart contract (do not break)

- `GhostFrameSetup.exe` registers "Start with Windows" automatically for the
  interactive user (wizard default on; `--no-autostart` is the only opt-out).
  Registration runs through the installed app's `--ce-installer-setup` role
  (`installer/integration.cpp`, `ghostframe/elevation/startup_control.cpp`).
- At application startup the runtime self-heals: `RequestAutostartRepair`
  re-registers the entry **only** when the stored preference is on but the
  entry is missing/mismatched. Absent preferences (portable first run) or an
  explicit tray opt-out must never gain an entry.
- Tray toggle "Start with Windows" is the user's opt-out and must keep
  winning over both the installer default and self-heal.

## Code conventions worth knowing

- New `frontend/**/*.cpp` files are picked up by CMake glob; new
  `common/**` headers are included explicitly. Keep pure decision logic in
  header-only policy files (`common/setup/*_policy.h`,
  `common/update/update_policy.h`) so it stays testable without Windows APIs.
- `config.ini` is user data: installers/updaters must never overwrite it
  (the installer writes `config.ini.new` instead).
- Keep setup exit codes (0 ok, 1 failed, 2 cancelled, 3 bad arguments)
  stable; deployment scripts branch on them.
