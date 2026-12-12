param(
    [Parameter(Mandatory = $true)][string]$Out,
    [Parameter(Mandatory = $true)][string[]]$Sources,
    [string[]]$Includes = @(),
    [string[]]$Libs = @('user32.lib', 'kernel32.lib'),
    [string[]]$Defines = @(),
    [string]$Subsystem = 'CONSOLE',
    [switch]$Dll,
    [switch]$Static
)

$ErrorActionPreference = 'Stop'

function Get-VcTools {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $path = & $vswhere -latest -products * -property installationPath 2>$null
        if ($path) {
            $tools = Join-Path $path 'VC\Tools\MSVC'
            if (Test-Path $tools) {
                $ver = Get-ChildItem $tools -Directory | Sort-Object Name -Descending | Select-Object -First 1
                if ($ver) { return $ver.FullName }
            }
        }
    }
    if ($env:VCToolsInstallDir -and (Test-Path $env:VCToolsInstallDir)) {
        return $env:VCToolsInstallDir.TrimEnd('\')
    }
    throw 'MSVC build tools not found'
}

function Get-WindowsSdk {
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'
    if (-not (Test-Path $kits)) { throw 'Windows SDK not found' }
    $ver = Get-ChildItem (Join-Path $kits 'Include') -Directory |
        Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
    if (-not $ver) { throw 'Windows SDK headers not found' }
    return @{ Root = $kits; Version = $ver.Name }
}

$vc = Get-VcTools
$sdk = Get-WindowsSdk
$sdkRoot = $sdk.Root
$sdkVer = $sdk.Version

$incDirs = @(
    "$sdkRoot\Include\$sdkVer\ucrt",
    "$sdkRoot\Include\$sdkVer\um",
    "$sdkRoot\Include\$sdkVer\shared",
    "$vc\include"
)
$libDirs = @(
    "$sdkRoot\Lib\$sdkVer\ucrt\x64",
    "$sdkRoot\Lib\$sdkVer\um\x64",
    "$vc\lib\x64"
)

$env:PATH = "$vc\bin\Hostx64\x64;$env:PATH"

$objDir = Join-Path (Split-Path -Parent $Out) 'obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

$runtime = if ($Static) { '/MT' } else { '/MD' }
$clArgs = @('/nologo', '/W4', '/permissive-', '/EHsc', '/std:c++17', '/O2', $runtime)
foreach ($d in $Defines) { $clArgs += "/D$d" }
foreach ($d in $incDirs) { $clArgs += "/I$d" }
foreach ($d in $Includes) { $clArgs += "/I$d" }
foreach ($s in $Sources) { $clArgs += $s }

$clArgs += '/link'
$clArgs += "/OUT:$Out"
$clArgs += "/SUBSYSTEM:$Subsystem"
if ($Dll) { $clArgs += '/DLL' }
foreach ($d in $libDirs) { $clArgs += "/LIBPATH:$d" }
foreach ($l in $Libs) { $clArgs += $l }

Push-Location $objDir
try {
    & cl.exe @clArgs
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}
if ($code -ne 0) { exit $code }
