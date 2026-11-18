param(
    [Parameter(Mandatory)][int]$TargetProcessId,
    [Parameter(Mandatory)][string]$ExpectedExecutable
)
$ErrorActionPreference = 'Stop'
$processInfo = Get-CimInstance Win32_Process -Filter "ProcessId=$TargetProcessId"
if (-not $processInfo) { exit 0 }
if ($processInfo.Name -ne 'Growtopia.exe' -or
    -not [string]::Equals($processInfo.ExecutablePath, $ExpectedExecutable, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The selected PID is not the expected Growtopia executable; no process was stopped.'
}
Stop-Process -Id $TargetProcessId -Force -ErrorAction Stop
exit 0
