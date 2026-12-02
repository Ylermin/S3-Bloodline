# S3 v0.1.3 — Bloodline (experimental prerelease)

Independent offline story-mode mod menu for the **modified VIctory SandBar v0.3.0** included in this release. The original, unpatched runtime is not supported. Other forks are untested. Supported title image: AMD64 PE32+, timestamp `6AF783D4`, image size `0B06D000`.

- Native opaque-copy overlay with improved text for low-resolution displays.
- Opt-in gameplay groups: WorldClock (including experimental Freeze Time), Player, Wallet, GodMode, Ammo, Wanted, Weapons. Individual features still depend on successful runtime validation.
- Vehicle spawning and weather changes are not supported.
- Portable ZIP recommended; unsigned installer optional. SHA256SUMS.txt covers release assets.
- Source and build scripts are public with the release; `SandBar-v0.3.0-S3-source.zip` contains the patched upstream runtime source under GPLv3. No title files or saves are included.

**Validation:** the developer reported successful local testing of v0.1.3. This packaging is new: verify the Windows CI run, install/uninstall and low-resolution in-game rendering before publishing the draft. No claim of antivirus certification, code signing or support for online play.
