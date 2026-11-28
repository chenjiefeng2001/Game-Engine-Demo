<#
.SYNOPSIS
    Dedicated-runner entry point for the full interactive viewport real-process
    gates. These gates need a clean Windows desktop and are intentionally
    excluded from hosted CI (see .github/workflows/nova-ui-ci.yml).

.DESCRIPTION
    - Kills stray editor/test processes.
    - Removes the gitignored repo-root .engine-content directory so test
      fixtures resolve correctly.
    - Builds the solution in Debug, then runs the full RealProcess filter with
      NOVA_REAL_PROCESS_MODE unset (all 28+ gates, no inconclusive shortcuts).
    - Prints verbatim failures and elapsed time.

.PARAMETER Configuration
    Debug (default) or Release.

.PARAMETER Fast
    Run only the four anchor gates (NOVA_REAL_PROCESS_MODE=fast).

.PARAMETER SkipBuild
    Use an already-built binary (useful for consecutive stability rounds).
#>
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [switch]$Fast,
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

Write-Host '== viewport real-process gate runner =='
Write-Host "configuration: $Configuration"
Write-Host "mode: $(if ($Fast) { 'FastSmoke (4 anchors)' } else { 'full (all interactive gates)' })"

Write-Host '== stopping stray editor / test processes =='
Get-Process -Name 'Nova.Editor.App', 'AvaloniaEditor', 'testhost' -ErrorAction SilentlyContinue |
    Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 4

$engineContent = Join-Path $root '.engine-content'
if (Test-Path -LiteralPath $engineContent) {
    Remove-Item -LiteralPath $engineContent -Recurse -Force
    Write-Host 'removed gitignored .engine-content/'
}

if (-not $SkipBuild) {
    Write-Host '== restore + build =='
    dotnet restore Nova.sln --nologo
    if ($LASTEXITCODE -ne 0) { throw "restore failed with $LASTEXITCODE" }
    dotnet build Nova.sln -c $Configuration --no-restore --nologo -v q
    if ($LASTEXITCODE -ne 0) { throw "build failed with $LASTEXITCODE" }
}

if ($Fast) {
    $env:NOVA_REAL_PROCESS_MODE = 'fast'
    $filter = 'TestCategory=FastSmoke'
} else {
    Remove-Item Env:NOVA_REAL_PROCESS_MODE -ErrorAction SilentlyContinue
    $filter = 'FullyQualifiedName~RealProcess'
}

$log = Join-Path $env:TEMP "viewport-realprocess-$Configuration-$(Get-Date -Format yyyyMMdd-HHmmss).log"
Write-Host "== running gates (log: $log) =="
$sw = [System.Diagnostics.Stopwatch]::StartNew()
dotnet test tests/Nova.Editor.IntegrationTests/Nova.Editor.IntegrationTests.csproj `
    -c $Configuration --no-build --nologo --filter $filter 2>&1 |
    Tee-Object -FilePath $log | Out-Null
$sw.Stop()

$summary = Select-String -LiteralPath $log -Pattern 'Passed!|Failed!|  Failed |  Skipped |Error Message' |
    ForEach-Object { $_.Line }
$summary | ForEach-Object { Write-Host $_ }
Write-Host "ELAPSED=$($sw.Elapsed.ToString('hh\:mm\:ss\.f'))"

if ($summary -match 'Failed!') { exit 1 }
exit 0
