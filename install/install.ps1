# Installs or updates V2T for the current Windows user:
#   irm https://raw.githubusercontent.com/sakibmahmudsadi/V2T/main/install/install.ps1 | iex
#
# No administrator rights: V2T keeps its settings in its own folder, and a
# program in "Program Files" is not allowed to write there.
param(
  [string]$Url = 'https://github.com/sakibmahmudsadi/V2T/releases/latest/download/V2T-windows-x64.zip',
  [string]$Folder = (Join-Path $env:LOCALAPPDATA 'Programs\V2T'),
  [string]$StartMenu = [Environment]::GetFolderPath('Programs'),
  [switch]$NoStart  # for tests: install, but do not open V2T
)

function Install-V2T {
  $ErrorActionPreference = 'Stop'
  $ProgressPreference = 'SilentlyContinue'
  $exe = Join-Path $Folder 'V2T.exe'
  $new = "$Folder.new"
  $zip = Join-Path $env:TEMP 'V2T-windows-x64.zip'

  if (-not [Environment]::Is64BitOperatingSystem) { throw 'V2T needs 64-bit Windows.' }
  $running = @(Get-Process V2T, V2TWorker -ErrorAction SilentlyContinue)
  if ($NoStart) { $running = @($running | Where-Object { $_.Path -like "$Folder\*" }) }
  if ($running) {
    throw 'V2T is open. Right-click its icon next to the clock, choose Quit V2T, then run this again.'
  }
  if ((Test-Path $Folder) -and -not (Test-Path $exe)) {
    throw "$Folder already exists and is not V2T. Move it away first."
  }
  New-Item -ItemType Directory -Force (Split-Path $Folder) | Out-Null
  $drive = New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($Folder))
  if ($drive.AvailableFreeSpace -lt 2GB) { throw "V2T needs 2 GB free on drive $($drive.Name)" }

  Write-Host 'Downloading V2T (about 670 MB)...'
  # -C - continues a download that was cut off.
  & "$env:SystemRoot\System32\curl.exe" --fail --location --retry 3 -C - --progress-bar --output $zip $Url
  if ($LASTEXITCODE -ne 0) { throw 'The download failed. Check your internet connection and run this again to continue it.' }
  $expected = (& "$env:SystemRoot\System32\curl.exe" --fail --silent --location --retry 3 "$Url.sha256") -join ''
  if ($LASTEXITCODE -ne 0) { throw 'Could not get the checksum of the download. Run this again.' }
  if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $expected.Trim()) {
    Remove-Item $zip
    throw 'The downloaded file is damaged. Run this again.'
  }

  Write-Host 'Installing...'
  if (Test-Path $new) { Remove-Item $new -Recurse -Force }
  New-Item -ItemType Directory $new | Out-Null
  & "$env:SystemRoot\System32\tar.exe" -xf $zip -C $new --strip-components 1
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path "$new\V2T.exe")) { throw 'The zip file could not be extracted.' }
  Remove-Item $zip

  # An update keeps the settings, the word fixes and the log.
  if (Test-Path $exe) {
    foreach ($keep in 'config.json', 'logs') {
      if (Test-Path "$Folder\$keep") { Copy-Item "$Folder\$keep" $new -Recurse -Force }
    }
    Remove-Item $Folder -Recurse -Force
  }
  Move-Item $new $Folder

  $link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $StartMenu 'V2T.lnk'))
  $link.TargetPath = $exe
  $link.WorkingDirectory = $Folder
  $link.Save()

  # Listed in Settings > Apps, so it can be removed like any other app.
  $entry = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\V2T'
  New-Item $entry -Force | Out-Null
  $remove = "`"$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe`" -NoProfile -ExecutionPolicy Bypass -File `"$Folder\uninstall.ps1`""
  foreach ($pair in @{ DisplayName = 'V2T'; DisplayIcon = $exe; InstallLocation = $Folder
                       Publisher = 'sakibmahmudsadi'; UninstallString = $remove }.GetEnumerator()) {
    Set-ItemProperty $entry $pair.Key $pair.Value
  }
  Set-ItemProperty $entry NoModify 1 -Type DWord
  Set-ItemProperty $entry NoRepair 1 -Type DWord

  # Start with Windows. V2T writes the same entry itself when it opens.
  Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' V2T "`"$exe`""

  # Through Explorer, so V2T runs as the normal user even from an admin window.
  if (-not $NoStart) { & "$env:SystemRoot\explorer.exe" $exe }
  Write-Host ''
  Write-Host 'V2T is installed and will start with Windows.' -ForegroundColor Green
  Write-Host 'Press Right Ctrl + Right Alt to start talking, and again to stop.'
}

try { Install-V2T } catch { Write-Host ''; Write-Host "V2T was not installed: $($_.Exception.Message)" -ForegroundColor Red }
