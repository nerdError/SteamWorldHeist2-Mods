<#
.SYNOPSIS
  Builds everything into dist\:
    SWH2-ModPack-<ver>\        ready folder: its contents go straight into the game folder
                               (SWH2ModLoader\ + Mods\<all mods>\ + README.txt guide)
    SWH2-ModPack-<ver>.zip     the same folder as one archive
    nexus\                     archives for Nexus Mods:
      SWH2-ModPack-<ver>.zip     main file of the loader page: loader + all mods + guide
      SWH2ModLoader-<ver>.zip    loader only (optional file), unpacks to <game>\SWH2ModLoader\
      Randomizer-<ver>.zip       unpacks to <game>\Mods\Randomizer\   (same for Turbo, Challenges, CheatMenu)
    release\                   GitHub release (.github/workflows/release.yml uploads it):
      SWH2-Setup-Loader.exe / -Coop.exe / -AllMods.exe   installers (find the game, install, apply)
      updates.json + the loader/mod archives             read by the loader's updater (SWH2.Core\Modding\Updates.cs)
  Every archive has the game folder as its root, so it works with manual "extract here" and with Vortex.
  Everything targets .NET Framework 4.8 (part of Windows 10 1903+ / 11): players install nothing else.

  -Deploy also copies SWH2ModLoader\ and Mods\ into the game folder (only adds/updates the loader and the mods;
  Backup\, profile.json and Reports\ are kept, game files are not touched until you click Apply in the loader).
  -Game takes several folders separated by ';' (e.g. a Steam and a GOG install). A folder whose game is running is
  skipped. A folder whose loader is open is skipped too, unless -RestartLoader: then that loader is closed (it saves
  its settings), updated and started again with --apply, so the new mod versions go straight into the game.
  -Apply: after copying, apply the folder's profile to the game with swh2 install (folders with a profile.json only).

  Unchanged parts are not rebuilt: the loader and each mod are cached in obj\package\<name>\ together with a hash of
  their sources (project folder, SWH2.Core, Directory.Build.props files). Same hash = reuse, dotnet is not run.
  -Rebuild ignores the cache.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\package.ps1
  powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Deploy
  powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Deploy -Game "D:\Games\SteamWorld Heist 2"
  powershell -ExecutionPolicy Bypass -File tools\package.ps1 -Deploy -RestartLoader -Game "C:\Steam\...\SteamWorld Heist 2;C:\GOG Games\SteamWorld Heist 2"
#>
param(
    [switch]$Deploy,
    [switch]$Rebuild,
    [switch]$RestartLoader,
    [switch]$Apply,
    [string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\SteamWorld Heist 2'
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root 'dist'
$cache = Join-Path $root 'obj\package'

# Keep the per-folder INDEX.md code maps (for AI assistants) current; optional, needs Python.
if (Get-Command python -ErrorAction SilentlyContinue) {
    & python (Join-Path $PSScriptRoot 'gen_code_index.py') | Out-Null
}
$mods = 'Randomizer', 'Turbo', 'Challenges', 'CheatMenu', 'MoreSlots', 'Coop', 'RemoteCoop', 'QuickStart', 'MapCoop'
# Inputs of a mod outside its own folder (they go into its source hash).
$modSources = @{
    'Coop' = @('Mods\Challenges\MissionScripts.cs')
    'RemoteCoop' = @('Mods\Challenges\MissionScripts.cs', 'Mods\Coop\CoopShared.cs', 'Mods\Coop\Lua', 'Mods\Coop\native')
    'MapCoop' = @('Mods\Coop\native\exemap.c', 'Mods\Coop\native\map_gog.h', 'Mods\Coop\native\netplay.h')
}
if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
New-Item -ItemType Directory -Force (Join-Path $dist 'nexus') | Out-Null

function Invoke-Dotnet([string[]]$dotnetArgs) {
    & dotnet @dotnetArgs
    if ($LASTEXITCODE -ne 0) { throw "dotnet $($dotnetArgs -join ' ') failed" }
}

# Hash of every source file (path + content) under the given folders/files, bin\ and obj\ excluded (and the
# generated INDEX.md files, which are never built in).
function Get-SourceHash([string[]]$paths) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $lines = foreach ($p in $paths) {
        $full = Join-Path $root $p
        $files = if (Test-Path $full -PathType Leaf) { Get-Item $full } else { Get-ChildItem $full -Recurse -File }
        foreach ($f in $files | Where-Object { $_.FullName -notmatch '\\(bin|obj)\\' -and $_.Name -ne 'INDEX.md' }) {
            $h = [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($f.FullName)))
            "$($f.FullName.Substring($root.Length)) $h"
        }
    }
    $text = ($lines | Sort-Object) -join "`n"
    [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($text))).Replace('-', '')
}

# Returns obj\package\<name>\out, rebuilding it with $build (which fills the folder passed to it) only when the
# sources changed. The hash is written last, so an interrupted build is never reused.
function Get-Cached([string]$name, [string[]]$sources, [scriptblock]$build) {
    $dir = Join-Path $cache $name
    $out = Join-Path $dir 'out'
    $hashFile = Join-Path $dir 'hash.txt'
    $hash = Get-SourceHash $sources
    if (-not $Rebuild -and (Test-Path $out) -and (Test-Path $hashFile) -and (Get-Content $hashFile -Raw).Trim() -eq $hash) {
        Write-Host "$name - unchanged, skipped"
        return $out
    }
    Write-Host "Building $name..."
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory -Force $out | Out-Null
    & $build $out | Out-Host   # keep dotnet's log out of the return value
    Set-Content $hashFile $hash
    $out
}

$common = 'SWH2.Core', 'Directory.Build.props'

function New-Zip([string]$zip, [string]$contentRoot) {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    # Not ZipFile.CreateFromDirectory: on Windows PowerShell it stores "\" separators, which breaks other unzippers and Vortex.
    $archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        $base = (Resolve-Path $contentRoot).Path.TrimEnd('\') + '\'
        foreach ($f in Get-ChildItem $contentRoot -Recurse -File) {
            $rel = $f.FullName.Substring($base.Length).Replace('\', '/')
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $rel, [System.IO.Compression.CompressionLevel]::Optimal)
        }
    } finally { $archive.Dispose() }
    if ($zip.StartsWith($dist)) { Write-Host ("  {0}  ({1:N0} KB)" -f $zip.Substring($dist.Length + 1), ((Get-Item $zip).Length / 1KB)) }
}

# ---- loader -------------------------------------------------------------------------------
[xml]$core = Get-Content (Join-Path $root 'SWH2.Core\SWH2.Core.csproj')
$loaderVersion = $core.Project.PropertyGroup.Version | Where-Object { $_ } | Select-Object -First 1
$loaderSources = $common + 'SWH2.ModLoader', 'SWH2.Cli', 'docs\NEXUS_LOADER.md', 'docs\MAKING_MODS.md'
# Staged like the game folder: SWH2ModLoader\..., Mods\PUT_MODS_HERE.txt
$loaderStage = Get-Cached 'SWH2ModLoader' $loaderSources {
    param($o)
    $loaderDir = Join-Path $o 'SWH2ModLoader'
    $publish = @('-c', 'Release', '-o', $loaderDir, '-p:DebugType=none', '-p:GenerateDocumentationFile=false')
    Invoke-Dotnet (@('publish', (Join-Path $root 'SWH2.ModLoader\SWH2.ModLoader.csproj')) + $publish)
    Invoke-Dotnet (@('publish', (Join-Path $root 'SWH2.Cli\SWH2.Cli.csproj')) + $publish)
    Copy-Item (Join-Path $root 'docs\NEXUS_LOADER.md') (Join-Path $loaderDir 'README.md')
    Copy-Item (Join-Path $root 'docs\MAKING_MODS.md') (Join-Path $loaderDir 'MAKING_MODS.md')
    New-Item -ItemType Directory -Force (Join-Path $o 'Mods') | Out-Null
    Set-Content -Encoding UTF8 (Join-Path $o 'Mods\PUT_MODS_HERE.txt') 'Each mod goes in its own folder here: Mods\<ModId>\mod.json'
}

# ---- mods ---------------------------------------------------------------------------------
$modArchives = @()
$modStages = @{}
foreach ($mod in $mods) {
    # Staged like the game folder: Mods\<mod>\...
    $extra = if ($modSources[$mod]) { $modSources[$mod] } else { @() }
    $modStage = Get-Cached $mod ($common + "Mods\$mod", 'Mods\Directory.Build.props' + $extra) {
        param($o)
        Invoke-Dotnet @('build', (Join-Path $root "Mods\$mod\$mod.csproj"), '-c', 'Release')
        $modDir = Join-Path $o "Mods\$mod"
        New-Item -ItemType Directory -Force $modDir | Out-Null
        Copy-Item (Join-Path $root "Mods\$mod\bin\Release\$mod\*") $modDir -Recurse
        if (Test-Path (Join-Path $modDir 'SWH2.Core.dll')) { throw "$mod output contains SWH2.Core.dll; the loader must provide it" }
    }
    $manifest = Get-Content (Join-Path $modStage "Mods\$mod\mod.json") -Raw | ConvertFrom-Json
    $modStages[$mod] = $modStage
    $modArchives += , @("$mod-$($manifest.version).zip", $modStage)
}

# ---- all-in-one pack: loader + every mod + guide, laid out like the game folder ------------
$packName = "SWH2-ModPack-$loaderVersion"
$pack = Join-Path $dist $packName
New-Item -ItemType Directory -Force $pack | Out-Null
Copy-Item (Join-Path $loaderStage 'SWH2ModLoader') $pack -Recurse
New-Item -ItemType Directory -Force (Join-Path $pack 'Mods') | Out-Null
foreach ($mod in $mods) { Copy-Item (Join-Path $modStages[$mod] "Mods\$mod") (Join-Path $pack 'Mods') -Recurse }
# UTF-8 with BOM so every Notepad shows the Cyrillic text correctly.
# English guide first, then Russian.
$guide = (Get-Content -Encoding UTF8 -Raw (Join-Path $root 'docs\GUIDE_EN.md')) + "`r`n`r`n" + (Get-Content -Encoding UTF8 -Raw (Join-Path $root 'docs\GUIDE_RU.md'))
[IO.File]::WriteAllText((Join-Path $pack 'README.txt'), $guide, (New-Object Text.UTF8Encoding $true))

Write-Host "Archives:"
New-Zip (Join-Path $dist "$packName.zip") $pack
New-Zip (Join-Path $dist "nexus\SWH2ModLoader-$loaderVersion.zip") $loaderStage   # optional file: loader only
# Main file of the loader's Nexus page: the whole pack (loader + every mod + guide).
Copy-Item (Join-Path $dist "$packName.zip") (Join-Path $dist "nexus\$packName.zip") -Force
Write-Host "  nexus\$packName.zip  (main file of the loader page)"
foreach ($a in $modArchives) { New-Zip (Join-Path $dist "nexus\$($a[0])") $a[1] }

# ---- GitHub release: setups (one exe per variant, payload appended) + updates.json for the loader's updater --------
# The release workflow (.github/workflows/release.yml) uploads dist\release\* to the rolling "latest-build" release.
$setupStage = Get-Cached 'Setup' ('SWH2.Setup', 'SWH2.Core\Core\GameInstall.cs', 'Directory.Build.props') {
    param($o)
    Invoke-Dotnet @('publish', (Join-Path $root 'SWH2.Setup\SWH2.Setup.csproj'), '-c', 'Release', '-o', $o, '-p:DebugType=none')
}
$release = Join-Path $dist 'release'
New-Item -ItemType Directory -Force $release | Out-Null
$utf8 = New-Object Text.UTF8Encoding $false
$variants = @(
    @{ Name = 'Loader';  Title = 'Mod loader';              Mods = @();    Enable = @();       Disable = @() },
    @{ Name = 'Coop';    Title = 'Mod loader + Co-op';      Mods = @('Coop'); Enable = @('Coop'); Disable = @('RemoteCoop') },
    @{ Name = 'AllMods'; Title = 'Mod loader + all mods';   Mods = $mods;  Enable = @();       Disable = @() }
)
$setupExe = [IO.File]::ReadAllBytes((Join-Path $setupStage 'SWH2-Setup.exe'))
Write-Host "Setups:"
foreach ($v in $variants) {
    $stage = Join-Path $cache "variant-$($v.Name)"
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force (Join-Path $stage 'Mods') | Out-Null
    Copy-Item (Join-Path $loaderStage 'SWH2ModLoader') $stage -Recurse
    foreach ($mod in $v.Mods) { Copy-Item (Join-Path $modStages[$mod] "Mods\$mod") (Join-Path $stage 'Mods') -Recurse }
    if ($v.Mods.Count -eq 0) { Copy-Item (Join-Path $loaderStage 'Mods\PUT_MODS_HERE.txt') (Join-Path $stage 'Mods') }
    if ($v.Name -eq 'AllMods') { Copy-Item (Join-Path $pack 'README.txt') $stage }
    $info = [ordered]@{ Title = $v.Title; LoaderVersion = $loaderVersion; Enable = @($v.Enable); Disable = @($v.Disable) }
    [IO.File]::WriteAllText((Join-Path $stage 'setup.json'), (ConvertTo-Json -InputObject $info -Depth 4), $utf8)
    $zip = Join-Path $cache "variant-$($v.Name).zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    New-Zip $zip $stage | Out-Null
    # exe + zip + offset of the zip (8 bytes) + "SWH2PACK" (SWH2.Setup\Payload.cs)
    $payload = [IO.File]::ReadAllBytes($zip)
    $out = Join-Path $release "SWH2-Setup-$($v.Name).exe"
    $fs = [IO.File]::Create($out)
    try {
        $fs.Write($setupExe, 0, $setupExe.Length)
        $fs.Write($payload, 0, $payload.Length)
        $trailer = [BitConverter]::GetBytes([long]$setupExe.Length) + [Text.Encoding]::ASCII.GetBytes('SWH2PACK')
        $fs.Write($trailer, 0, $trailer.Length)
    } finally { $fs.Dispose() }
    Write-Host ("  release\{0}  ({1:N0} KB)" -f (Split-Path $out -Leaf), ((Get-Item $out).Length / 1KB))
}
Copy-Item (Join-Path $dist "$packName.zip") $release
Copy-Item (Join-Path $dist "nexus\SWH2ModLoader-$loaderVersion.zip") $release
foreach ($a in $modArchives) { Copy-Item (Join-Path $dist "nexus\$($a[0])") $release }
function Get-Entry([string]$id, [string]$version, [string]$asset) {
    $hash = (Get-FileHash -Algorithm SHA256 (Join-Path $release $asset)).Hash
    [ordered]@{ id = $id; version = $version; asset = $asset; sha256 = $hash }
}
$commit = if ($env:GITHUB_SHA) { $env:GITHUB_SHA } else { (& git -C $root rev-parse HEAD 2>$null) }
$index = [ordered]@{
    commit = "$commit"
    built = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    loader = Get-Entry 'SWH2ModLoader' $loaderVersion "SWH2ModLoader-$loaderVersion.zip"
    mods = @(foreach ($a in $modArchives) {
        $m = Get-Content (Join-Path $a[1] "Mods\$(($a[0] -split '-')[0])\mod.json") -Raw | ConvertFrom-Json
        Get-Entry $m.id $m.version $a[0]
    })
}
[IO.File]::WriteAllText((Join-Path $release 'updates.json'), (ConvertTo-Json -InputObject $index -Depth 5), $utf8)
Write-Host "  release\updates.json"

# ---- optional: copy into the game folder ---------------------------------------------------
# Processes started from a file under $dir (Path is empty for processes we may not query: not ours).
function Get-ProcessesIn([string]$name, [string]$dir) {
    $prefix = (Resolve-Path $dir).Path.TrimEnd('\') + '\'
    @(Get-Process -Name $name -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) })
}

function Deploy-To([string]$dir) {
    if (-not (Test-Path (Join-Path $dir 'SteamWorld Heist 2.exe'))) { Write-Warning "Game not found in '$dir', skipped (use -Game <folder>)"; return $false }
    if ((Get-ProcessesIn 'SteamWorld Heist 2' $dir).Count -gt 0) {
        Write-Warning "The game in '$dir' is running: NOT copied there. Close the game and build again."
        return $false
    }
    $loaderExe = Join-Path $dir 'SWH2ModLoader\SWH2ModLoader.exe'
    $loaders = Get-ProcessesIn 'SWH2ModLoader' $dir
    $restart = $false
    if ($loaders.Count -gt 0) {
        if (-not $RestartLoader) {
            Write-Warning "The mod loader of '$dir' is open (its files are in use): NOT copied there. Close it and build again."
            return $false
        }
        Write-Host "Closing the mod loader of $dir..."
        foreach ($p in $loaders) { [void]$p.CloseMainWindow() }
        foreach ($p in $loaders) { [void]$p.WaitForExit(15000) }
        if ((Get-ProcessesIn 'SWH2ModLoader' $dir).Count -gt 0) {
            Write-Warning "The mod loader of '$dir' didn't close (busy applying?): NOT copied there."
            return $false
        }
        $restart = $true
    }
    Write-Host "Deploying to $dir..."
    # Loader: overwrite program files, keep Backup\, profile.json, Reports\ etc.
    Copy-Item (Join-Path $pack 'SWH2ModLoader') $dir -Recurse -Force
    foreach ($mod in $mods) {
        $target = Join-Path $dir "Mods\$mod"
        if (Test-Path $target) { Remove-Item -Recurse -Force $target }   # mod settings live in profile.json, not here
        New-Item -ItemType Directory -Force (Join-Path $dir 'Mods') | Out-Null
        Copy-Item (Join-Path $pack "Mods\$mod") (Join-Path $dir 'Mods') -Recurse
    }
    if ($restart) {
        Start-Process $loaderExe -ArgumentList '--apply' -WorkingDirectory (Split-Path $loaderExe)
        Write-Host "Deployed; the mod loader was restarted and applies the enabled mods to the game."
    } elseif ($Apply -and (Test-Path (Join-Path $dir 'SWH2ModLoader\profile.json'))) {
        Write-Host "Deployed; applying the profile to the game..."
        & (Join-Path $dir 'SWH2ModLoader\swh2.exe') install --game $dir
        if ($LASTEXITCODE -ne 0) { Write-Warning "swh2 install failed in '$dir' (exit $LASTEXITCODE)." }
    } else {
        Write-Host "Deployed. Run $loaderExe, tick mods, click 'Apply to game'."
    }
    return $true
}

if ($Deploy) {
    $deployed = 0
    foreach ($dir in $Game.Split(';') | ForEach-Object { $_.Trim() } | Where-Object { $_ }) {
        if (Deploy-To $dir) { $deployed++ }
    }
    if ($deployed -eq 0) { Write-Warning "Nothing was deployed." }
}

Write-Host ""
Write-Host "Done: $dist"
Write-Host "  $packName\   <- copy its contents into the game folder (guide: README.txt)"
