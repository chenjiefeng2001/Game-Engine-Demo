<#
.SYNOPSIS
    Resolves a PE executable's imports against the DLLs the loader would use
    and reports every imported symbol the resolved DLL does not export.

.DESCRIPTION
    Used by CI to explain STATUS_ENTRYPOINT_NOT_FOUND (0xC0000139,
    PowerShell -1073741511): the file exists (ldd resolves it) but an
    imported entry point is missing, e.g. when an older system DLL wins
    over the toolchain's copy.

.PARAMETER Exe
    Path to the PE executable to inspect.

.PARAMETER Dumpbin
    Optional path to dumpbin.exe; located through vswhere when omitted.
#>
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [string]$Dumpbin
)

$ErrorActionPreference = 'Stop'
$exePath = (Resolve-Path $Exe).Path
$exeDir = Split-Path $exePath

if (-not $Dumpbin) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { Write-Host "vswhere not found"; exit 0 }
    $vs = & $vswhere -products * -latest -property installationPath | Select-Object -First 1
    $Dumpbin = (Get-ChildItem (Join-Path $vs 'VC\Tools\MSVC') -Recurse -Filter dumpbin.exe |
                Where-Object { $_.FullName -like '*Hostx64\x64*' } |
                Select-Object -First 1).FullName
}
Write-Host "dumpbin: $Dumpbin"

function Resolve-Import([string]$name) {
    foreach ($dir in @($exeDir, (Join-Path $env:SystemRoot 'System32'))) {
        $candidate = Join-Path $dir $name
        if (Test-Path $candidate) { return $candidate }
    }
    $command = Get-Command $name -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    return $null
}

$importLines = & $Dumpbin /imports $exePath
$current = $null
$imports = [ordered]@{}
foreach ($line in $importLines) {
    if ($line -match '^\s{4}(\S+\.dll)\s*$') {
        $current = $Matches[1]
        if (-not $imports.Contains($current)) {
            $imports[$current] = New-Object System.Collections.Generic.List[string]
        }
        continue
    }
    if ($current -and $line -match '^\s+[0-9A-Fa-f]+\s+([A-Za-z_?$@][^\s]*)\s*$') {
        $imports[$current].Add($Matches[1])
    }
}

$missing = @()
foreach ($dll in $imports.Keys) {
    $resolved = Resolve-Import $dll
    if (-not $resolved) {
        Write-Host "UNRESOLVED DLL: $dll"
        foreach ($entry in $imports[$dll]) { $missing += "$dll!$entry" }
        continue
    }
    $exports = @{}
    foreach ($line in (& $Dumpbin /exports $resolved)) {
        # Named exports come as `ordinal hint RVA name`; forwarded ones omit
        # the RVA: `ordinal hint name (forwarded to DLL.func)`.
        if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+(?:[0-9A-Fa-f]+\s+)?(\S+)') {
            $exports[$Matches[1]] = $true
        }
    }
    foreach ($entry in $imports[$dll]) {
        if (-not $exports.ContainsKey($entry)) {
            Write-Host "MISSING ENTRYPOINT: $dll!$entry  (resolved: $resolved)"
            $missing += "$dll!$entry"
        }
    }
}
if ($missing.Count -eq 0) {
    Write-Host "all imported entry points resolve"
    exit 0
}

# A missing entry point usually means the wrong copy of a DLL won the search
# order. Look for same-named DLLs elsewhere and report which ones export the
# missing symbols, so the workflow can point the loader at the right one.
$wanted = @{}
foreach ($item in $missing) {
    $parts = $item -split '!'
    if (-not $wanted.ContainsKey($parts[0])) { $wanted[$parts[0]] = @() }
    $wanted[$parts[0]] += $parts[1]
}
$roots = @("$env:ProgramFiles", ${env:ProgramFiles(x86)}, 'C:\vcpkg', 'C:\tools')
foreach ($dllName in $wanted.Keys) {
    foreach ($root in $roots) {
        if (-not $root -or -not (Test-Path $root)) { continue }
        Get-ChildItem -Path $root -Recurse -Filter $dllName -File -ErrorAction SilentlyContinue |
            ForEach-Object {
                $exports = @{}
                foreach ($line in (& $Dumpbin /exports $_.FullName)) {
                    if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+(?:[0-9A-Fa-f]+\s+)?(\S+)') {
                        $exports[$Matches[1]] = $true
                    }
                }
                $provides = $wanted[$dllName] | Where-Object { $exports.ContainsKey($_) }
                $version = $_.VersionInfo.FileVersion
                Write-Host "CANDIDATE: $($_.FullName) version=$version provides=$($provides -join ',')"
            }
    }
}
exit 0
