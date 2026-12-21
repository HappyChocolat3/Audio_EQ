# Audio_EQ uninstaller: restores the original audio effects of every device.
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Continue'
$dest = Join-Path $env:ProgramFiles 'Audio_EQ'
$aeq  = Join-Path $dest 'aeq.exe'

Get-Process -Name AudioEQ -ErrorAction SilentlyContinue | Stop-Process -Force
Remove-Item (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'Audio_EQ.lnk') -ErrorAction SilentlyContinue
Remove-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name AudioEQ -ErrorAction SilentlyContinue

if (Test-Path $aeq) { & $aeq remove --no-restart }

Stop-Service -Name Audiosrv -Force
if (Test-Path "$dest\AudioEQApo.dll") {
    Start-Process regsvr32.exe -ArgumentList '/u', '/s', "`"$dest\AudioEQApo.dll`"" -Wait | Out-Null
}
Start-Service -Name Audiosrv

$machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
$newPath = ($machinePath -split ';' | Where-Object { $_ -and ($_ -ne $dest) }) -join ';'
[Environment]::SetEnvironmentVariable('Path', $newPath, 'Machine')

Remove-Item -Recurse -Force $dest -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force 'HKLM:\SOFTWARE\Audio_EQ' -ErrorAction SilentlyContinue
Write-Host "Audio_EQ removed. Your profiles are kept in $env:ProgramData\Audio_EQ (delete it if you don't need them)."
