# Mousiki installer: current user only, no admin rights needed.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # makes downloads much faster on PowerShell 5.1
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$dest = Join-Path $env:LOCALAPPDATA 'Programs\Mousiki'
$tmp  = Join-Path $env:TEMP 'mousiki-setup'

function Get-Checked($base, $name, $sums) {
    $file = Join-Path $tmp $name
    Invoke-WebRequest "$base/$name" -OutFile $file -UseBasicParsing
    Invoke-WebRequest "$base/$sums" -OutFile "$file.sums" -UseBasicParsing
    $line = Get-Content "$file.sums" | Where-Object { $_ -match "\s\*?$([regex]::Escape($name))$" }
    $want = ($line -split '\s+')[0]
    if (-not $want -or (Get-FileHash $file -Algorithm SHA256).Hash -ne $want) {
        throw "The download of $name is damaged. Please run the installer again."
    }
    return $file
}

try {
    New-Item -ItemType Directory -Force $dest, $tmp | Out-Null

    Write-Host '1/4  Copying Mousiki...'
    Copy-Item (Join-Path $PSScriptRoot 'mousiki.exe') $dest -Force

    Write-Host '2/4  Downloading yt-dlp (for online songs)...'
    $f = Get-Checked 'https://github.com/yt-dlp/yt-dlp/releases/latest/download' 'yt-dlp.exe' 'SHA2-256SUMS'
    Copy-Item $f $dest -Force

    Write-Host '3/4  Downloading ffmpeg (large file, please wait)...'
    if (-not ((Test-Path "$dest\ffmpeg.exe") -and (Test-Path "$dest\ffprobe.exe"))) {
        $zip = Get-Checked 'https://github.com/BtbN/FFmpeg-Builds/releases/download/latest' 'ffmpeg-master-latest-win64-gpl.zip' 'checksums.sha256'
        Expand-Archive $zip "$tmp\ff" -Force
        Get-ChildItem "$tmp\ff" -Recurse -Include ffmpeg.exe, ffprobe.exe | Copy-Item -Destination $dest -Force
    }

    Write-Host '4/4  Creating shortcuts...'
    $wt = Get-Command wt.exe -ErrorAction SilentlyContinue
    $shell = New-Object -ComObject WScript.Shell
    foreach ($dir in [Environment]::GetFolderPath('Desktop'), [Environment]::GetFolderPath('Programs')) {
        $link = $shell.CreateShortcut((Join-Path $dir 'Mousiki.lnk'))
        if ($wt) {
            $link.TargetPath = $wt.Source
            $link.Arguments = "`"$dest\mousiki.exe`""
        } else {
            $link.TargetPath = "$dest\mousiki.exe"
        }
        $link.WorkingDirectory = $dest
        $link.Save()
    }

    Write-Host ''
    Write-Host 'Done! Open Mousiki from the icon on your desktop.' -ForegroundColor Green
} catch {
    Write-Host ''
    Write-Host "Setup failed: $($_.Exception.Message)" -ForegroundColor Red
    Write-Host 'Check your internet connection, close Mousiki, and try again.'
} finally {
    Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
}
