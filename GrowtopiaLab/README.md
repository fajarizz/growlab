# Growtopia Lab

C++20/Dear ImGui test workbench for the local Growtopia client. This first-phase build includes a DLL loader, controlled name-change fixture, PE signature scanner, pointer-chain utilities, and version comparison tools.

**Real-client name changes are not enabled yet.** REA/Ghidra recovered a candidate name callback and string field, but the live local avatar and safe update path still need verification in a world. The DLL currently changes only the explicitly supported fixture. A unique byte match is never treated as permission to write game memory.

## Run and test

The built files are under `build/Release/`:

- `GrowtopiaLab.exe`: Dear ImGui GUI.
- `GrowtopiaName.dll`: injected test worker.
- `GrowtopiaLabFixture.exe`: controlled host showing its displayed name.
- `lab-scan.exe`: command-line PE analysis.

Start the fixture and GUI. Refresh processes, select `GrowtopiaLabFixture.exe`, inject `GrowtopiaName.dll`, enter a test alias, apply it, and restore the original. The process picker always requires an explicit selection. Restart a test target to unload its worker.

```powershell
.\setup-deps.ps1
.\build.ps1
```

Visual Studio with Desktop development with C++ and its CMake component is required. Dear ImGui v1.93.0 is pinned to commit `c1aaac65e896a45f81f47a4d68f9959e0f86c859`. The project uses the official Win32 and Direct3D 11 backends.

`build.ps1` runs the scanner tests and an owned-child DLL round trip. The latter requires ordinary Windows process and named-pipe access; Codex's restricted sandbox blocks it. Neither test modifies the real game. Tests cover signature relocation and ambiguity, malformed files, signed relative addresses, invalid pointers, broad-pattern limits, DLL loading, name changes, input rejection, and restoration.

## Current client evidence

Raw evidence, runtime images, screenshots, local tool installations, and client files are deliberately kept outside Git. The portable research summary is in [docs/RESEARCH.md](docs/RESEARCH.md). Paths under `evidence/` below refer to locally generated artifacts and are not supplied by a fresh clone.

The installation was copied into `.local-client/`, and its EXE hash matches the installed file:

`475b663372aff54b95cae12f0dad26fbea1636160bbf8113c03d4b2912467cd9`

Supply your own client installation in `.local-client/`. Close all existing Growtopia instances, then use `start-client.cmd` to open the workspace client with the correct working directory. GrowServer must be running; follow its local hosts and HTTPS setup instructions before connecting. Certificates and trust-store changes are machine-specific and are not supplied by this repository.

The packed file has no stored `.text` or `.rdata` bytes. Ordinary read access succeeded on the running workspace copy; the installation files were not patched. Derived snapshots and their exact captured ranges/hashes are recorded in `evidence/*.provenance.json`. They are analysis images, not runnable replacements. Captures are sequential, not atomic. The captured `.pdata` rows did not validate as a usable unwind table.

REA MCP with Ghidra 12.1.4 analyzed a small address-preserving slice after whole-image analysis timed out. The slice completed analysis in about 20 seconds on this machine. `evidence/name-feature-evidence.json` retains the native Evidence; `evidence/name-handler.pseudo.txt` contains decompiler output, not original C++ source.

Static findings for this exact client include:

- Candidate name callback: image RVA `0xAE6700`.
- The callback copies a string into an object field at `this + 0x28`.
- Its assignment call targets image RVA `0x63D690`.
- Both masked patterns in `profiles/growtopia-current.json` match exactly once in the captured code.

These observations do not establish a live local-player pointer, a stable pointer chain, a safe calling thread, or a successful real-client name change. No old absolute process address is reused as a current pointer.

## Rescan after a client update

1. Retain the old source EXE identity, old loaded-code snapshot, profile, and provenance.
2. Capture the same representation from the updated local client with `tools/snapshot-code.py`. Packed files must not be compared directly with loaded-code snapshots as if they were equivalent.
3. Run the profile rescan:

```powershell
node tools/rescan.mjs profiles/growtopia-current.json `
  evidence/growtopia-extended-snapshot.exe `
  evidence/new-client-snapshot.exe evidence/new-client-candidates.json
```

The tool checks the baseline SHA-256 and reports each signature as unchanged, relocated, missing, or ambiguous. It creates a new report and never silently overwrites an existing one. Every migrated match still requires semantic and live verification. Relative operands are masked; the profile also recovers the signed rel32 assignment-call target for each unique match. `signature-target-validation.json` confirms both baseline patterns recover RVA `0x63D690`. Pointer-chain reads reject failed reads, null pointers, and integer overflow. Unrestricted wildcard patterns and overbroad result sets are refused.

For one-off reads:

```powershell
.\build\Release\lab-scan.exe inspect evidence/growtopia-extended-snapshot.exe
.\build\Release\lab-scan.exe scan evidence/growtopia-extended-snapshot.exe '48 83 C2 20 48 8D 79 28 48 3B FA 74 ?? 4C 8B 42 10 48 83 7A 18 0F 76 ?? 48 8B 12 48 8B CF E8 ?? ?? ?? ??'
```

Aligned byte-window comparison is diagnostic, not a semantic function-matching algorithm. Real cross-version compatibility has not been tested against a second client release; relocation tests use synthetic PE images.

## REA MCP workbench

`tools/rea-workbench.mjs` starts the installed REA package through stdio MCP with project-scoped Ghidra and JDK paths. It does not change global MCP configuration or `JAVA_HOME`. Use a fresh evidence directory per session. Send JSON tool calls on stdin; full results are saved before display. `{"cancel":true}` requests cancellation, and `close_binary` closes the owned session.

Analysis tools include `snapshot-code.py` for ordinary read-only section capture, `find-anchor-xrefs.py` for raw candidate seeds, and `make-analysis-slice.py` for explicitly bounded PE slices with retained byte-range provenance. Raw seed searches are not instruction decoding or semantic proof.

## Verification status

The GUI's fixture name-change/restore flow was observed through Computer Use. Scanner identity/path invalidation and packed-file warnings were visually checked. The reviewer's two functional state findings were corrected; the design-workflow seed/QUALITY BAR artifacts were not produced, and minimum-window rendering remains unverified. See `evidence/screenshots/` and `evidence/investigation.md`.
