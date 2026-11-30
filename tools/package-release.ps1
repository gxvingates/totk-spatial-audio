param(
    [Parameter(Mandatory = $true)]
    [string]$EdenBinDir,
    [string]$Version = "v0.1.0",
    [string]$OutDir = ""
)

$ErrorActionPreference = "Stop"

$RepoDir = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $RepoDir "dist"
}

$EdenExe = Join-Path $EdenBinDir "eden.exe"
if (-not (Test-Path $EdenExe)) {
    throw "eden.exe not found at: $EdenExe"
}

$LauncherExe = Join-Path $RepoDir "launcher\target\release\totk-spatial-launcher.exe"
if (-not (Test-Path $LauncherExe)) {
    $LauncherExe = Join-Path $EdenBinDir "totk-spatial-launcher.exe"
}
if (-not (Test-Path $LauncherExe)) {
    throw "totk-spatial-launcher.exe not found. Build it first with: cargo build --release --manifest-path launcher/Cargo.toml"
}

$PkgName = "totk-spatial-audio-$Version-win64"
$StageDir = Join-Path $OutDir $PkgName
$ZipPath = Join-Path $OutDir "$PkgName.zip"

if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null

# Core binaries & top-level files
Copy-Item $EdenExe (Join-Path $StageDir "eden.exe")
Copy-Item $LauncherExe (Join-Path $StageDir "totk-spatial-launcher.exe")
Copy-Item (Join-Path $RepoDir "setup.bat") (Join-Path $StageDir "setup.bat")
Copy-Item (Join-Path $RepoDir "README.md") (Join-Path $StageDir "README.md")
Copy-Item (Join-Path $RepoDir "LICENSE") (Join-Path $StageDir "LICENSE")

# Docs
$DocsDst = Join-Path $StageDir "docs"
New-Item -ItemType Directory -Path $DocsDst -Force | Out-Null
Copy-Item (Join-Path $RepoDir "docs\SETUP.md") (Join-Path $DocsDst "SETUP.md")
Copy-Item (Join-Path $RepoDir "docs\SOUND_CATALOG.md") (Join-Path $DocsDst "SOUND_CATALOG.md")

# Mod source copy (for setup.bat / reference)
$ModExefsDst = Join-Path $StageDir "mod\SpatialAudio\exefs"
New-Item -ItemType Directory -Path $ModExefsDst -Force | Out-Null
Copy-Item (Join-Path $RepoDir "mod\SpatialAudio\exefs\*.pchtxt") $ModExefsDst

# Pre-staged clean portable user\ directory (100% isolated from any stock Eden install)
$KeysDir = Join-Path $StageDir "user\keys"
$LoadExefsDir = Join-Path $StageDir "user\load\0100F2C0115B6000\SpatialAudio\exefs"
$ConfigDir = Join-Path $StageDir "user\config"
New-Item -ItemType Directory -Path $KeysDir, $LoadExefsDir, $ConfigDir -Force | Out-Null

Set-Content -Path (Join-Path $KeysDir "PLACE_PROD_KEYS_HERE.txt") -Encoding UTF8 -Value @(
    "Place your legally dumped Switch prod.keys file in this folder (user\keys\prod.keys).",
    "",
    "Because this 'user' folder sits next to eden.exe, Eden runs in Portable Mode and will",
    "NOT touch saves, mods, or settings from any other Switch emulator installation."
)

Copy-Item (Join-Path $RepoDir "mod\SpatialAudio\exefs\*.pchtxt") $LoadExefsDir

Set-Content -Path (Join-Path $ConfigDir "qt-config.ini") -Encoding UTF8 -Value @(
    "[Audio]",
    "output_engine\default=false",
    "output_engine=4",
    "output_device\default=true",
    "output_device=auto"
)

# Strict safety audit: ensure no keys, dumps, logs, personal configs, or debug maps leaked in
$Forbidden = Get-ChildItem -Path $StageDir -Recurse -File | Where-Object {
    $_.Extension -in @(".keys", ".xci", ".nsp", ".nca", ".map", ".pdb") -or
    $_.Name -in @("prod.keys", "title.keys", "AGENTS.md", "totk-spatial-config.json", "eden_log.txt")
}
if ($Forbidden) {
    Remove-Item $StageDir -Recurse -Force
    throw "ABORTED: Forbidden files detected in staging folder: $($Forbidden.FullName -join ', ')"
}

Compress-Archive -Path (Join-Path $StageDir "*") -DestinationPath $ZipPath -CompressionLevel Optimal
$Hash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash
$SizeMB = [math]::Round((Get-Item $ZipPath).Length / 1MB, 2)

Write-Host ""
Write-Host "Created release archive: $ZipPath ($SizeMB MB)"
Write-Host "SHA256: $Hash"
Write-Host ""
Write-Host "Files included:"
Get-ChildItem -Path $StageDir -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($StageDir.Length + 1)
    Write-Host ("  {0,-60} {1,10:N0} bytes" -f $rel, $_.Length)
}
