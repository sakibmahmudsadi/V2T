# Removes V2T. Started from Settings > Apps > Installed apps > V2T > Uninstall.
param([string]$StartMenu = [Environment]::GetFolderPath('Programs'))
$ErrorActionPreference = 'Stop'
$folder = $PSScriptRoot
try {
  if (-not (Test-Path "$folder\V2T.exe") -or -not (Test-Path "$folder\engine\transcribe.dll")) {
    throw "$folder is not a V2T folder."
  }
  if (Get-Process V2T, V2TWorker -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$folder\*" }) {
    throw 'V2T is open. Right-click its icon next to the clock, choose Quit V2T, then try again.'
  }
  $run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
  if ((Get-ItemProperty $run -Name V2T -ErrorAction SilentlyContinue).V2T -like "*$folder\*") {
    Remove-ItemProperty $run V2T
  }
  Remove-Item "$StartMenu\V2T.lnk" -ErrorAction SilentlyContinue
  Remove-Item 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\V2T' -Recurse -ErrorAction SilentlyContinue
  Set-Location $env:TEMP
  Remove-Item $folder -Recurse -Force
  Write-Host 'V2T is removed.' -ForegroundColor Green
} catch {
  Write-Host "V2T was not removed: $($_.Exception.Message)" -ForegroundColor Red
}
Start-Sleep 4
