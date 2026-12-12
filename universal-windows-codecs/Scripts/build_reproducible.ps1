param(
    [ValidateSet("ImageMagick", "GraphicsMagick")]
    [string]$MagickBackend = "ImageMagick"
)

$ErrorActionPreference = "Stop"

# Pin deterministic environment timestamps
$env:SOURCE_DATE_EPOCH = "1735689600"
$env:ZERO_AR_DATE = "1"

$Preset = if ($MagickBackend -eq "GraphicsMagick") { "win-x64-graphicsmagick" } else { "win-x64-imagemagick" }
Write-Host "Configuring deterministic build with preset: $Preset" -ForegroundColor Cyan

cmake --preset $Preset
cmake --build --preset $(if ($MagickBackend -eq "GraphicsMagick") { "build-graphicsmagick" } else { "build-imagemagick" })

$BuildDir = if ($MagickBackend -eq "GraphicsMagick") { "build\gm-x64" } else { "build\im-x64" }
$StageDir = "$BuildDir\msix_stage"

# Normalize all file timestamps in stage directory for deterministic MSIX hashing
Get-ChildItem -Path $StageDir -Recurse | ForEach-Object {
    $_.CreationTimeUtc = [DateTime]::Parse("2025-01-01T00:00:00Z")
    $_.LastWriteTimeUtc = [DateTime]::Parse("2025-01-01T00:00:00Z")
}

Write-Host "Build complete! Output binaries and MSIX stage located at: $StageDir" -ForegroundColor Green
Get-FileHash -Algorithm SHA256 "$StageDir\*.dll", "$StageDir\*.exe" | Format-Table -AutoSize
