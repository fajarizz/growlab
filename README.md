# GrowLab

Monorepo for a local Growtopia private server and a C++ client-analysis test workbench.

| Project | Purpose | Stack |
| --- | --- | --- |
| [GrowServer](GrowServer/README.md) | Game server, login portal, and asset server | Bun, TypeScript, LibSQL, Caddy |
| [GrowtopiaLab](GrowtopiaLab/README.md) | GUI, signature rescanning, version comparison, and DLL test fixture | C++20, Win32, Direct3D 11, Dear ImGui |

The GUI/DLL name-change flow is tested against its controlled fixture. Real-client name changes remain disabled pending live avatar and update-path verification. Research status is recorded in [GrowtopiaLab/docs/RESEARCH.md](GrowtopiaLab/docs/RESEARCH.md).

## Server

Install Bun 1.4 or newer, then run:

```powershell
cd GrowServer
bun install --frozen-lockfile
bun run setup --with-caddy
bun run start:local
```

See the [server documentation](GrowServer/README.md) for the required hosts entries, local HTTPS trust, and troubleshooting. Generated configuration, certificates, game data, and the database are local files excluded from Git.

## GUI and DLL tests

On Windows x64, install Visual Studio with Desktop development with C++ and its CMake component:

```powershell
cd GrowtopiaLab
.\setup-deps.ps1
.\build.ps1
.\build\Release\GrowtopiaLabFixture.exe
```

Open `GrowtopiaLab/build/Release/GrowtopiaLab.exe` in a second terminal or from Explorer. Select the fixture, inject the adjacent `GrowtopiaName.dll`, and test applying and restoring its displayed name. `build.ps1` also runs the scanner and owned-child DLL tests.

Dear ImGui is downloaded by `setup-deps.ps1` at a pinned commit. Client installations, binary snapshots, raw runtime evidence, screenshots, analysis tools, credentials, and build outputs are not distributed in this repository. Use your own local client for client-analysis work.

## Source provenance

GrowServer is based on [StileDevs/GrowServer](https://github.com/StileDevs/GrowServer), imported at commit `fa72b9e`. Its upstream contributor attribution remains in the package metadata and README. See [THIRD_PARTY.md](THIRD_PARTY.md) for dependency provenance.
