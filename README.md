# S3 — Bloodline | GTA 6 Mod Menu for VIctory

**v0.1.3 — EXPERIMENTAL ALPHA · Windows x64 · Offline Story Mode only**

Open-source GTA VI (GTA 6) Story Mode trainer and mod menu for VIctory, including the SandBar fork. Features include God Mode, unlimited ammo, money editing, wanted level control, World Clock and experimental Freeze Time. Vehicle features are incomplete.

**[Download the experimental v0.1.3 release](https://github.com/Ylermin/S3-Bloodline/releases/tag/v0.1.3)** — portable ZIP recommended.

> **WARNING — EARLY EXPERIMENTAL BUILD:** This is the first public experimental release of S3, not a stable or production-ready version. Bugs, crashes, incomplete features and compatibility problems are expected. Vehicle features are incomplete. Back up your saves before testing. Use at your own risk.

**Versioning:** S3 is currently in the `0.x` development series. Versions `0.1.0`–`0.1.2` were internal development and diagnostic builds; `0.1.3` is the first public experimental release. No stable `1.0.0` release has been published.

Independent mod menu for the VIctory runtime ecosystem. Compatibility with standard VIctory as well as SandBar is reported by the developer. The bundled reference runtime is [VIctory SandBar v0.3.0](https://github.com/SandBar-developer/VIctory-SandBar/tree/v0.3.0), commit `e8d65e5a41141d50a6d680f08487af5ad26371ce`, **with the S3 native presentation bridge**. Not affiliated with SandBar or the game publisher. The bundled patched SandBar build is the reference configuration; compatibility with standard VIctory is experimental and may depend on the exact build and available presentation integration. Other forks, including Darner, have not been independently validated. A supported AMD64 PE title image with timestamp `6AF783D4`, SizeOfImage `0B06D000` is required. No game executable, assets, save files, or proprietary SDK binaries are distributed.

## Runtime compatibility

| Runtime | Status |
| --- | --- |
| VIctory (standard) | Compatible according to developer reports; experimental, build-dependent |
| VIctory SandBar | Compatible; bundled patched v0.3.0 is the reference configuration |
| Other VIctory forks | Not independently validated |

## Graphical manager — v0.1.4 experimental alpha

The new WPF Bloodline Manager is an installer and launcher update, not a new gameplay SDK. It embeds the verified v0.1.3 mod and patched SandBar runtime. When the [v0.1.4 prerelease](https://github.com/Ylermin/S3-Bloodline/releases/tag/v0.1.4) is published, download `S3-v0.1.4-manager.exe` from its assets. The existing v0.1.3 portable ZIP remains an alternative.

Close the game, launch the manager, browse to your authorized game executable and confirm offline Story Mode use. Select Install or Update, choose feature groups, then launch Bloodline. Repair restores missing DLLs from the matching package; changed or unrecognized files are refused. Uninstall mod preserves other mods and game files. Configuration backups and recovery snapshots are stored outside the mods directory. The old Inno Setup package, if installed, is managed separately through Windows.

The manager is unsigned and self-contained; no separate .NET installation is required. Review the [manager source](installer/wpf) and the release SHA256 checksums. The native SDK still performs runtime compatibility checks. Vehicle spawning and weather remain unavailable.

## Download and verify

Use Releases → `S3-v0.1.3-portable.zip` (recommended). The optional `S3-v0.1.3-setup.exe` is unsigned. Source code is available in this repository; the exact modified SandBar source is a separate release asset. Review the GitHub Actions run and compare hashes with `SHA256SUMS.txt`, for example `Get-FileHash .\S3-v0.1.3-portable.zip -Algorithm SHA256`. A matching hash checks integrity, not trustworthiness. Never disable antivirus. No admin rights are required for installation.

## Install (portable)

Extract the ZIP to a normal folder. Close all VIctory instances. Open PowerShell in that folder. If scripts are blocked by Mark of the Web, review their contents and use `Unblock-File` only on the verified scripts you explicitly trust. Do not disable antivirus or system-wide script policy.

```powershell
Set-ExecutionPolicy -Scope Process -ExecutionPolicy RemoteSigned
.\Install-Mod.ps1
```

This invokes the auditable installer and enables WorldClock only. It writes the SDK and S3 DLL to `%LOCALAPPDATA%\victory\mods` (or `VICTORY_HOME` if configured), and writes the S3 policy there. Existing files are backed up and tracked in `S3.install.json`; existing managed installations and stale policies are refused. No original runtime or title executable is replaced. Other mods may conflict: inspect existing installations first.

### Optional setup EXE

Setup extracts the same payload to a per-user folder and offers an unchecked post-install option to run `Install-Mod.ps1`. You may instead run it manually after reviewing the files. Setup's Windows uninstaller removes **the package only**; remove installed mods first using the procedure below. Close the game before changing files. The portable ZIP has no executable setup step.

## Start and configure

From the extracted/installed package directory:

```powershell
.\Start-S3.ps1 -GamePath 'C:\Path\To\Your\game_scarlett_master.exe'
```

Use your own authorized game files. The script starts the included, patched runtime without changing the original. Frame Generation has been reported working with S3 during local developer testing. The bundled launcher still disables Frame Generation and DLSS by default as a compatibility precaution. Press **Ctrl+Shift+M** in-game; use the menu navigation keys. Avoid overlapping the native F1 menu.

### Frame Generation compatibility

**Frame Generation: working in local testing (experimental).** The developer reports that the Bloodline overlay works with Frame Generation enabled. This has not been independently validated across GPUs, Frame Generation implementations or runtime builds. The existing portable launcher and v0.1.4 manager still launch with Frame Generation and DLSS disabled, and the current SDK configuration script requires `-FrameGenerationDisabled` for Full mode. This documentation update does not change those defaults or remove the requirement. If rendering issues or crashes occur, return to the default configuration.

Close the runtime before changing enabled feature groups:

```powershell
.\scripts\Set-S3Mode.ps1 -Runtime VIctory -Mode Full -Feature WorldClock,Player -FrameGenerationDisabled -TraceDx
```

Available groups: `Player`, `WorldClock`, `Wallet`, `GodMode`, `Ammo`, `Wanted`, `Weapons`. Enable only one new group at a time; the menu shows LOCKED when the required feature is disabled or fails its build/runtime checks. Freeze Time periodically holds the game clock, not the whole simulation. Wallet changes can persist; back up your own saves before testing. Vehicle spawning and weather are unavailable. Other features remain experimental.

## Remove or upgrade

Close VIctory. Run `./uninstall.ps1 -Runtime VIctory` from the package folder. It verifies the manifest and restores prior DLLs when backed up. It deliberately preserves user settings, logs and other mods. Before reinstalling, move the old `s3-runtime.ini` from the mod subfolder to a backup outside the mods folder. Do not delete the whole mods folder. If you used setup, uninstall the package through Windows after removing the mods. Return to your original runtime executable if desired.

## Build from source

Windows x64, Visual Studio with Desktop development with C++, CMake 3.24+, Git, Python 3, Rust/Cargo and optionally Inno Setup 6. `build.ps1` fetches the pinned official Inter archive only if the fonts are missing, verifies its SHA256 and verifies both exact font hashes. No separately redistributed TTF files are included in this source bundle.

```powershell
.\build.ps1
 git clone --branch v0.3.0 --depth 1 --recurse-submodules https://github.com/SandBar-developer/VIctory-SandBar.git work/sandbar
 python sandbar/prepare.py --sandbar work/sandbar
 Push-Location work/sandbar
 cargo build --release --locked -p victory --features diagnostics
 Pop-Location
 .\scripts\Package-Release.ps1 -SandBarRoot work/sandbar
```

Stop if any command fails. The workflow performs the same build and creates a draft prerelease when tag `v0.1.3` is pushed. Build output is in `dist`. The release contains the modified runtime source archive; all upstream notices must be retained. No reproducible-build or signing claim is made.

## Credits and licenses

S3 and its original SDK components: MIT (see LICENSE and LICENSES). SDK by [KillianG](https://github.com/KillianG/gta6-mod-sdk); ImGui by ocornut, MinHook by TsudaKageyu, Inter by rsms. The modified SandBar integration/runtime is GPLv3, see `sandbar/README.md` and `LICENSES/SandBar-GPL-3.0.txt`. `dependencies.lock.json` records upstream revisions. No claim of endorsement.

## Known issues

- Vehicle features are incomplete and may not work correctly. Vehicle spawning is not available in v0.1.3.
- Standard VIctory compatibility is developer-reported and experimental. The bundled patched SandBar v0.3.0 runtime remains the reference build. Compatibility with every VIctory version or fork is not guaranteed.
- This is an experimental prerelease for offline Story Mode only.
- Bugs and feedback are welcome through [GitHub Issues](https://github.com/Ylermin/S3-Bloodline/issues).

## Status and reporting

The developer reported that the v0.1.3 local version works. Individual gameplay functions, all GPU configurations and this new release packaging are not independently validated. Only offline story mode is intended; no online use is supported. If reporting bugs, include the GPU, runtime commit, enabled groups and sanitized relevant logs. Do not post personal paths or game files.
