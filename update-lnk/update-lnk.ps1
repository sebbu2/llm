#!/usr/bin/env pwsh -command

$shell = New-Object -ComObject WScript.Shell

function Convert-NwjsPath {
    param([string]$PathValue)

    if ([string]::IsNullOrWhiteSpace($PathValue)) {
        return $PathValue
    }

    # Handle Scoop shim or any nw.exe / nwjs path
    if ($PathValue -match '^[A-Za-z]:\\Users\\[^\\]+\\scoop\\shims\\nw\.exe$') {
        return 'C:\nwjs\nw.exe'
    }

    # Replace drive + nwjs* prefix (e.g., G:\nwjs, D:\nwjs-sdk-..., C:\nwjs_old) with C:\nwjs
    return ($PathValue -replace '^[A-Za-z]:\\nwjs[^\\]*', 'C:\nwjs')
}

Get-ChildItem -Directory | Where-Object { $_.Name -notlike '_*' } | ForEach-Object {
    $lnkFiles = @(Get-ChildItem -LiteralPath $_.FullName -Filter '*.lnk' -File)

    if ($lnkFiles.Count -ne 1) {
        Write-Warning "Skipping '$($_.Name)': expected 1 .lnk file, found $($lnkFiles.Count)."
        return
    }

    $shortcut = $shell.CreateShortcut($lnkFiles[0].FullName)

    # 1. Executable (TargetPath)
    if ($shortcut.TargetPath) {
        $newTarget = Convert-NwjsPath $shortcut.TargetPath
        # If it previously pointed to nw.exe (or a shim) and now points to C:\nwjs folder, ensure nw.exe
        if ($newTarget -ieq 'C:\nwjs' -and $shortcut.TargetPath -imatch 'nw\.exe$') {
            $newTarget = 'C:\nwjs\nw.exe'
        }
        $shortcut.TargetPath = $newTarget
    }

    # 2. Starting directory (WorkingDirectory)
    if ($shortcut.WorkingDirectory) {
        $shortcut.WorkingDirectory = Convert-NwjsPath $shortcut.WorkingDirectory
    }

    # 3. Icon (IconLocation is typically "C:\path\to\file.exe,0" or ",0")
    if ($shortcut.IconLocation) {
        if ($shortcut.IconLocation -match '^([^,]+)(,.*)$') {
            $iconPath = $matches[1]
            $iconIndex = $matches[2]
            $newIconPath = Convert-NwjsPath $iconPath
            if ($newIconPath -ieq 'C:\nwjs' -and $iconPath -imatch 'nw\.exe$') {
                $newIconPath = 'C:\nwjs\nw.exe'
            }
            $shortcut.IconLocation = "$newIconPath$iconIndex"
        }
        else {
            $shortcut.IconLocation = Convert-NwjsPath $shortcut.IconLocation
        }
    }

    $shortcut.Save()
    Write-Output "Updated: $($lnkFiles[0].FullName)"
}

Write-Output "done"