# Investigation ledger

## Identity and routes

- Installed/client-copy SHA-256: `475b663372aff54b95cae12f0dad26fbea1636160bbf8113c03d4b2912467cd9`.
- Initial code-only runtime image: `aa1f5164e6d165f0017b3b0cc5d151641c142bf3c1add8b48a90a662dbd658f9`.
- Extended runtime image: `32d0f1bb74a3ac2abe0c04963c819b7f1ee9db131f77053e8e3691cab298858d`.
- Name-handler analysis slice: `ce5afb31a4b4f6471656a045697b32402af477453e91d7a9425ba1a49eb4f77d`.

Each derived image has a companion provenance JSON. The original installed EXE was not modified. No target access protections were changed. A normal read of the installed process failed; a normal read of the copied client's process succeeded. The cause of that difference is not established.

## Questions and evidence

| Question | Status | Evidence and boundary |
|---|---|---|
| What is the installed artifact? | Answered | REA PE resource Evidence `ev_d442512d9b979fc8bb10299abcfcd4514166a64ff0ce845bda180b67f2c22b6d`, x86-64 PE32+, 23,883,768 bytes. |
| Is original file analysis sufficient? | Answered for this file | REA overview `ev_93eb092db85a58d4eb2fd71fb6dec2d14e399988c9a443a4c582e8d11481b406`; main sections have no original raw data. Original defined-string search found no selected name anchors; this is not proof the strings are absent at runtime. |
| Can the workspace copy supply loaded code? | Answered | Ordinary Windows reads captured explicit module ranges. Snapshot provenance records bytes, hashes, PID, time, and non-atomic coverage. |
| Where does a name callback copy its input? | Partially answered | REA/Ghidra Evidence `ev_3756a1197af6d0b12e43fe0bfc2a1b834971ee94008890259a9488d56b4d7031` decompiles candidate RVA `0xAE6700`; copies into `this+0x28` using RVA `0x63D690`. Slice boundaries and unresolved callees remain explicit. Association with `OnNameChanged` comes from raw registration-sequence evidence in `anchor-all-code.json`; it is not a recovered symbol name. |
| Are usable rescan anchors available? | Answered for the baseline only | `name-profile-candidates.json` and `signature-baseline-validation.json` contain two unique patterns; actual cross-release stability remains untested. |
| Does the GUI/DLL test flow work? | Answered for the fixture | CTest scanner and owned-child round-trip pass; GUI displayed a changed fixture alias then restored it. |
| Which object is the live local avatar? | Unresolved | No player was online in the local server when checked. NetAvatar RTTI/vtable and a stable root chain were not recovered from the retained sections. |
| Is calling/writing the real name update safe and correct? | Unresolved | Needs a live in-world avatar, object identity/lifetime validation, calling-thread verification, and observed mutation/restoration. Actual-game writes remain disabled. |

## Analysis efficiency

Whole-image Ghidra analysis exceeded a 900-second startup deadline under the default profile and under a profile disabling parameter inference/stack analysis. Captured unwind rows were not valid bounded records. The bounded slice excluded that table and unrelated code; direct decompilation completed in roughly 20 seconds. Future passes should reuse retained evidence and build small provenance-recorded slices around observed seeds.

## UI review

The reviewer marked stale scanner identity and failed-worker support state resolved, the latter by source inspection. New captures show packed-section warnings, evidence cleared on path edits, and reinspection with the correct source hash. Design-direction seed and QUALITY BAR provenance remain absent. The resize attempt did not change the captured window size, so minimum-size visual verification is not claimed.
