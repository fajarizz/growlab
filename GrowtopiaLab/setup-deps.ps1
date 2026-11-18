$ErrorActionPreference = 'Stop'
$imguiPath = Join-Path $PSScriptRoot 'third_party\imgui'
$imguiCommit = 'c1aaac65e896a45f81f47a4d68f9959e0f86c859'
if (-not (Test-Path -LiteralPath (Join-Path $imguiPath 'imgui.cpp'))) {
    & git clone --depth 1 --branch v1.93.0 https://github.com/ocornut/imgui.git $imguiPath
    if ($LASTEXITCODE -ne 0) { throw 'Dear ImGui download failed.' }
}
$actualCommit = & git -C $imguiPath rev-parse HEAD
if ($actualCommit -ne $imguiCommit) { throw 'Dear ImGui does not match the pinned dependency commit.' }
Write-Output "Dear ImGui ready at $actualCommit"
