# S3 v0.1.4 — Bloodline Manager (experimental alpha)

**Installer and launcher update only.** The gameplay SDK remains v0.1.3 and the supported runtime is the same patched VIctory SandBar v0.3.0. Other forks and unmodified SandBar are unsupported. Offline Story Mode only; use your own authorized game files.

### What's new

- Native dark WPF interface with game executable selection and PE-header validation.
- Install, Update, Repair, Uninstall and Reset Settings.
- Feature group selection, configuration backup and recovery snapshots.
- Optional desktop shortcut and direct launch.
- No visible vertical scrollbar; dark native title bar where supported.
- No administrator rights required. The executable is unsigned.

### Downloads

- `S3-v0.1.4-manager.exe`: new self-contained graphical manager.
- `S3-v0.1.3-portable.zip`: unchanged manual-install alternative, also the payload embedded in the manager.
- `SandBar-v0.3.0-S3-source.zip`: exact modified runtime source from the v0.1.3 release, GPLv3.
- `SHA256SUMS.txt`: checksums of the distributed files.

Review the sources and compare checksums before running. A matching checksum verifies integrity, not trustworthiness. Never disable antivirus.

### Known issues

Vehicle spawning and weather are unavailable. Other gameplay features are still experimental. The manager refuses mismatched DLLs, invalid backups and unrecognized installations rather than silently replacing them. Windows group policy may prevent the internal PowerShell scripts from running. The dark title bar depends on Windows support. Back up your game saves before testing.

### Validation

The developer reported that the graphical manager and UI2 correction work locally. Automated Windows tests cover installation, stale-policy backup, configuration, update, repair, conflict refusal, uninstall and reinstall. Comprehensive GPU, in-game, interruption/recovery and accessibility testing remains incomplete. This is not a stable release.
