#!/usr/bin/env pwsh -command

$shell = New-Object -ComObject WScript.Shell
$nwjsRoot = 'C:\nwjs'
$nwjsExe = Join-Path $nwjsRoot 'nw.exe'

# Always quote the full folder path so NW.js resolves the app folder regardless of launch context
$useFullPathArg = $true

function Convert-NwjsPath {
    param([string]$PathValue)

    if ([string]::IsNullOrWhiteSpace($PathValue)) {
        return $PathValue
    }

    # Scoop shim or any nw.exe / nwjs path
    if ($PathValue -match '^[A-Za-z]:\\Users\\[^\\]+\\scoop\\shims\\nw\.exe$') {
        return $nwjsExe
    }

    # Replace drive + nwjs* prefix (e.g., G:\nwjs, D:\nwjs-v0.xx, C:\nwjs_old) with C:\nwjs
    return ($PathValue -replace '^[A-Za-z]:\\nwjs[^\\]*', $nwjsRoot)
}

function Update-PackageHtmlEntry {
    param([string]$FolderPath)

    $packagePath = Join-Path $FolderPath 'package.json'
    if (-not (Test-Path -LiteralPath $packagePath -PathType Leaf)) {
        return
    }

    $htmFiles = @(Get-ChildItem -LiteralPath $FolderPath -Filter '*.htm*' -File)
    if ($htmFiles.Count -eq 0) {
        Write-Warning "No *.htm* file found in '$FolderPath'; skipping package.json HTML check."
        return
    }

    $latestHtml = $htmFiles | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $expectedMain = $latestHtml.Name

    $rawJson = Get-Content -LiteralPath $packagePath -Raw -Encoding UTF8
    $pkg = $rawJson | ConvertFrom-Json

    if ($pkg.PSObject.Properties.Match('main').Count -eq 0) {
        Write-Warning "No 'main' field in '$packagePath'; skipping."
        return
    }

    $currentMain = [string]$pkg.main
    # Only auto-switch when main targets an HTML file (or is empty) so JS entrypoints aren't broken
    if ([string]::IsNullOrWhiteSpace($currentMain) -or $currentMain -match '\.htm[a-z0-9]*$') {
        if ($currentMain -ne $expectedMain) {
            $pkg.main = $expectedMain
            $updatedJson = ($pkg | ConvertTo-Json -Depth 20) + [Environment]::NewLine

            # Only write if the serialized text actually differs from the file on disk
            if ($updatedJson -cne $rawJson) {
                $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
                [System.IO.File]::WriteAllText($packagePath, $updatedJson, $utf8NoBom)
                Write-Output "  Updated package.json 'main': '$currentMain' -> '$expectedMain'"
            }
        }
    }
}

Get-ChildItem -Directory | Where-Object { $_.Name -notlike '_*' } | ForEach-Object {
    $folder = $_
    $lnkFiles = @(Get-ChildItem -LiteralPath $folder.FullName -Filter '*.lnk' -File)

    if ($lnkFiles.Count -ne 1) {
        Write-Warning "Skipping '$($folder.Name)': expected 1 .lnk file, found $($lnkFiles.Count)."
        return
    }

    $lnkPath = $lnkFiles[0].FullName
    $shortcut = $shell.CreateShortcut($lnkPath)
    $changed = $false

    # 1. Executable (TargetPath)
    if ($shortcut.TargetPath) {
        $newTarget = Convert-NwjsPath $shortcut.TargetPath
        if ($newTarget -ieq $nwjsRoot -and $shortcut.TargetPath -imatch 'nw\.exe$') {
            $newTarget = $nwjsExe
        }
        if ($shortcut.TargetPath -ne $newTarget) {
            $shortcut.TargetPath = $newTarget
            $changed = $true
        }
    }

    # 2. Starting directory (WorkingDirectory)
    if ($shortcut.WorkingDirectory) {
        $newWorkDir = Convert-NwjsPath $shortcut.WorkingDirectory
        if ($shortcut.WorkingDirectory -ne $newWorkDir) {
            $shortcut.WorkingDirectory = $newWorkDir
            $changed = $true
        }
    }

    # 3. Icon (IconLocation: "<path>,<index>")
    if ($shortcut.IconLocation) {
        if ($shortcut.IconLocation -match '^([^,]+)(,.*)$') {
            $iconPath = $matches[1]
            $iconIndex = $matches[2]
            $newIconPath = Convert-NwjsPath $iconPath
            if ($newIconPath -ieq $nwjsRoot -and $iconPath -imatch 'nw\.exe$') {
                $newIconPath = $nwjsExe
            }
            $newIconLoc = "$newIconPath$iconIndex"
        }
        else {
            $newIconLoc = Convert-NwjsPath $shortcut.IconLocation
        }

        if ($shortcut.IconLocation -ne $newIconLoc) {
            $shortcut.IconLocation = $newIconLoc
            $changed = $true
        }
    }

    # 4. NW.js folder parameter (Arguments)
    $cleanFolderPath = $folder.FullName.TrimEnd('\')
    $expectedArg = if ($useFullPathArg) { '"' + $cleanFolderPath + '"' } else { '.' }
    if ($shortcut.Arguments -ne $expectedArg) {
        $shortcut.Arguments = $expectedArg
        $changed = $true
    }

    if ($changed) {
        $shortcut.Save()
        Write-Output "Updated shortcut: $lnkPath (Arguments -> $expectedArg)"
    }
    else {
        Write-Output "Unchanged shortcut: $lnkPath"
    }

    # 5. Verify package.json points to the newest *.htm* file in the folder
    Update-PackageHtmlEntry -FolderPath $folder.FullName
}

Write-Output "done"