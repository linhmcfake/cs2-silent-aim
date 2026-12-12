param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$out = Join-Path $root 'build'

if ($Clean -and (Test-Path $out)) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force -Path $out | Out-Null

Write-Host '== silentaim.dll =='
& (Join-Path $root 'build.ps1') `
    -Out (Join-Path $out 'silentaim.dll') `
    -Sources @(
        (Join-Path $root 'src\main.cpp'),
        (Join-Path $root 'src\config.cpp')
    ) `
    -Includes @((Join-Path $root 'include')) `
    -Dll -Static `
    -Libs @('user32.lib', 'gdi32.lib', 'kernel32.lib')
if ($LASTEXITCODE -ne 0) { throw "dll build failed ($LASTEXITCODE)" }

Write-Host '== mapper.exe =='
& (Join-Path $root 'build.ps1') `
    -Out (Join-Path $out 'mapper.exe') `
    -Sources @((Join-Path $root 'injector\mapper.cpp')) `
    -Subsystem CONSOLE `
    -Libs @('advapi32.lib', 'kernel32.lib')
if ($LASTEXITCODE -ne 0) { throw "mapper build failed ($LASTEXITCODE)" }

Copy-Item (Join-Path $root 'cs2menu.json') (Join-Path $out 'cs2menu.json') -Force

Write-Host ''
Get-ChildItem $out -File | Where-Object { $_.Extension -in '.dll', '.exe', '.json' } |
    Select-Object Name, Length | Format-Table -AutoSize
Write-Host "run: .\build\mapper.exe cs2 .\build\silentaim.dll"
