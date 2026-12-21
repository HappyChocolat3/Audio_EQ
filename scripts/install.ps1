# Audio_EQ installer. Run from the extracted release folder:
#   Right-click PowerShell -> Run as administrator
#   powershell -ExecutionPolicy Bypass -File .\install.ps1
#Requires -RunAsAdministrator
$ErrorActionPreference = 'Stop'
$src  = Split-Path -Parent $MyInvocation.MyCommand.Path
$dest = Join-Path $env:ProgramFiles 'Audio_EQ'
$data = Join-Path $env:ProgramData 'Audio_EQ'

foreach ($f in 'AudioEQApo.dll', 'aeq.exe') {
    if (-not (Test-Path (Join-Path $src $f))) { throw "Missing $f next to install.ps1" }
}

# The DLL may be loaded by audiodg.exe from a previous install: stop audio while copying.
$wasInstalled = Test-Path (Join-Path $dest 'AudioEQApo.dll')
if ($wasInstalled) {
    Write-Host 'Stopping Windows Audio to update files...'
    Get-Process -Name AudioEQ -ErrorAction SilentlyContinue | Stop-Process -Force
    Stop-Service -Name AudioEQ -ErrorAction SilentlyContinue
    Stop-Service -Name Audiosrv -Force
}

New-Item -ItemType Directory -Force -Path $dest | Out-Null
Copy-Item (Join-Path $src 'AudioEQApo.dll'), (Join-Path $src 'aeq.exe'), (Join-Path $src 'aeq_cli.exe') -Destination $dest -Force -ErrorAction SilentlyContinue
if (Test-Path (Join-Path $src 'uninstall.ps1')) { Copy-Item (Join-Path $src 'uninstall.ps1') $dest -Force }

# GUI
if (Test-Path (Join-Path $src 'ui')) {
    Get-Process -Name AudioEQ -ErrorAction SilentlyContinue | Stop-Process -Force
    Remove-Item -Recurse -Force (Join-Path $dest 'ui') -ErrorAction SilentlyContinue
    Copy-Item -Recurse (Join-Path $src 'ui') (Join-Path $dest 'ui')
    $lnk = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'Audio_EQ.lnk'
    $sh = New-Object -ComObject WScript.Shell
    $s = $sh.CreateShortcut($lnk)
    $s.TargetPath = Join-Path $dest 'ui\AudioEQ.exe'
    $s.WorkingDirectory = Join-Path $dest 'ui'
    $s.Description = 'Audio_EQ - korektor dźwięku'
    $s.Save()
}

if ($wasInstalled) { Start-Service -Name Audiosrv }

Write-Host 'Registering APO...'
$r = Start-Process regsvr32.exe -ArgumentList '/s', "`"$dest\AudioEQApo.dll`"" -Wait -PassThru
if ($r.ExitCode -ne 0) { throw "regsvr32 failed with code $($r.ExitCode)" }

# Presets (AutoEQ files etc.)
if (Test-Path (Join-Path $src 'presets')) {
    New-Item -ItemType Directory -Force -Path (Join-Path $data 'presets') | Out-Null
    Copy-Item (Join-Path $src 'presets\*') (Join-Path $data 'presets') -Recurse -Force
}

# Add to PATH for convenience.
$machinePath = [Environment]::GetEnvironmentVariable('Path', 'Machine')
if ($machinePath -notlike "*$dest*") {
    [Environment]::SetEnvironmentVariable('Path', "$machinePath;$dest", 'Machine')
}

Write-Host 'Attaching to playback devices and installing the service...'
& (Join-Path $dest 'aeq.exe') setup
if ($LASTEXITCODE -ne 0) { Write-Warning 'Some devices could not be attached - see the messages above.' }

Write-Host ''
& (Join-Path $dest 'aeq.exe') list
Write-Host 'Done. Start "Audio_EQ" from the Start menu.'
if (Test-Path (Join-Path $dest 'ui\AudioEQ.exe')) { Start-Process (Join-Path $dest 'ui\AudioEQ.exe') }
