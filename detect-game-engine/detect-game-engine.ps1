<#
.SYNOPSIS
    Detects game engines, engine versions, app wrappers/runtimes (NW.js including package.json +
    .lnk shortcuts, Electron, Tauri/WebView2, JRubyFX), QSP client targets, and graphics/audio/
    physics/media libraries—including inside single-EXE / SFX / ZIP / archive containers.

.EXAMPLE
    .\Detect-GameEngine.ps1 -Path "D:\Games\MyGame"
#>

[CmdletBinding()]
param (
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateScript({ Test-Path $_ -PathType Container })]
    [string]$Path,

    [int]$MaxArchiveExtractBytes = 67108864 # 64 MB cap per extracted container
)

$ErrorActionPreference = "SilentlyContinue"
Add-Type -AssemblyName System.IO.Compression.FileSystem

$RootPath = (Resolve-Path $Path).Path
Write-Host "Scanning directory: $RootPath ..." -ForegroundColor Cyan

# Temporary workspace for inspected embedded/SFX/ZIP containers
$TempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("GameEngineScan_" + [guid]::NewGuid().ToString("N"))
New-Item -Path $TempRoot -ItemType Directory -Force | Out-Null

$7ZipExe = @("7z.exe", "7za.exe") | ForEach-Object { Get-Command $_ -ErrorAction SilentlyContinue } | Select-Object -First 1 -ExpandProperty Source
if (-not $7ZipExe) {
    foreach ($cand in @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe")) {
        if (Test-Path $cand) { $7ZipExe = $cand; break }
    }
}

# Build fast lookup indices
$AllFiles = Get-ChildItem -Path $RootPath -Recurse -File
$FileNames = @{}
$Extensions = @{}

function Index-FileList($Files) {
    foreach ($f in $Files) {
        $lowerName = $f.Name.ToLowerInvariant()
        if (-not $FileNames.ContainsKey($lowerName)) {
            $FileNames[$lowerName] = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
        }
        if (-not ($FileNames[$lowerName] | Where-Object { $_.FullName -eq $f.FullName })) {
            $FileNames[$lowerName].Add($f)
        }

        $ext = $f.Extension.ToLowerInvariant()
        if ($ext) {
            if (-not $Extensions.ContainsKey($ext)) {
                $Extensions[$ext] = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
            }
            if (-not ($Extensions[$ext] | Where-Object { $_.FullName -eq $f.FullName })) {
                $Extensions[$ext].Add($f)
            }
        }
    }
}

Index-FileList $AllFiles

# Helper functions
function Has-File($Name) {
    return $FileNames.ContainsKey($Name.ToLowerInvariant())
}

function Get-MatchedFiles($Name) {
    $key = $Name.ToLowerInvariant()
    if ($FileNames.ContainsKey($key)) { return $FileNames[$key] }
    return @()
}

function Has-Extension($Ext) {
    $key = if ($Ext.StartsWith(".")) { $Ext.ToLowerInvariant() } else { "." + $Ext.ToLowerInvariant() }
    return $Extensions.ContainsKey($key)
}

function Get-FilesByExt($Ext) {
    $key = if ($Ext.StartsWith(".")) { $Ext.ToLowerInvariant() } else { "." + $Ext.ToLowerInvariant() }
    if ($Extensions.ContainsKey($key)) { return $Extensions[$key] }
    return @()
}

function Read-FileHeadAscii($FilePath, $MaxBytes = 262144) {
    try {
        $fs = [System.IO.File]::OpenRead($FilePath)
        $len = [Math]::Min($fs.Length, $MaxBytes)
        $buf = New-Object byte[] $len
        $read = $fs.Read($buf, 0, $len)
        $fs.Close()
        return [System.Text.Encoding]::ASCII.GetString($buf, 0, $read)
    } catch {
        return ""
    }
}

function Read-FileHeadUtf16Le($FilePath, $MaxBytes = 262144) {
    try {
        $fs = [System.IO.File]::OpenRead($FilePath)
        $len = [Math]::Min($fs.Length, $MaxBytes)
        $buf = New-Object byte[] $len
        $read = $fs.Read($buf, 0, $len)
        $fs.Close()
        return [System.Text.Encoding]::Unicode.GetString($buf, 0, $read)
    } catch {
        return ""
    }
}

function Get-ShortcutInfo($LnkPath) {
    try {
        $wsh = New-Object -ComObject WScript.Shell
        $sc = $wsh.CreateShortcut($LnkPath)
        $info = [PSCustomObject]@{
            ShortcutName = [System.IO.Path]::GetFileName($LnkPath)
            TargetPath   = $sc.TargetPath
            Arguments    = $sc.Arguments
            WorkingDir   = $sc.WorkingDirectory
            Exists       = (-not [string]::IsNullOrWhiteSpace($sc.TargetPath)) -and (Test-Path $sc.TargetPath)
        }
        [System.Runtime.InteropServices.Marshal]::ReleaseComObject($sc) | Out-Null
        [System.Runtime.InteropServices.Marshal]::ReleaseComObject($wsh) | Out-Null
        return $info
    } catch {
        return $null
    }
}

function Test-HasZipSignature($FilePath) {
    try {
        $fs = [System.IO.File]::OpenRead($FilePath)
        if ($fs.Length -lt 4) { $fs.Close(); return $false }
        $buf = New-Object byte[] 4
        [void]$fs.Read($buf, 0, 4)
        $fs.Close()
        # Local file header PK\x03\x04 or empty archive PK\x05\x06
        return ($buf[0] -eq 0x50 -and $buf[1] -eq 0x4B -and ($buf[2] -eq 0x03 -or $buf[2] -eq 0x05))
    } catch {
        return $false
    }
}

function Extract-EmbeddedZipFromExe($ExePath, $DestDir) {
    # Scans EXE for PK\x03\x04 / PK\x05\x06 (e.g., fused LOVE / Enigma / SFX / zip-appended EXEs)
    try {
        $bytes = [System.IO.File]::ReadAllBytes($ExePath)
        for ($i = 0; $i -lt ($bytes.Length - 4); $i++) {
            if ($bytes[$i] -eq 0x50 -and $bytes[$i + 1] -eq 0x4B -and $bytes[$i + 2] -eq 0x03 -and $bytes[$i + 3] -eq 0x04) {
                $sliceLen = $bytes.Length - $i
                if ($sliceLen -le $MaxArchiveExtractBytes) {
                    $tmpZip = Join-Path $TempRoot ("fused_" + [guid]::NewGuid().ToString("N") + ".zip")
                    [System.IO.File]::WriteAllBytes($tmpZip, $bytes[$i..($bytes.Length - 1)])
                    [System.IO.Compression.ZipFile]::ExtractToDirectory($tmpZip, $DestDir)
                    Remove-Item $tmpZip -Force -ErrorAction SilentlyContinue
                    return $true
                }
                break
            }
        }
    } catch {}
    return $false
}

function Expand-GameContainers($SourceFiles) {
    $extractedAny = $false
    $candidates = $SourceFiles | Where-Object {
        $_.Length -le $MaxArchiveExtractBytes -and (
            $_.Extension.ToLowerInvariant() -in ".zip", ".7z", ".rar", ".nw", ".love" -or
            ($_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Name -notmatch 'unins|vcredist|dxsetup|ndp|webview2')
        )
    } | Select-Object -First 8

    foreach ($c in $candidates) {
        $subDir = Join-Path $TempRoot ("c_" + [guid]::NewGuid().ToString("N"))
        New-Item -Path $subDir -ItemType Directory -Force | Out-Null
        $ok = $false

        if ($c.Extension.ToLowerInvariant() -in ".zip", ".nw", ".love" -or (Test-HasZipSignature $c.FullName)) {
            try {
                [System.IO.Compression.ZipFile]::ExtractToDirectory($c.FullName, $subDir)
                $ok = $true
            } catch {}
        }

        if (-not $ok -and $7ZipExe) {
            try {
                $null = & $7ZipExe x -y "-o$subDir" $c.FullName 2>$null
                if ($LASTEXITCODE -eq 0 -and (Get-ChildItem -Path $subDir -Recurse -File | Measure-Object).Count -gt 0) {
                    $ok = $true
                }
            } catch {}
        }

        if (-not $ok -and $c.Extension.ToLowerInvariant() -eq ".exe") {
            $ok = Extract-EmbeddedZipFromExe $c.FullName $subDir
        }

        if ($ok) {
            $newFiles = Get-ChildItem -Path $subDir -Recurse -File
            if ($newFiles.Count -gt 0) {
                Index-FileList $newFiles
                $script:AllFiles = @($script:AllFiles) + @($newFiles)
                $extractedAny = $true
            }
        } else {
            Remove-Item $subDir -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
    return $extractedAny
}

# Unpack ZIP / 7Z / RAR / NW / LOVE / SFX / fused-EXE containers if present
if (Expand-GameContainers $AllFiles) {
    Write-Host "Inspecting unpacked archive / SFX / fused container contents..." -ForegroundColor DarkCyan
}

$DetectedEngines   = [System.Collections.Generic.List[PSCustomObject]]::new()
$DetectedWrappers  = [System.Collections.Generic.List[PSCustomObject]]::new()
$DetectedLibraries = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)

function Add-Engine($Name, $Version = "Unknown", $Details = "") {
    if (-not ($DetectedEngines | Where-Object { $_.Engine -eq $Name -and $_.Version -eq $Version })) {
        $DetectedEngines.Add([PSCustomObject]@{
            Engine  = $Name
            Version = $Version
            Details = $Details
        })
    }
}

function Add-Wrapper($Name, $Version = "Unknown", $Details = "") {
    if (-not ($DetectedWrappers | Where-Object { $_.Runtime -eq $Name })) {
        $DetectedWrappers.Add([PSCustomObject]@{
            Runtime = $Name
            Version = $Version
            Details = $Details
        })
    }
}

# ==============================================================================
# 1. APP WRAPPER / CONTAINER RUNTIME DETECTION
# ==============================================================================

# --- NW.js (local binaries, package.json, or .lnk shortcuts) ---
$NwShortcutMatches = [System.Collections.Generic.List[PSCustomObject]]::new()
foreach ($lnk in (Get-FilesByExt ".lnk")) {
    $scInfo = Get-ShortcutInfo $lnk.FullName
    if ($scInfo) {
        $combined = "$($scInfo.TargetPath) $($scInfo.Arguments)"
        if ($combined -match '(^|[\\/])nw(\.exe)?(\s|$)|--nw-app|nwjs') {
            $NwShortcutMatches.Add($scInfo)
        }
    }
}

$HasLocalNwBinary = (Has-File "nw.dll") -or (Has-File "nw.exe") -or (Has-File "nw_elf.dll")
$HasPackageJson   = Has-File "package.json"
$HasNwShortcut    = $NwShortcutMatches.Count -gt 0

if ($HasLocalNwBinary -or $HasNwShortcut -or ($HasPackageJson -and ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -in ".html", ".htm", ".xhtml", ".js" }))) {
    $nwVer = "Unknown"
    $nwBinCandidate = $null

    $nwDll = Get-MatchedFiles "nw.dll" | Select-Object -First 1
    $nwExe = Get-MatchedFiles "nw.exe" | Select-Object -First 1
    if ($nwDll) { $nwBinCandidate = $nwDll.FullName }
    elseif ($nwExe) { $nwBinCandidate = $nwExe.FullName }
    elseif ($HasNwShortcut) {
        $targetExe = ($NwShortcutMatches | Where-Object { $_.TargetPath -match 'nw(\.exe)?$' } | Select-Object -First 1).TargetPath
        if ($targetExe -and (Test-Path $targetExe)) { $nwBinCandidate = $targetExe }
    }

    if ($nwBinCandidate) {
        $vi = (Get-Item $nwBinCandidate).VersionInfo
        if ($vi.FileVersion) { $nwVer = "Chromium $($vi.FileVersion.Split(' ')[0])" }
    }

    $pkg = Get-MatchedFiles "package.json" | Select-Object -First 1
    $pkgSummary = ""
    if ($pkg) {
        try {
            $pkgJson = Get-Content -Path $pkg.FullName -Raw | ConvertFrom-Json
            $mainEntry = if ($pkgJson.main) { $pkgJson.main } else { "none" }
            $pkgSummary = "package.json (main: $mainEntry)"
        } catch {
            $pkgSummary = "package.json present"
        }
    }

    $detailsList = [System.Collections.Generic.List[string]]::new()
    if ($pkgSummary) { $detailsList.Add($pkgSummary) }
    if ($HasNwShortcut) {
        foreach ($sc in $NwShortcutMatches) {
            $status = if ($sc.Exists) { "valid target" } else { "BROKEN target" }
            $detailsList.Add("Shortcut '$($sc.ShortcutName)' -> '$($sc.TargetPath)' [$status]")
        }
    } elseif (-not $HasLocalNwBinary) {
        $detailsList.Add("Relies on external/PATH nw runtime")
    }

    Add-Wrapper "NW.js (node-webkit)" $nwVer ($detailsList -join " | ")
}

# --- ELECTRON ---
if ((Has-File "electron.exe") -or (Has-Extension ".asar") -or ((Has-File "libcef.dll") -and (Has-File "ffmpeg.dll") -and (Has-File "resources.pak") -and -not $HasLocalNwBinary)) {
    $elVer = "Unknown"
    $asar = Get-FilesByExt ".asar" | Select-Object -First 1
    $targetBin = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Length -gt 50MB } | Select-Object -First 1
    if ($targetBin) {
        $head = Read-FileHeadAscii $targetBin.FullName 4194304
        if ($head -match 'Electron/(\d+\.\d+\.\d+)') { $elVer = $Matches[1] }
        elseif ($targetBin.VersionInfo.FileVersion) { $elVer = "Chromium $($targetBin.VersionInfo.FileVersion.Split(' ')[0])" }
    }
    Add-Wrapper "Electron" $elVer $(if ($asar) { "Archive: $($asar.Name)" } else { "Unpacked resources" })
}

# --- TAURI & MICROSOFT WEBVIEW2 ---
$HasWebView2 = (Has-File "WebView2Loader.dll") -or ($AllFiles | Where-Object { $_.Name -match 'msedgewebview2\.exe' })
$IsTauri = $false
if ($HasWebView2 -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" })) {
    $exes = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Length -lt 150MB } | Select-Object -First 4
    foreach ($exe in $exes) {
        $binAscii = Read-FileHeadAscii $exe.FullName 4194304
        if ($binAscii -match 'tauri::|__TAURI__|tauri-runtime-wry|wry::webview') {
            $IsTauri = $true
            $tauriVer = if ($binAscii -match 'tauri v(\d+\.\d+\.\d+)') { $Matches[1] } else { "Unknown" }
            Add-Wrapper "Tauri (Rust + WebView2)" $tauriVer "Executable: $($exe.Name)"
            break
        }
        if (-not $HasWebView2 -and ($binAscii -match 'WebView2Loader|CreateCoreWebView2Environment')) {
            $HasWebView2 = $true
        }
    }
}
if ($HasWebView2 -and -not $IsTauri) {
    $wvDll = Get-MatchedFiles "WebView2Loader.dll" | Select-Object -First 1
    $wvVer = if ($wvDll -and $wvDll.VersionInfo.FileVersion) { $wvDll.VersionInfo.FileVersion.Split(' ')[0] } else { "Static / System Runtime" }
    Add-Wrapper "Microsoft Edge WebView2" $wvVer "Embedded Chromium host"
}

# --- JRUBYFX / JAVA / JAVAFX ---
$JarFiles = Get-FilesByExt ".jar"
$IsJRubyFX = $false
if ($JarFiles.Count -gt 0 -or ($AllFiles | Where-Object { $_.Name -match 'jruby.*\.dll|jvm\.dll' })) {
    foreach ($jar in $JarFiles) {
        try {
            $zip = [System.IO.Compression.ZipFile]::OpenRead($jar.FullName)
            $entries = $zip.Entries | Select-Object -ExpandProperty FullName
            if ($entries -match 'jrubyfx' -or ($jar.Name -match 'jrubyfx')) {
                $IsJRubyFX = $true
                $jrfxVer = if ($jar.Name -match 'jrubyfx-(\d+\.\d+\.\d+)') { $Matches[1] } else { "Bundled in $($jar.Name)" }
                Add-Wrapper "JRubyFX (JRuby + JavaFX)" $jrfxVer "JAR: $($jar.Name)"
                $zip.Dispose()
                break
            }
            $zip.Dispose()
        } catch {}
    }
    if (-not $IsJRubyFX) {
        $rbFiles = Get-FilesByExt ".rb"
        foreach ($rb in $rbFiles) {
            $head = Read-FileHeadAscii $rb.FullName 8192
            if ($head -match "require\s+['""]jrubyfx['""]") {
                $IsJRubyFX = $true
                Add-Wrapper "JRubyFX (JRuby + JavaFX)" "Script-based" "Entry: $($rb.Name)"
                break
            }
        }
    }
}


# ==============================================================================
# 2. GAME ENGINE DETECTION
# ==============================================================================

# --- UNITY & RPG MAKER UNITE ---
$UnityDataDirs = Get-ChildItem -Path $RootPath -Directory -Recurse | Where-Object { $_.Name -like "*_Data" }
if ((Has-File "UnityPlayer.dll") -or ($UnityDataDirs.Count -gt 0 -and ((Has-File "globalgamemanagers") -or (Has-File "data.unity3d")))) {
    $UnityVer = "Unknown"
    $ggm = Get-MatchedFiles "globalgamemanagers" | Select-Object -First 1
    if (-not $ggm) { $ggm = Get-MatchedFiles "mainData" | Select-Object -First 1 }
    if (-not $ggm) { $ggm = Get-MatchedFiles "data.unity3d" | Select-Object -First 1 }

    if ($ggm) {
        $head = Read-FileHeadAscii $ggm.FullName 65536
        if ($head -match '(\d+\.\d+\.\d+[abfp]\d+)') { $UnityVer = $Matches[1] }
    }
    if ($UnityVer -eq "Unknown" -and (Has-File "UnityPlayer.dll")) {
        $upDll = Get-MatchedFiles "UnityPlayer.dll" | Select-Object -First 1
        if ($upDll.VersionInfo.FileVersion) { $UnityVer = $upDll.VersionInfo.FileVersion.Split(' ')[0] }
    }

    $IsUnite = $false
    foreach ($f in $AllFiles) {
        if ($f.Name -match 'RPGMaker\.Codebase' -or $f.FullName -match 'RPGMaker[/\\]Storage') {
            $IsUnite = $true; break
        }
    }
    if ($IsUnite) {
        Add-Engine "RPG Maker Unite" $UnityVer "Built on Unity ($UnityVer)"
    } else {
        $backend = if (Has-File "GameAssembly.dll") { "IL2CPP" } elseif (Test-Path (Join-Path $RootPath "*_Data\Managed")) { "Mono" } else { "Standard" }
        Add-Engine "Unity" $UnityVer "Scripting Backend: $backend"
    }
}

# --- UNREAL ENGINE ---
$UeExes = $AllFiles | Where-Object { $_.Name -match '-(Win64|Win32)-(Shipping|Test|Debug)\.exe$' }
$PakFiles = Get-FilesByExt ".pak"
if ($UeExes.Count -gt 0 -or ($PakFiles.Count -gt 0 -and ($AllFiles | Where-Object { $_.FullName -match '[/\\]Content[/\\]Paks' }))) {
    $UeVer = "Unknown"
    $TargetExe = $UeExes | Select-Object -First 1
    if (-not $TargetExe) { $TargetExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Length -gt 10MB } | Select-Object -First 1 }
    if ($TargetExe -and $TargetExe.VersionInfo.ProductVersion -match '^(\d+\.\d+\.\d+)') {
        $UeVer = "UE " + $Matches[1]
    }
    Add-Engine "Unreal Engine" $UeVer "Pak files: $($PakFiles.Count)"
}

# --- GODOT & ACTION GAME MAKER ---
$PckFiles = Get-FilesByExt ".pck"
if ($PckFiles.Count -gt 0 -or (Has-File "godot.pck") -or ($AllFiles | Where-Object { $_.Name -match 'godot.*\.(exe|dll)$' })) {
    $GodotVer = "Unknown"
    $IsActionGameMaker = $false
    $pck = $PckFiles | Select-Object -First 1
    if ($pck) {
        $head = Read-FileHeadAscii $pck.FullName 65536
        try {
            $bytes = [System.IO.File]::ReadAllBytes($pck.FullName)[0..31]
            if ([System.Text.Encoding]::ASCII.GetString($bytes[0..3]) -eq "GDPC") {
                $GodotVer = "$([BitConverter]::ToInt32($bytes, 8)).$([BitConverter]::ToInt32($bytes, 12)).$([BitConverter]::ToInt32($bytes, 16))"
            }
        } catch {}
        if ($head -match 'ActionGameMaker|agm_core') { $IsActionGameMaker = $true }
    }
    if ($GodotVer -eq "Unknown") {
        $exe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" } | Select-Object -First 1
        if ($exe) {
            $head = Read-FileHeadAscii $exe.FullName 2097152
            if ($head -match 'Godot Engine v(\d+\.\d+(?:\.\d+)?)') { $GodotVer = $Matches[1] }
            if ($head -match 'ActionGameMaker') { $IsActionGameMaker = $true }
        }
    }
    if ($IsActionGameMaker) {
        Add-Engine "Action Game Maker" $GodotVer "Powered by Godot Engine $GodotVer"
    } else {
        Add-Engine "Godot Engine" $GodotVer
    }
}

# --- CLICKTEAM FUSION (2.5) ---
$CtMfx = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".mfx" -or $_.Name -match '^mmfs2\.dll$' }
$CtExe = $AllFiles | Where-Object {
    $_.Extension.ToLowerInvariant() -eq ".exe" -and (
        $_.VersionInfo.CompanyName -match 'Clickteam' -or
        $_.VersionInfo.ProductName -match 'Clickteam|Multimedia Fusion' -or
        (Read-FileHeadAscii $_.FullName 1048576) -match 'Clickteam Fusion|mmfs2|CNC_Version'
    )
}
if ($CtMfx.Count -gt 0 -or $CtExe.Count -gt 0) {
    $ctVer = "Fusion 2.5"
    $firstCt = $CtExe | Select-Object -First 1
    if ($firstCt -and $firstCt.VersionInfo.ProductVersion) { $ctVer = $firstCt.VersionInfo.ProductVersion.Split(' ')[0] }
    Add-Engine "Clickteam Fusion" $ctVer "Extensions (.mfx): $($CtMfx.Count)"
}

# --- ADVENTURE GAME STUDIO (AGS) ---
if ((Has-File "acsprset.spr") -or ($AllFiles | Where-Object { $_.Name -match '^agsfnt.*\.wfn$' }) -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'Adventure Game Studio|ags_runtime' })) {
    $agsVer = "Unknown"
    $agsExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" } | Select-Object -First 1
    if ($agsExe) {
        $h = Read-FileHeadAscii $agsExe.FullName 2097152
        if ($h -match 'Adventure Game Studio v?(\d+\.\d+(?:\.\d+)?)') { $agsVer = $Matches[1] }
    }
    Add-Engine "Adventure Game Studio (AGS)" $agsVer
}

# --- LOVE (LOVE2D) & SOLAR2D ---
if ((Has-File "love.dll") -or (Has-File "conf.lua") -or ((Has-File "main.lua") -and ($AllFiles | Where-Object { $_.Name -match 'love|lua51' })) -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'LOVE-|love\.graphics' })) {
    $loveVer = "Unknown"
    $loveDll = Get-MatchedFiles "love.dll" | Select-Object -First 1
    if ($loveDll -and $loveDll.VersionInfo.FileVersion) { $loveVer = $loveDll.VersionInfo.FileVersion.Split(' ')[0] }
    else {
        $lExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" } | Select-Object -First 1
        if ($lExe -and (Read-FileHeadAscii $lExe.FullName 2097152) -match 'LOVE-(\d+\.\d+(?:\.\d+)?)') { $loveVer = $Matches[1] }
    }
    Add-Engine "LOVE (Love2D)" $loveVer "Lua 2D Framework"
}
if ((Has-Extension ".lu") -or (Has-File "CoronaCards.dll") -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'Solar2D|Corona Labs' })) {
    Add-Engine "Solar2D" "Lua Framework"
}

# --- DEFOLD ---
if ((Has-Extension ".arci") -or (Has-Extension ".arcd") -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'Defold|dmengine' })) {
    Add-Engine "Defold" "Lua / C++ Engine"
}

# --- GDEVELOP ---
if (($AllFiles | Where-Object { $_.Name -match 'gdjs-.*\.js|gdevelop' }) -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'GDevelop|gdjs' })) {
    Add-Engine "GDevelop" "GDJS / Native Runtime"
}

# --- MONOGAME / FNA / XNA ---
if ($AllFiles | Where-Object { $_.Name -match '^MonoGame\.Framework.*\.dll$' }) {
    $mgDll = $AllFiles | Where-Object { $_.Name -match '^MonoGame\.Framework.*\.dll$' } | Select-Object -First 1
    Add-Engine "MonoGame" $(if ($mgDll.VersionInfo.FileVersion) { $mgDll.VersionInfo.FileVersion.Split(' ')[0] } else { "C# Framework" })
}
if (Has-File "FNA.dll") {
    $fnaDll = Get-MatchedFiles "FNA.dll" | Select-Object -First 1
    Add-Engine "FNA" $(if ($fnaDll.VersionInfo.FileVersion) { $fnaDll.VersionInfo.FileVersion.Split(' ')[0] } else { "XNA Reimplementation" })
}
if ($AllFiles | Where-Object { $_.Name -match '^Microsoft\.Xna\.Framework.*\.dll$' }) {
    Add-Engine "Microsoft XNA" "XNA Framework"
}

# --- COCOS2D-X / COCOS CREATOR ---
if ((Has-File "libcocos2d.dll") -or ($AllFiles | Where-Object { $_.Name -match 'cocos2d-js|cc\.game' }) -or ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and (Read-FileHeadAscii $_.FullName 2097152) -match 'cocos2d-x|Cocos Creator' })) {
    Add-Engine "Cocos2d / Cocos Creator" "2D/3D Runtime"
}

# --- INK / INKLE ---
if ((Has-File "ink-engine-runtime.dll") -or ($AllFiles | Where-Object { $_.Name -match '\.ink\.json$' })) {
    Add-Engine "Ink (Inkle)" "Narrative Scripting"
}

# --- KIRIKIRI (KiriKiri 2 / KiriKiri Z / KiriKiri SDL2) ---
$Xp3Files = Get-FilesByExt ".xp3"
$KrkrPlugins = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -in ".tpm", ".dll" -and $_.Name -match '^(kr|krmovie|krflash|wuvorbis|extrans|fstat|csvParser|layerEx)' }
$KrkrExes = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and ($_.Name -match '^krkr' -or $_.VersionInfo.ProductName -match 'KIRIKIRI|吉里吉里' -or $_.VersionInfo.FileDescription -match 'KIRIKIRI|吉里吉里') }

if ($Xp3Files.Count -gt 0 -or $KrkrExes.Count -gt 0 -or (Has-File "krdevui.dll") -or (Has-File "krmovie.dll")) {
    $krVer = "Unknown"
    $krBranch = "KiriKiri"
    $targetKrExe = $KrkrExes | Select-Object -First 1
    if (-not $targetKrExe) {
        $targetKrExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Name -notmatch 'unins|config|setup' } | Select-Object -First 1
    }

    if ($targetKrExe) {
        $fv = $targetKrExe.VersionInfo.FileVersion
        $prod = "$($targetKrExe.VersionInfo.ProductName) $($targetKrExe.VersionInfo.FileDescription)"
        $binAscii = Read-FileHeadAscii $targetKrExe.FullName 2097152
        $binUtf16 = Read-FileHeadUtf16Le $targetKrExe.FullName 2097152

        if ($prod -match 'KiriKiri\s*Z|吉里吉里Z' -or $binAscii -match 'krkrz' -or $binUtf16 -match '吉里吉里Z|KiriKiri Z' -or ($fv -match '^1\.' -and $binAscii -match 'tvpwin32')) {
            $krBranch = "KiriKiri Z (krkrz)"
        } elseif ($prod -match 'KiriKiri\s*2|吉里吉里2' -or $binAscii -match 'krkr2' -or $binUtf16 -match '吉里吉里2|KiriKiri 2' -or $fv -match '^2\.') {
            $krBranch = "KiriKiri 2 (krkr2)"
        } elseif ($binAscii -match 'krkrsdl2') {
            $krBranch = "KiriKiri SDL2 (krkrsdl2)"
        }
        if ($fv) { $krVer = $fv.Split(' ')[0] }
    }
    Add-Engine $krBranch $krVer "XP3 archives: $($Xp3Files.Count) | Plugins: $($KrkrPlugins.Count)"
}

# --- TYRANOBUILDER / TYRANOSCRIPT ---
$KsFiles = Get-FilesByExt ".ks"
if ((Has-File "tyrano.js") -or ($AllFiles | Where-Object { $_.FullName -match '[/\\]tyrano[/\\]' }) -or ($KsFiles.Count -gt 0 -and (Has-File "Config.tjs"))) {
    $tyVer = "Unknown"
    $tyFile = Get-MatchedFiles "tyrano.js" | Select-Object -First 1
    if (-not $tyFile) { $tyFile = Get-MatchedFiles "Config.tjs" | Select-Object -First 1 }
    if ($tyFile) {
        $head = Read-FileHeadAscii $tyFile.FullName 16384
        if ($head -match 'version\s*[:=]\s*["'']?(\d+\.\d+(?:\.\d+)?)') { $tyVer = "v$($Matches[1])" }
    }
    $isBuilder = if ($AllFiles | Where-Object { $_.FullName -match 'data[/\\]scenario[/\\]system[/\\]_preview\.ks|tyranobuilder' }) { "TyranoBuilder (Studio GUI)" } else { "TyranoScript / TyranoBuilder" }
    Add-Engine $isBuilder $tyVer "Scenario scripts (.ks): $($KsFiles.Count)"
}

# --- WOLF RPG EDITOR ---
$WolfFiles = Get-FilesByExt ".wolf"
if ($WolfFiles.Count -gt 0 -or (Has-File "Data.wolf") -or ($AllFiles | Where-Object { $_.Name -match '^GuruGuruSMF\d+\.dll$' -and (Has-File "Game.exe") })) {
    $wolfVer = "Unknown"
    $gExe = Get-MatchedFiles "Game.exe" | Select-Object -First 1
    if ($gExe) {
        $fv = $gExe.VersionInfo.FileVersion
        $binUtf16 = Read-FileHeadUtf16Le $gExe.FullName 2097152
        if ($binUtf16 -match 'WOLF RPGエディター|WolfRPG') {
            if ($fv -match '^3\.') { $wolfVer = "v3.x ($fv)" }
            elseif ($fv -match '^2\.') { $wolfVer = "v2.x ($fv)" }
            elseif ($fv) { $wolfVer = $fv }
        }
    }
    Add-Engine "WOLF RPG Editor" $wolfVer "Archives: $($WolfFiles.Count)"
}

# --- SRPG STUDIO ---
if ((Has-File "data.dts") -or (Has-File "runtime.rts") -or (Has-Extension ".dts") -or (Has-Extension ".srpgs")) {
    $srpgVer = "Unknown"
    $dts = Get-MatchedFiles "data.dts" | Select-Object -First 1
    if ($dts) {
        $head = Read-FileHeadAscii $dts.FullName 256
        if ($head -match 'SDTS') { $srpgVer = "SDTS Archive Format" }
    }
    $gExe = Get-MatchedFiles "game.exe" | Select-Object -First 1
    if ($gExe -and $gExe.VersionInfo.FileVersion) {
        $srpgVer = "Runtime v$($gExe.VersionInfo.FileVersion.Split(' ')[0])"
    }
    Add-Engine "SRPG Studio" $srpgVer
}

# --- SMILE GAME BUILDER (SGB) ---
if ((Has-File "sgb_rpgplayer.exe") -or (Has-Extension ".sgb") -or ($AllFiles | Where-Object { $_.Name -match 'sgb_.*\.dll|SmileGameBuilder' })) {
    $sgbVer = "Unknown"
    $sgbExe = Get-MatchedFiles "sgb_rpgplayer.exe" | Select-Object -First 1
    if (-not $sgbExe) { $sgbExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" } | Select-Object -First 1 }
    if ($sgbExe -and $sgbExe.VersionInfo.FileVersion) {
        $sgbVer = $sgbExe.VersionInfo.FileVersion.Split(' ')[0]
    }
    Add-Engine "Smile Game Builder" $sgbVer "SmileBoom 3D RPG Engine"
}

# --- RPG DEVELOPER BAKIN ---
if ((Has-Extension ".bakin") -or (Has-Extension ".lyrbr") -or (Has-Extension ".defbr") -or ($AllFiles | Where-Object { $_.Name -match 'BakinPlayer|rpgbakin' })) {
    $bakinVer = "Unknown"
    $bExe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Name -notmatch 'unins|crash' } | Select-Object -First 1
    if ($bExe) {
        $fv = $bExe.VersionInfo.FileVersion
        $head = Read-FileHeadAscii $bExe.FullName 2097152
        if ($head -match 'RPG Developer Bakin.*?(\d+\.\d+\.\d+)') { $bakinVer = $Matches[1] }
        elseif ($fv) { $bakinVer = $fv.Split(' ')[0] }
    }
    Add-Engine "RPG Developer Bakin" $bakinVer
}

# --- CHOICESCRIPT ---
if (((Has-File "choicescript_stats.txt") -and (Has-File "startup.txt")) -or ((Has-File "scene.js") -and (Has-File "navigator.js") -and (Has-File "mygame.js"))) {
    $csVer = "Web / Compiled JS"
    $sceneJs = Get-MatchedFiles "scene.js" | Select-Object -First 1
    if ($sceneJs) {
        $head = Read-FileHeadAscii $sceneJs.FullName 8192
        if ($head -match 'ChoiceScript') { $csVer = "ChoiceScript Runtime" }
    }
    Add-Engine "ChoiceScript" $csVer
}

# --- RPG MAKER SERIES (2000, 2003, XP, VX, VX Ace, MV, MZ, U2U, RPG) ---
if ((Has-File "RPG_RT.exe") -or (Has-File "RPG_RT.ldb") -or (Has-File "RPG_RT.lmt")) {
    $Rpg2kVer = "2000 / 2003"
    $exe = Get-MatchedFiles "RPG_RT.exe" | Select-Object -First 1
    if ($exe) {
        $fv = $exe.VersionInfo.FileVersion
        if ($fv -match '^1\.0|^1\.1') { $Rpg2kVer = "2000 ($fv)" }
        elseif ($fv -match '^1\.2|^2\.') { $Rpg2kVer = "2003 ($fv)" }
        else { $Rpg2kVer = "2000/2003 (FileVer: $fv)" }
    }
    if ((Has-File "ultimate_rt_eb.dll") -or (Has-File "dynloader.dll")) { $Rpg2kVer += " [DynRPG / Maniacs Patch]" }
    Add-Engine "RPG Maker 2000/2003" $Rpg2kVer
}
if ((Has-Extension ".rgssad") -or (Has-Extension ".rxdata") -or ($AllFiles | Where-Object { $_.Name -match '^RGSS1\d+\.dll$' })) {
    $dll = $AllFiles | Where-Object { $_.Name -match '^RGSS1\d+\.dll$' } | Select-Object -First 1
    Add-Engine "RPG Maker XP" $(if ($dll) { $dll.VersionInfo.FileVersion } else { "RGSS1" })
}
if ((Has-Extension ".rgss2a") -or (Has-Extension ".rvdata") -or ($AllFiles | Where-Object { $_.Name -match '^RGSS2\d+\.dll$' })) {
    $dll = $AllFiles | Where-Object { $_.Name -match '^RGSS2\d+\.dll$' } | Select-Object -First 1
    Add-Engine "RPG Maker VX" $(if ($dll) { $dll.VersionInfo.FileVersion } else { "RGSS2" })
}
if ((Has-Extension ".rgss3a") -or (Has-Extension ".rvdata2") -or ($AllFiles | Where-Object { $_.Name -match '^RGSS3\d+\.dll$' })) {
    $dll = $AllFiles | Where-Object { $_.Name -match '^RGSS3\d+\.dll$' } | Select-Object -First 1
    Add-Engine "RPG Maker VX Ace" $(if ($dll) { $dll.VersionInfo.FileVersion } else { "RGSS3" })
}
if ((Has-File "rpg_core.js") -or (Has-File "rmmz_core.js") -or (Has-File "ScreenEffectPresets.json")) {
    if ((Has-File "ScreenEffectPresets.json") -or ($AllFiles | Where-Object { $_.Name -match 'rmu2u|u2u_core' })) {
        Add-Engine "RPG Maker U2U" "2.5D JS Runtime"
    }
    elseif (Has-File "rmmz_core.js") {
        $mzFile = Get-MatchedFiles "rmmz_core.js" | Select-Object -First 1
        $content = Read-FileHeadAscii $mzFile.FullName 4096
        $ver = if ($content -match 'Utils\.RPGMAKER_VERSION\s*=\s*["'']([^"'']+)["'']') { $Matches[1] } else { "Unknown" }
        Add-Engine "RPG Maker MZ" $ver
    }
    elseif (Has-File "rpg_core.js") {
        $mvFile = Get-MatchedFiles "rpg_core.js" | Select-Object -First 1
        $content = Read-FileHeadAscii $mvFile.FullName 4096
        $ver = if ($content -match 'Utils\.RPGMAKER_VERSION\s*=\s*["'']([^"'']+)["'']') { $Matches[1] } else { "Unknown" }
        Add-Engine "RPG Maker MV" $ver
    }
}
if ((Has-File "vnm_core.js") -or ($AllFiles | Where-Object { $_.Name -match 'VisualNovelMaker|GS_Engine\.js' })) {
    Add-Engine "Visual Novel Maker" "NW.js / WebGL"
}
if ((Has-File "RPG95.exe") -or (Has-Extension ".rpg95")) { Add-Engine "RPG Maker 95" "1.0" }
if (Has-Extension ".rpg") { Add-Engine "OHRRPGCE / Generic RPG Engine" "Detected .rpg data archive" }

# --- RPG PAPER MAKER ---
if (($AllFiles | Where-Object { $_.Name -match 'DatasSystem\.js|DatasGame\.js|RPGPaperMaker' }) -or (Test-Path (Join-Path $RootPath "Content\Datas\System.json"))) {
    $rpmFile = $AllFiles | Where-Object { $_.Name -match 'DatasSystem\.js|main\.js' } | Select-Object -First 1
    $rpmVer = "Unknown"
    if ($rpmFile) {
        $head = Read-FileHeadAscii $rpmFile.FullName 8192
        if ($head -match 'RPG Paper Maker.*?(\d+\.\d+\.\d+)') { $rpmVer = $Matches[1] }
    }
    Add-Engine "RPG Paper Maker" $rpmVer
}

# --- GAMEMAKER & PIXEL GAME MAKER MV ---
if ((Has-File "pgmmv.exe") -or ($AllFiles | Where-Object { $_.Name -match 'agate\.dll|libpgmmv' }) -or (Test-Path (Join-Path $RootPath "resources\data\project.json"))) {
    Add-Engine "Pixel Game Maker MV" "Cocos2d-x / Agate Runtime"
}
if ((Has-File "data.win") -or (Has-File "game.unx") -or (Has-File "game.ios") -or (Has-File "options.ini")) {
    $gmVer = "Unknown"
    $dw = Get-MatchedFiles "data.win" | Select-Object -First 1
    if ($dw) {
        try {
            $bytes = [System.IO.File]::ReadAllBytes($dw.FullName)[0..255]
            $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
            if ($ascii -match 'FORM') {
                $gen8Idx = $ascii.IndexOf("GEN8")
                if ($gen8Idx -ge 0 -and ($gen8Idx + 12) -lt $bytes.Length) {
                    $bytecodeVer = $bytes[$gen8Idx + 9]
                    $gmVer = "Bytecode v$bytecodeVer " + $(if ($bytecodeVer -ge 17) { "(GameMaker Studio 2 / LTS)" } else { "(GameMaker Studio 1.x)" })
                }
            }
        } catch {}
    }
    if ($gmVer -eq "Unknown") {
        $exe = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" } | Select-Object -First 1
        if ($exe -and $exe.VersionInfo.FileVersion) { $gmVer = "Runner v$($exe.VersionInfo.FileVersion)" }
    }
    Add-Engine "GameMaker" $gmVer
}

# --- REN'PY ---
if ((Has-Extension ".rpa") -or (Has-Extension ".rpyc") -or (Test-Path (Join-Path $RootPath "renpy"))) {
    $renpyVer = "Unknown"
    $initPy = $AllFiles | Where-Object { $_.Name -eq "__init__.py" -and $_.FullName -match '[/\\]renpy[/\\]' } | Select-Object -First 1
    if ($initPy) {
        $content = Read-FileHeadAscii $initPy.FullName 16384
        if ($content -match 'version_tuple\s*=\s*\((\d+),\s*(\d+),\s*(\d+)') {
            $renpyVer = "$($Matches[1]).$($Matches[2]).$($Matches[3])"
        }
    }
    if ($renpyVer -eq "Unknown" -and (Has-File "renpy.exe")) {
        $rExe = Get-MatchedFiles "renpy.exe" | Select-Object -First 1
        if ($rExe.VersionInfo.ProductVersion) { $renpyVer = $rExe.VersionInfo.ProductVersion }
    }
    Add-Engine "Ren'Py" $renpyVer
}

# --- TWINE / SUGARCUBE / HARLOWE (.html, .htm, .xhtml) ---
$WebStoryFiles = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
foreach ($ext in @(".html", ".htm", ".xhtml")) {
    foreach ($wf in (Get-FilesByExt $ext)) {
        [void]$WebStoryFiles.Add($wf)
    }
}
$pkgObj = Get-MatchedFiles "package.json" | Select-Object -First 1
if ($pkgObj) {
    try {
        $pkgData = Get-Content -Path $pkgObj.FullName -Raw | ConvertFrom-Json
        if ($pkgData.main) {
            $mainCandidate = Join-Path $RootPath $pkgData.main
            if (Test-Path $mainCandidate -PathType Leaf) {
                $mainItem = Get-Item $mainCandidate
                $WebStoryFiles.Remove($mainItem) | Out-Null
                $WebStoryFiles.Insert(0, $mainItem)
            }
        }
    } catch {}
}
foreach ($html in $WebStoryFiles) {
    $sample = Read-FileHeadAscii $html.FullName 2097152
    $tag = ""
    if ($sample -match '<tw-storydata\b[^>]*>') { $tag = $Matches[0] }
    $format = if ($tag -match 'format\s*=\s*["'']([^"''>]+)["'']') { $Matches[1] } else { "" }
    $fmtVer = if ($tag -match 'format-version\s*=\s*["'']([^"''>]+)["'']') { $Matches[1] } else { "Unknown" }
    $creator = if ($tag -match 'creator\s*=\s*["'']([^"''>]+)["'']') { $Matches[1] } else { "Twine" }
    $creatorVer = if ($tag -match 'creator-version\s*=\s*["'']([^"''>]+)["'']') { $Matches[1] } else { "" }

    if (-not $format) {
        if ($sample -match 'SugarCube') { $format = "SugarCube" }
        elseif ($sample -match 'Harlowe') { $format = "Harlowe" }
        elseif ($tag) { $format = "Unknown Format" }
    }
    if ($format) {
        $engineLabel = if ($format -match 'SugarCube') { "Twine (SugarCube)" }
                       elseif ($format -match 'Harlowe') { "Twine (Harlowe)" }
                       else { "Twine ($format)" }
        Add-Engine $engineLabel $fmtVer "Creator: $creator $creatorVer | File: $($html.Name)"
        break
    }
}

# --- GLULX / INFORM 7 ---
$GlulxFiles = @(Get-FilesByExt ".gblorb") + @(Get-FilesByExt ".ulx")
if ($GlulxFiles.Count -gt 0) {
    $gFile = $GlulxFiles[0]
    $gHead = Read-FileHeadAscii $gFile.FullName 65536
    $informVer = "Glulx VM"
    if ($gHead -match 'Inform 7 build ([0-9A-Z]+)') { $informVer = "Inform 7 (Build $($Matches[1]))" }
    elseif ($gHead -match 'Inform (\d+\.\d+)') { $informVer = "Inform $($Matches[1])" }
    Add-Engine "Glulx / Inform 7" $informVer "Story file: $($gFile.Name)"
}

# --- QSP (QUEST SOFT PLAYER) ---
$QspFiles = Get-FilesByExt ".qsp"
if ($QspFiles.Count -gt 0) {
    $QspVer = "Standard QSP"
    $ClientTargets = [System.Collections.Generic.List[string]]::new()

    if (Has-File "qspgui.exe") {
        $qgui = Get-MatchedFiles "qspgui.exe" | Select-Object -First 1
        $qguiHead = Read-FileHeadAscii $qgui.FullName 524288
        if ($qguiHead -match 'libvlc|avcodec|qsp-video|mpv' -or (Has-File "libvlc.dll")) {
            $ClientTargets.Add("qsp-video (Bundled video-enabled fork)")
        } else {
            $ClientTargets.Add("QSPFoundation / qspgui (Classic)")
        }
    }
    if ($AllFiles | Where-Object { $_.Name -match '^qqsp(\.exe)?$' }) {
        $ClientTargets.Add("Qqsp (Qt-based player)")
    }
    if ((Has-File "qspider.html") -or (Has-File "qsp-wasm-engine.wasm") -or ($AllFiles | Where-Object { $_.Name -match 'qspider' })) {
        $ClientTargets.Add("qSpider (Web/WASM HTML5 player)")
    }

    $HasWebAssets = (Has-Extension ".html") -or (Has-Extension ".htm") -or (Has-Extension ".css") -or (Has-Extension ".js")
    $HasVideoAssets = (Has-Extension ".mp4") -or (Has-Extension ".webm") -or (Has-Extension ".avi")

    foreach ($qf in $QspFiles) {
        $qRaw = Read-FileHeadAscii $qf.FullName 1048576
        if ($qRaw -match 'QSPGAME.{0,16}?(\d+\.\d+\.\d+)') { $QspVer = "QSP v$($Matches[1])" }
        if ($qRaw -match '<video|VIEW\s+[''"].*\.(mp4|webm|avi)' -or $HasVideoAssets) {
            if (-not ($ClientTargets -match 'qsp-video|qSpider')) { $ClientTargets.Add("qsp-video or qSpider (Uses embedded video/HTML5 media)") }
        }
        if ($qRaw -match 'EXEC\s*\(\s*[''"]JS:|qspider' -or $HasWebAssets) {
            if (-not ($ClientTargets -match 'qSpider')) { $ClientTargets.Add("qSpider / Quest Navigator (Uses HTML/CSS/JS DOM features)") }
        }
    }
    if ($ClientTargets.Count -eq 0) { $ClientTargets.Add("QSPFoundation / qspgui or Qqsp (Standard text/image QSP)") }
    Add-Engine "QSP (Quest Soft Player)" $QspVer ("Recommended Client(s): " + ($ClientTargets -join " | "))
}


# ==============================================================================
# 3. LIBRARIES & GRAPHICS/AUDIO/PHYSICS/MEDIA FRAMEWORKS DETECTION
# ==============================================================================

$LibSignatures = @(
    @{ Name = "NW.js (node-webkit)";     Patterns = @('^nw\.dll$', '^nw\.exe$', '^nw_elf\.dll$', '^node\.dll$') },
    @{ Name = "Electron / Chromium CEF"; Patterns = @('^libcef\.dll$', '^chrome_elf\.dll$', '^electron\.exe$') },
    @{ Name = "Microsoft WebView2";      Patterns = @('^WebView2Loader\.dll$') },
    @{ Name = "SDL (Simple DirectMedia Layer)"; Patterns = @('^SDL\.dll$', '^SDL2\.dll$', '^SDL3\.dll$', '^SDL2_image\.dll$', '^SDL2_mixer\.dll$', '^SDL2_ttf\.dll$') },
    @{ Name = "SFML (Simple and Fast Multimedia Library)"; Patterns = @('^sfml-graphics.*\.dll$', '^sfml-window.*\.dll$', '^sfml-system.*\.dll$', '^sfml-audio.*\.dll$') },
    @{ Name = "raylib";                  Patterns = @('^raylib\.dll$') },
    @{ Name = "OGRE (3D Engine)";        Patterns = @('^OgreMain.*\.dll$', '^RenderSystem_.*\.dll$') },
    @{ Name = "Irrlicht Engine";         Patterns = @('^Irrlicht\.dll$') },
    @{ Name = "ANGLE (GLES/EGL)";        Patterns = @('^libGLESv2\.dll$', '^libEGL\.dll$') },
    @{ Name = "OpenGL";                  Patterns = @('^opengl32\.dll$') },
    @{ Name = "GLEW (OpenGL Extension Wrangler)"; Patterns = @('^glew32\.dll$', '^glew64\.dll$') },
    @{ Name = "GLUT / FreeGLUT";         Patterns = @('^glut32\.dll$', '^freeglut\.dll$') },
    @{ Name = "GLFW";                    Patterns = @('^glfw3\.dll$', '^glfw\.dll$') },
    @{ Name = "OpenSceneGraph (OSG)";    Patterns = @('^osg\d*-osg\.dll$', '^osgViewer\.dll$', '^osgDB\.dll$', '^OpenThreads\.dll$') },
    @{ Name = "Castle Game Engine";      Patterns = @('^castle.*\.dll$', '^castle-engine\.exe$') },
    @{ Name = "Vulkan";                  Patterns = @('^vulkan-1\.dll$') },
    @{ Name = "DirectX / D3D";           Patterns = @('^d3d9\.dll$', '^d3d11\.dll$', '^d3d12\.dll$', '^d3dx9.*\.dll$', '^dxcompiler\.dll$', '^xaudio2_.*\.dll$') },
    @{ Name = "FMOD Audio";              Patterns = @('^fmod\.dll$', '^fmodstudio\.dll$', '^fmodex\.dll$') },
    @{ Name = "Wwise Audio";             Patterns = @('^AkSoundEngine\.dll$') },
    @{ Name = "OpenAL Audio";            Patterns = @('^OpenAL32\.dll$', '^soft_oal\.dll$') },
    @{ Name = "BASS Audio";              Patterns = @('^bass\.dll$', '^bass_.*\.dll$') },
    @{ Name = "FFmpeg / LibAV";          Patterns = @('^ffmpeg\.exe$', '^avcodec.*\.dll$', '^avformat.*\.dll$', '^avutil.*\.dll$') },
    @{ Name = "libVLC";                  Patterns = @('^libvlc\.dll$', '^libvlccore\.dll$') },
    @{ Name = "Bink Video";              Patterns = @('^binkw32\.dll$', '^bink2w64\.dll$') },
    @{ Name = "Qt Framework";            Patterns = @('^Qt5Core\.dll$', '^Qt6Core\.dll$', '^QtCore4\.dll$') },
    @{ Name = "Mono / .NET Runtime";     Patterns = @('^mono\.dll$', '^mono-2\.0-bdwgc\.dll$', '^coreclr\.dll$') },
    @{ Name = "JRuby / JVM Runtime";     Patterns = @('^jruby.*\.dll$', '^jvm\.dll$') },
    @{ Name = "Lua / LuaJIT";            Patterns = @('^lua\d*\.dll$', '^lua51\.dll$', '^luajit\.dll$') },
    @{ Name = "PhysX";                   Patterns = @('^PhysX3.*\.dll$', '^PhysX_64\.dll$') },
    @{ Name = "GuruGuruSMF (MIDI Audio)"; Patterns = @('^GuruGuruSMF\d+\.dll$') }
)

foreach ($f in $AllFiles) {
    foreach ($sig in $LibSignatures) {
        foreach ($pat in $sig.Patterns) {
            if ($f.Name -imatch $pat) {
                $verInfo = if ($f.VersionInfo.FileVersion) { " [$($f.Name) v$($f.VersionInfo.FileVersion.Split(' ')[0])]" } else { " [$($f.Name)]" }
                [void]$DetectedLibraries.Add($sig.Name + $verInfo)
            }
        }
    }
}

$MainExes = $AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -eq ".exe" -and $_.Length -lt 150MB } | Select-Object -First 4
foreach ($exe in $MainExes) {
    $binText = Read-FileHeadAscii $exe.FullName 4194304
    if ($binText -match 'glm::detail|glm::vec[234]|glm::mat[234]') {
        [void]$DetectedLibraries.Add("GLM (OpenGL Mathematics - statically linked in $($exe.Name))")
    }
    if ($binText -match 'Dear ImGui|imgui_impl_') {
        [void]$DetectedLibraries.Add("Dear ImGui (statically linked in $($exe.Name))")
    }
    if ($binText -match 'CastleGameEngine|TCastleScene') {
        [void]$DetectedLibraries.Add("Castle Game Engine (compiled in $($exe.Name))")
    }
    if ($binText -match 'osg::Node|OpenSceneGraph') {
        [void]$DetectedLibraries.Add("OpenSceneGraph (compiled in $($exe.Name))")
    }
    if ($binText -match 'raylib\.h|InitWindow\(|BeginDrawing\(') {
        [void]$DetectedLibraries.Add("raylib (statically linked in $($exe.Name))")
    }
    if ($binText -match 'b2World|Box2D') {
        [void]$DetectedLibraries.Add("Box2D Physics (statically linked in $($exe.Name))")
    }
    if ($binText -match 'btCollisionWorld|BulletDynamics') {
        [void]$DetectedLibraries.Add("Bullet Physics (statically linked in $($exe.Name))")
    }
    if ($binText -match 'JPH::PhysicsSystem|Jolt') {
        [void]$DetectedLibraries.Add("Jolt Physics (statically linked in $($exe.Name))")
    }
    if ($binText -match 'bgfx::init|bgfx') {
        [void]$DetectedLibraries.Add("bgfx Rendering Library (statically linked in $($exe.Name))")
    }
    if ($binText -match 'GFx::Movie|Scaleform') {
        [void]$DetectedLibraries.Add("Scaleform GFx UI (compiled in $($exe.Name))")
    }
}

# Web/JS graphics engines inside HTML/HTM/XHTML/JS bundles
foreach ($wf in ($AllFiles | Where-Object { $_.Extension.ToLowerInvariant() -in ".html", ".htm", ".xhtml", ".js" } | Select-Object -First 15)) {
    $wText = Read-FileHeadAscii $wf.FullName 1048576
    if ($wText -match 'THREE\.WebGLRenderer|three\.module\.js') {
        [void]$DetectedLibraries.Add("Three.js (WebGL in $($wf.Name))")
    }
    if ($wText -match 'BABYLON\.Engine|babylon\.js') {
        [void]$DetectedLibraries.Add("Babylon.js (WebGL/WebGPU in $($wf.Name))")
    }
    if ($wText -match 'Phaser\.Game|phaser\.min\.js') {
        [void]$DetectedLibraries.Add("Phaser (HTML5 2D Engine in $($wf.Name))")
    }
}

# Cleanup temporary extraction directory
if (Test-Path $TempRoot) {
    Remove-Item $TempRoot -Recurse -Force -ErrorAction SilentlyContinue
}

# ==============================================================================
# 4. OUTPUT RESULTS
# ==============================================================================

Write-Host "`n==========================================" -ForegroundColor Green
Write-Host " GAME ENGINE REPORT" -ForegroundColor Green
Write-Host "==========================================" -ForegroundColor Green

if ($DetectedEngines.Count -gt 0) {
    $DetectedEngines | Format-Table -AutoSize
} elseif ($DetectedWrappers.Count -gt 0) {
    Write-Host "Standalone Web/Desktop App Game (No separate third-party game engine layer; see App Container below)." -ForegroundColor Cyan
} else {
    Write-Host "No known commercial/scripting game engine detected (likely custom C++/C#/Rust engine)." -ForegroundColor Yellow
}

if ($DetectedWrappers.Count -gt 0) {
    Write-Host "==========================================" -ForegroundColor Green
    Write-Host " APP CONTAINER / RUNTIME WRAPPER" -ForegroundColor Green
    Write-Host "==========================================" -ForegroundColor Green
    $DetectedWrappers | Format-Table -AutoSize
}

Write-Host "==========================================" -ForegroundColor Green
Write-Host " DETECTED LIBRARIES & FRAMEWORKS" -ForegroundColor Green
Write-Host "==========================================" -ForegroundColor Green

if ($DetectedLibraries.Count -gt 0) {
    $DetectedLibraries | Sort-Object | ForEach-Object { Write-Host " - $_" }
} else {
    Write-Host "No external runtime DLLs or known static signatures found." -ForegroundColor Yellow
}