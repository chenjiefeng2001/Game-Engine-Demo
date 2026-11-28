$ErrorActionPreference = 'Stop'

$map = @{
  'docs/UI-VP6-Closure.md' = 'docs/Project-Gap-Register.md'
  'docs/UI-VP8-Closure.md' = 'docs/Project-Gap-Register.md'
  'docs/UI-VP9-Integrated-Verification-Closure.md' = 'tests/Nova.Editor.IntegrationTests'
  'docs/UI-Editor-Panel-Component-Audit.md' = 'src/Nova.UI.Core/Capabilities'
  'docs/UI-HR0-Hierarchy-Architecture-Audit.md' = 'src/Nova.UI.Core/Hierarchy'
  'docs/UI-R0-Responsive-Layout-Audit.md' = 'src/Nova.UI.Avalonia/Layout'
  'docs/UI-VP0-Viewport-Architecture-Audit.md' = 'src/Nova.Editor.Services/Viewport'
  'docs/UI-Viewport-F1-Closure-Audit.md' = 'tests/Nova.Editor.IntegrationTests'
  'docs/UI-Hierarchy-Reconstruction-Delivery-Status.md' = 'docs/Project-Gap-Register.md'
  'docs/UI-Responsive-Layout-Delivery-Status.md' = 'docs/Project-Gap-Register.md'
  'docs/UI-Viewport-Delivery-Status.md' = 'docs/Project-Gap-Register.md'
  'docs/P8-G8-4-Persistence-Audit.md' = 'tests/Nova.Editor.IntegrationTests/ScenePersistenceTests.cs'
  'docs/P8-G7-6-Persistence-History-Cold-Restart-Closure.md' = 'tests/Nova.Editor.IntegrationTests/ScenePersistenceTests.cs'
  'docs/P8-G7-7-Integrated-Closure.md' = 'tests/Nova.Editor.IntegrationTests'
  'docs/P8-G8-6-Closure.md' = 'docs/Project-Gap-Register.md'
  'docs/EC-ALIGN-Delivery-Status.md' = 'docs/Project-Gap-Register.md'
  'docs/UI-EC-Delivery-Status.md' = 'docs/Project-Gap-Register.md'
  'UI-VP6-Closure.md' = 'Project-Gap-Register.md'
  'UI-VP8-Closure.md' = 'Project-Gap-Register.md'
  'UI-VP9-Integrated-Verification-Closure.md' = 'Nova.Editor.IntegrationTests'
  'UI-Hierarchy-Reconstruction-Delivery-Status.md' = 'Project-Gap-Register.md'
  'UI-Responsive-Layout-Delivery-Status.md' = 'Project-Gap-Register.md'
  'UI-Viewport-Delivery-Status.md' = 'Project-Gap-Register.md'
  'UI-Viewport-F1-Closure-Audit.md' = 'Nova.Editor.IntegrationTests'
}

$files = git ls-files docs README.md
$changed = 0
foreach ($file in $files) {
  $path = Join-Path (Get-Location) $file
  if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
  $text = [System.IO.File]::ReadAllText($path)
  $original = $text
  foreach ($key in $map.Keys) {
    $text = $text.Replace($key, $map[$key])
  }
  if ($text -ne $original) {
    [System.IO.File]::WriteAllText($path, $text, (New-Object System.Text.UTF8Encoding($false)))
    $changed++
    Write-Host "updated $file"
  }
}
Write-Host "files changed: $changed"
