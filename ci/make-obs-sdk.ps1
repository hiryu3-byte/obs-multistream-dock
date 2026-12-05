# Builds a minimal "SDK" folder for compiling an OBS plugin on Windows without
# building OBS itself:
#   include/  libobs headers + obs-frontend-api.h + a generated obsconfig.h
#   lib/      import libraries generated from the official OBS release DLLs
#
# Usage: ci/make-obs-sdk.ps1 -ObsSource <obs-studio checkout> -ObsBin <OBS bin\64bit> -Out <sdk dir>
param(
    [Parameter(Mandatory)] [string] $ObsSource,
    [Parameter(Mandatory)] [string] $ObsBin,
    [Parameter(Mandatory)] [string] $Out
)
$ErrorActionPreference = 'Stop'

function Find-MsvcTool([string] $name) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $found = & $vswhere -latest -products * -find "VC\Tools\MSVC\**\bin\Hostx64\x64\$name" | Select-Object -First 1
    if (-not $found) { throw "Could not find $name" }
    return $found
}

$dumpbin = Find-MsvcTool 'dumpbin.exe'
$libexe = Find-MsvcTool 'lib.exe'

New-Item -ItemType Directory -Force -Path "$Out\include", "$Out\lib" | Out-Null

# --- Headers ---------------------------------------------------------------------
Copy-Item -Recurse -Force "$ObsSource\libobs\*" "$Out\include\"
Copy-Item -Force "$ObsSource\frontend\api\obs-frontend-api.h" "$Out\include\"
@"
#pragma once
#define OBS_RELEASE_CANDIDATE 0
#define OBS_BETA 0
"@ | Set-Content -Encoding ascii "$Out\include\obsconfig.h"

# --- Import libraries from DLL exports ----------------------------------------------
function New-ImportLib([string] $dll, [string] $name) {
    $exports = & $dumpbin /nologo /exports $dll
    $names = New-Object System.Collections.Generic.List[string]
    $inTable = $false
    foreach ($line in $exports) {
        if ($line -match '^\s+ordinal\s+hint\s+RVA\s+name') { $inTable = $true; continue }
        if (-not $inTable) { continue }
        if ($line -match '^\s+Summary') { break }
        if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+(?:[0-9A-Fa-f]{8}\s+)?([^\s=]+)') { $names.Add($Matches[1]) }
    }
    if ($names.Count -lt 10) { throw "Found only $($names.Count) exports in $dll" }
    $def = "$Out\lib\$name.def"
    @("LIBRARY $(Split-Path -Leaf $dll)", 'EXPORTS') + ($names | ForEach-Object { "    $_" }) | Set-Content -Encoding ascii $def
    & $libexe /nologo /def:$def /out:"$Out\lib\$name.lib" /machine:x64 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "lib.exe failed for $dll" }
    Write-Host "$name.lib: $($names.Count) exports from $dll"
}

New-ImportLib "$ObsBin\obs.dll" 'obs'
New-ImportLib "$ObsBin\obs-frontend-api.dll" 'obs-frontend-api'
