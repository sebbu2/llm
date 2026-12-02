<#
.SYNOPSIS
    Detects the game engine, engine version, QSP client target, and core libraries
    for a game installed in a specified directory.

.EXAMPLE
    .\Detect-GameEngine.ps1 -Path "D:\Games\MyGame"
#>

[CmdletBinding()]
param (
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateScript({ Test-Path $_ -PathType Container })]
    [string]$Path
)

$ErrorActionPreference = "SilentlyContinue"

# Normalize path and gather file index
$RootPath = (Resolve-Path $Path).Path
Write-Host "Scanning directory: $RootPath ..." -ForegroundColor Cyan

$AllFiles = Get-ChildItem -Path $RootPath -Recurse -File
$FileNames = @{}
$Extensions = @{}

foreach ($f in $AllFiles) {
    $lowerName = $f.Name.ToLowerInvariant()
    if (-not $FileNames.ContainsKey($lowerName)) {
        $FileNames[$lowerName] = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
    }
    $FileNames[$lowerName].Add($f)

    $ext = $f.Extension.ToLowerInvariant()
    if ($ext) {
        if (-not $Extensions.ContainsKey($ext)) {
            $Extensions[$ext] = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
        }
        $Extensions[$ext].Add($f)
    }
}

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

$DetectedEngines = [System.Collections.Generic.List[PSCustomObject]]::new()
$DetectedLibraries = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)

function Add-Engine($Name, $Version = "Unknown", $Details = "") {
    # Avoid duplicate exact entries
    if (-not ($DetectedEngines | Where-Object { $_.Engine -eq $Name -and $_.Version -eq $Version })) {
        $DetectedEngines.Add([PSCustomObject]@{
            Engine  = $Name
            Version = $Version
            Details = $Details
        })
    }
}

# ==============================================================================
# 1. ENGINE DETECTION
# ==============================================================================

# --- UNITY & RPG MAKER UNITE ---
$UnityDataDirs = Get-ChildItem -Path $RootPath -Directory -Recurse | Where-Object { $_.Name -like "*_Data" }
$IsUnity = $false
if ((Has-File "UnityPlayer.dll") -or ($UnityDataDirs.Count -gt 0 -and ((Has-File "globalgamemanagers") -or (Has-File "data.unity3d")))) {
    $IsUnity = $true
    $UnityVer = "Unknown"
    $ggm = Get-MatchedFiles "globalgamemanagers" | Select-Object -First 1
    if (-not $ggm) { $ggm = Get-MatchedFiles "mainData" | Select-Object -First 1 }
    if (-not $ggm) { $ggm = Get-MatchedFiles "data.unity3d" | Select-Object -First 1 }

    if ($ggm) {
        $head = Read-FileHeadAscii $ggm.FullName 65536
        if ($head -match '(\d+\.\d+\.\d+[abfp]\d+)') {
            $UnityVer = $Matches[1]
        }
    }
    if ($UnityVer -eq "Unknown" -and (Has-File "UnityPlayer.dll")) {
        $upDll = Get-MatchedFiles "UnityPlayer.dll" | Select-Object -First 1
        if ($upDll.VersionInfo.FileVersion) {
            $UnityVer = $upDll.VersionInfo.FileVersion.Split(' ')[0]
        }
    }

    # Check if built on top of Unity: RPG Maker Unite
    $IsUnite = $false
    foreach ($f in $AllFiles) {
        if ($f.Name -match 'RPGMaker\.Codebase' -or $f.FullName -match 'RPGMaker[/\\]Storage') {
            $IsUnite = $true
            break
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
    if (-not $TargetExe) {
        $TargetExe = $AllFiles | Where-Object { $_.Extension -eq ".exe" -and $_.Length -gt 10MB } | Select-Object -First 1
    }
    if ($TargetExe) {
        $fv = $TargetExe.VersionInfo.ProductVersion
        if ($fv -match '^(\d+\.\d+\.\d+)') {
            $UeVer = "UE " + $Matches[1]
        }
    }
    Add-Engine "Unreal Engine" $UeVer "Pak files: $($PakFiles.Count)"
}

# --- GODOT & ACTION GAME MAKER ---
$PckFiles = Get-FilesByExt ".pck"
$GodotDetected = $false
if ($PckFiles.Count -gt 0 -or (Has-File "godot.pck") -or ($AllFiles | Where-Object { $_.Name -match 'godot.*\.(exe|dll)$' })) {
    $GodotDetected = $true
    $GodotVer = "Unknown"
    $IsActionGameMaker = $false

    $pck = $PckFiles | Select-Object -First 1
    if ($pck) {
        $head = Read-FileHeadAscii $pck.FullName 65536
        # GDPC header stores major, minor, patch as 32-bit ints at offset 8, 12, 16
        try {
            $bytes = [System.IO.File]::ReadAllBytes($pck.FullName)[0..31]
            if ([System.Text.Encoding]::ASCII.GetString($bytes[0..3]) -eq "GDPC") {
                $maj = [BitConverter]::ToInt32($bytes, 8)
                $min = [BitConverter]::ToInt32($bytes, 12)
                $pat = [BitConverter]::ToInt32($bytes, 16)
                $GodotVer = "$maj.$min.$pat"
            }
        } catch {}
        if ($head -match 'ActionGameMaker' -or $head -match 'agm_core') {
            $IsActionGameMaker = $true
        }
    }

    if ($GodotVer -eq "Unknown") {
        $exe = $AllFiles | Where-Object { $_.Extension -eq ".exe" } | Select-Object -First 1
        if ($exe) {
            $head = Read-FileHeadAscii $exe.FullName 2097152
            if ($head -match 'Godot Engine v(\d+\.\d+(?:\.\d+)?)') {
                $GodotVer = $Matches[1]
            }
            if ($head -match 'ActionGameMaker') { $IsActionGameMaker = $true }
        }
    }

    if ($IsActionGameMaker) {
        Add-Engine "Action Game Maker" $GodotVer "Powered by Godot Engine $GodotVer"
    } else {
        Add-Engine "Godot Engine" $GodotVer
    }
}

# --- RPG MAKER SERIES (2000, 2003, XP, VX, VX Ace, MV, MZ, U2U, RPG) ---
# RPG Maker 2000 / 2003
if ((Has-File "RPG_RT.exe") -or (Has-File "RPG_RT.ldb") -or (Has-File "RPG_RT.lmt")) {
    $Rpg2kVer = "2000 / 2003"
    $exe = Get-MatchedFiles "RPG_RT.exe" | Select-Object -First 1
    if ($exe) {
        $fv = $exe.VersionInfo.FileVersion
        if ($fv -match '^1\.0|^1\.1') { $Rpg2kVer = "2000 ($fv)" }
        elseif ($fv -match '^1\.2|^2\.') { $Rpg2kVer = "2003 ($fv)" }
        else { $Rpg2kVer = "2000/2003 (FileVer: $fv)" }
    }
    if ((Has-File "ultimate_rt_eb.dll") -or (Has-File "dynloader.dll")) {
        $Rpg2kVer += " [DynRPG / Maniacs Patch]"
    }
    Add-Engine "RPG Maker 2000/2003" $Rpg2kVer
}

# RPG Maker XP / VX / VX Ace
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

# RPG Maker MV / MZ / U2U & Visual Novel Maker
if ((Has-File "rpg_core.js") -or (Has-File "rmmz_core.js") -or (Has-File "System.json") -or (Has-File "ScreenEffectPresets.json")) {
    # Check U2U first (2.5D voxel/JS architecture)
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

# Visual Novel Maker (Kadokawa / Degica)
if ((Has-File "vnm_core.js") -or ($AllFiles | Where-Object { $_.Name -match 'VisualNovelMaker|GS_Engine\.js' })) {
    Add-Engine "Visual Novel Maker" "NW.js / WebGL"
}

# Generic RPG / RPG Maker 95 / OHRRPGCE
if ((Has-File "RPG95.exe") -or (Has-Extension ".rpg95")) {
    Add-Engine "RPG Maker 95" "1.0"
}
if (Has-Extension ".rpg") {
    Add-Engine "OHRRPGCE / Generic RPG Engine" "Detected .rpg data archive"
}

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
# Pixel Game Maker MV (Agate / Gotcha Gotcha Games)
if ((Has-File "pgmmv.exe") -or ($AllFiles | Where-Object { $_.Name -match 'agate\.dll|libpgmmv' }) -or (Test-Path (Join-Path $RootPath "resources\data\project.json"))) {
    Add-Engine "Pixel Game Maker MV" "Cocos2d-x / Agate Runtime"
}

# GameMaker (Legacy, Studio 1.4, Studio 2 / LTS)
if ((Has-File "data.win") -or (Has-File "game.unx") -or (Has-File "game.ios") -or (Has-File "options.ini")) {
    $gmVer = "Unknown"
    $dw = Get-MatchedFiles "data.win" | Select-Object -First 1
    if ($dw) {
        try {
            $bytes = [System.IO.File]::ReadAllBytes($dw.FullName)[0..255]
            $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
            if ($ascii -match 'FORM') {
                # Bytecode version is typically stored around GEN8 chunk
                $gen8Idx = $ascii.IndexOf("GEN8")
                if ($gen8Idx -ge 0 -and ($gen8Idx + 12) -lt $bytes.Length) {
                    $bytecodeVer = $bytes[$gen8Idx + 9]
                    $gmVer = "Bytecode v$bytecodeVer " + $(if ($bytecodeVer -ge 17) { "(GameMaker Studio 2 / LTS)" } else { "(GameMaker Studio 1.x)" })
                }
            }
        } catch {}
    }
    if ($gmVer -eq "Unknown") {
        $exe = $AllFiles | Where-Object { $_.Extension -eq ".exe" } | Select-Object -First 1
        if ($exe -and $exe.VersionInfo.FileVersion) {
            $gmVer = "Runner v$($exe.VersionInfo.FileVersion)"
        }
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

# --- TWINE / SUGARCUBE / HARLOWE ---
$HtmlFiles = Get-FilesByExt ".html"
foreach ($html in $HtmlFiles) {
    # Read first 512KB to find <tw-storydata>
    $head = Read-FileHeadAscii $html.FullName 524288
    if ($head -match '<tw-storydata[^>]*>') {
        $tag = $Matches[0]
        $format = if ($tag -match 'format="([^"]+)"') { $Matches[1] } else { "Unknown Format" }
        $fmtVer = if ($tag -match 'format-version="([^"]+)"') { $Matches[1] } else { "Unknown" }
        $creator = if ($tag -match 'creator="([^"]+)"') { $Matches[1] } else { "Twine" }
        $creatorVer = if ($tag -match 'creator-version="([^"]+)"') { $Matches[1] } else { "" }

        $engineLabel = if ($format -match 'SugarCube') { "Twine (SugarCube)" }
                       elseif ($format -match 'Harlowe') { "Twine (Harlowe)" }
                       else { "Twine ($format)" }

        Add-Engine $engineLabel $fmtVer "Creator: $creator $creatorVer | File: $($html.Name)"
    }
}

# --- GLULX / INFORM 7 (.gblorb, .ulx) ---
$GlulxFiles = @(Get-FilesByExt ".gblorb") + @(Get-FilesByExt ".ulx")
if ($GlulxFiles.Count -gt 0) {
    $gFile = $GlulxFiles[0]
    $gHead = Read-FileHeadAscii $gFile.FullName 65536
    $informVer = "Glulx VM"
    if ($gHead -match 'Inform 7 build ([0-9A-Z]+)') {
        $informVer = "Inform 7 (Build $($Matches[1]))"
    } elseif ($gHead -match 'Inform (\d+\.\d+)') {
        $informVer = "Inform $($Matches[1])"
    }
    Add-Engine "Glulx / Inform 7" $informVer "Story file: $($gFile.Name)"
}

# --- QSP (QUEST SOFT PLAYER) & CLIENT COMPATIBILITY ---
$QspFiles = Get-FilesByExt ".qsp"
if ($QspFiles.Count -gt 0) {
    $QspVer = "Standard QSP"
    $ClientTargets = [System.Collections.Generic.List[string]]::new()

    # 1. Check bundled executables/runtimes in folder
    if (Has-File "qspgui.exe") {
        # Differentiate classic QSPFoundation qspgui vs qsp-video fork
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

    # 2. Inspect .qsp file content & folder assets for engine dialect / compatibility hints
    $HasWebAssets = (Has-Extension ".html") -or (Has-Extension ".css") -or (Has-Extension ".js")
    $HasVideoAssets = (Has-Extension ".mp4") -or (Has-Extension ".webm") -or (Has-Extension ".avi")

    foreach ($qf in $QspFiles) {
        $qRaw = Read-FileHeadAscii $qf.FullName 1048576
        if ($qRaw -match 'QSPGAME') {
            # Extract QSP header version string if present
            if ($qRaw -match 'QSPGAME.{0,16}?(\d+\.\d+\.\d+)') {
                $QspVer = "QSP v$($Matches[1])"
            }
        }
        # QSP files are often XOR-obfuscated (byte XOR 0xFB / -5), check both plain and de-obfuscated patterns
        if ($qRaw -match '<video|VIEW\s+[''"].*\.(mp4|webm|avi)' -or $HasVideoAssets) {
            if (-not ($ClientTargets -match 'qsp-video|qSpider')) {
                $ClientTargets.Add("qsp-video or qSpider (Uses embedded video/HTML5 media)")
            }
        }
        if ($qRaw -match 'EXEC\s*\(\s*[''"]JS:|qspider' -or $HasWebAssets) {
            if (-not ($ClientTargets -match 'qSpider')) {
                $ClientTargets.Add("qSpider / Quest Navigator (Uses HTML/CSS/JS DOM features)")
            }
        }
    }

    if ($ClientTargets.Count -eq 0) {
        $ClientTargets.Add("QSPFoundation / qspgui or Qqsp (Standard text/image QSP)")
    }

    $DetailsStr = "Recommended Client(s): " + ($ClientTargets -join " | ")
    Add-Engine "QSP (Quest Soft Player)" $QspVer $DetailsStr
}


# ==============================================================================
# 2. LIBRARIES & GRAPHICS FRAMEWORKS DETECTION
# ==============================================================================

$LibSignatures = @(
    @{ Name = "NW.js (node-webkit)";     Patterns = @('^nw\.dll$', '^nw\.exe$', '^nw_elf\.dll$', '^node\.dll$') },
    @{ Name = "Electron / Chromium CEF"; Patterns = @('^libcef\.dll$', '^chrome_elf\.dll$', '^electron\.exe$') },
    @{ Name = "SDL (Simple DirectMedia Layer)"; Patterns = @('^SDL\.dll$', '^SDL2\.dll$', '^SDL3\.dll$', '^SDL2_image\.dll$', '^SDL2_mixer\.dll$') },
    @{ Name = "SFML (Simple and Fast Multimedia Library)"; Patterns = @('^sfml-graphics.*\.dll$', '^sfml-window.*\.dll$', '^sfml-system.*\.dll$', '^sfml-audio.*\.dll$') },
    @{ Name = "OpenGL";                  Patterns = @('^opengl32\.dll$', '^libGLESv2\.dll$', '^libEGL\.dll$') },
    @{ Name = "GLEW (OpenGL Extension Wrangler)"; Patterns = @('^glew32\.dll$', '^glew64\.dll$') },
    @{ Name = "GLUT / FreeGLUT";         Patterns = @('^glut32\.dll$', '^freeglut\.dll$') },
    @{ Name = "GLFW";                    Patterns = @('^glfw3\.dll$', '^glfw\.dll$') },
    @{ Name = "OpenSceneGraph (OSG)";    Patterns = @('^osg\d*-osg\.dll$', '^osgViewer\.dll$', '^osgDB\.dll$', '^OpenThreads\.dll$') },
    @{ Name = "Castle Game Engine";      Patterns = @('^castle.*\.dll$', '^castle-engine\.exe$') },
    @{ Name = "Vulkan";                  Patterns = @('^vulkan-1\.dll$') },
    @{ Name = "DirectX / D3D";           Patterns = @('^d3d9\.dll$', '^d3d11\.dll$', '^d3d12\.dll$', '^d3dx9.*\.dll$', '^dxcompiler\.dll$') },
    @{ Name = "FMOD Audio";              Patterns = @('^fmod\.dll$', '^fmodstudio\.dll$', '^fmodex\.dll$') },
    @{ Name = "Wwise Audio";             Patterns = @('^AkSoundEngine\.dll$') },
    @{ Name = "OpenAL Audio";            Patterns = @('^OpenAL32\.dll$', '^soft_oal\.dll$') },
    @{ Name = "Bink Video";              Patterns = @('^binkw32\.dll$', '^bink2w64\.dll$') },
    @{ Name = "Qt Framework";            Patterns = @('^Qt5Core\.dll$', '^Qt6Core\.dll$', '^QtCore4\.dll$') },
    @{ Name = "Mono Runtime";            Patterns = @('^mono\.dll$', '^mono-2\.0-bdwgc\.dll$') },
    @{ Name = "Lua / LuaJIT";            Patterns = @('^lua\d*\.dll$', '^lua51\.dll$', '^luajit\.dll$') },
    @{ Name = "PhysX";                   Patterns = @('^PhysX3.*\.dll$', '^PhysX_64\.dll$') }
)

foreach ($f in $AllFiles) {
    foreach ($sig in $LibSignatures) {
        foreach ($pat in $sig.Patterns) {
            if ($f.Name -imatch $pat) {
                # Append specific DLL name/version for clarity
                $verInfo = if ($f.VersionInfo.FileVersion) { " [$($f.Name) v$($f.VersionInfo.FileVersion.Split(' ')[0])]" } else { " [$($f.Name)]" }
                [void]$DetectedLibraries.Add($sig.Name + $verInfo)
            }
        }
    }
}

# Header-only / Statically Linked Library Detection (GLM, ImGui, stb, etc.) via PE Strings
$MainExes = $AllFiles | Where-Object { $_.Extension -eq ".exe" -and $_.Length -lt 150MB } | Select-Object -First 3
foreach ($exe in $MainExes) {
    $binText = Read-FileHeadAscii $exe.FullName 4194304 # Read up to 4MB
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
}

# ==============================================================================
# 3. OUTPUT RESULTS
# ==============================================================================

Write-Host "`n==========================================" -ForegroundColor Green
Write-Host " GAME ENGINE & ARCHITECTURE REPORT" -ForegroundColor Green
Write-Host "==========================================" -ForegroundColor Green

if ($DetectedEngines.Count -gt 0) {
    $DetectedEngines | Format-Table -AutoSize
} else {
    Write-Host "No high-level commercial/scripting game engine detected (likely custom C++/C# engine)." -ForegroundColor Yellow
}

Write-Host "==========================================" -ForegroundColor Green
Write-Host " DETECTED LIBRARIES & FRAMEWORKS" -ForegroundColor Green
Write-Host "==========================================" -ForegroundColor Green

if ($DetectedLibraries.Count -gt 0) {
    $DetectedLibraries | Sort-Object | ForEach-Object { Write-Host " - $_" }
} else {
    Write-Host "No external runtime DLLs or known static signatures found." -ForegroundColor Yellow
}