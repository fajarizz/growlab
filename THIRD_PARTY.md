# Third-party source and dependencies

## GrowServer

`GrowServer/` is imported from [StileDevs/GrowServer](https://github.com/StileDevs/GrowServer), upstream commit `fa72b9e`. Upstream declares the package license as MIT in `GrowServer/package.json`; the original author and contributor metadata are retained. `GrowServer/bun.lock` pins its dependency graph.

The original local Git metadata is preserved in `.repo-backups/GrowServer.git` on the development machine and is excluded from this repository. Both projects are tracked as normal source directories in the monorepo.

## Dear ImGui

The GUI uses [ocornut/imgui](https://github.com/ocornut/imgui), release `v1.93.0`, commit `c1aaac65e896a45f81f47a4d68f9959e0f86c859`. Run `GrowtopiaLab/setup-deps.ps1` to download the official source into the ignored `third_party/imgui/` directory. Dear ImGui's MIT license is included in that dependency's `LICENSE.txt`.

## Locally supplied software

Growtopia client installations, installers, runtime memory images, and Ghidra installations are local analysis inputs/tools. They are excluded from the repository. No ownership or redistribution license for those artifacts is asserted by this project.
