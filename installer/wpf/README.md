# Bloodline graphical manager — v0.1.4 preview

This is an experimental installer-only preview. It embeds the **existing v0.1.3** portable release payload; gameplay and the SandBar bridge are unchanged. The native SDK continues to check the mapped title and each feature's compatibility. The original game executable is never overwritten.

Build on Windows x64 with .NET 10 SDK using `../Build-Manager.ps1`. The input must be the v0.1.3 portable ZIP and its expected SHA256 from the release. The output is a self-contained, unsigned WPF executable. No network access is needed at runtime. PowerShell 5.1 is used internally with process-scoped RemoteSigned (no global policy changes); restrictive group policy is respected. No admin privileges or antivirus exceptions are requested.

The manager checks the PE header without claiming that the mapped runtime build is verified. Install, update, repair, configuration and removal are performed by an auditable backend using the original scripts and managed manifest. Conflicting third-party DLLs, modified files and invalid backups cause refusal. Recovery snapshots stay outside the mods folder. The manager does not remove original game files, other mods, old Inno Setup packages or its own cached package on mod uninstall.

Do not publish as a stable release before Windows UI/installation and in-game tests.
