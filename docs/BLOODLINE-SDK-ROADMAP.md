# Bloodline SDK — development branch 0.2.0

This development branch is not a release. It extends the existing ABI v1 by appending a read-only waypoint distance callback. Existing hosts remain compatible: callers must check struct_size, function pointer and Player capability. Distance is derived from existing validated player and waypoint readings; there are no new title addresses or hooks. Police and Developer pages use the existing status/counter APIs. World, Camera and NPC pages deliberately display locked research items.

## Research gates for new bindings

Use only authorized offline title files, build 6AF783D4. No guessed offsets, generic arbitrary memory writes or public runtime exposure.

| Binding | Evidence needed before implementation |
| --- | --- |
| Weather | Observe actual weather transitions and identify authoritative state, valid IDs, update ownership, transition timing and safe restoration. |
| Camera / FOV | Distinguish gameplay camera from cutscenes, validate transform/projection, coordinate conventions and lifetime. |
| Player stamina / speed | Distinguish display copies from authoritative player-only state; validate character changes and restore semantics. |
| Vehicles / NPCs | Verify creation and destruction lifecycle, model validity, update-thread ownership and failure/cleanup behavior. Vehicle spawning remains disabled. |

For each feature: document build identity and evidence; validate the binding, capability, allowed inputs, object lifetime and execution thread; write mock tests for unavailable/mismatched ABI and faults; perform opt-in offline tests on a backed-up save. Keep unverified controls locked. A caught fault is not a guarantee against crashes.

## Build

The sdk-development workflow runs the Windows x64 build and existing CTest suite. Artifacts are experimental DLL pairs only, not a full package or installer. Do not mix with the stable managed installation: the v0.1.4 manager embeds the v0.1.3 payload and checks file hashes. No release is created.
