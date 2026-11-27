#!/usr/bin/env pwsh
# Repeatable local/CI checks for the managed Nova UI v0.2 slice.
$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..')
Push-Location $root
try {
    # Static UI gates run before any build: they are read-only and cheap.
    python tools/ui/check_no_emoji.py
    if ($LASTEXITCODE -ne 0) { throw 'emoji gate failed' }

    dotnet restore Nova.sln
    dotnet build Nova.sln -c Release --no-restore
    dotnet test Nova.sln -c Release --no-build --logger 'console;verbosity=minimal'
    dotnet format Nova.sln --verify-no-changes --no-restore
}
finally {
    Pop-Location
}
