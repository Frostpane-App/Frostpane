param([string]$Dir = "$env:ProgramFiles\Frostpane")
# Copies the built program to Program Files and adds a Start menu shortcut.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
while ($root -and -not (Test-Path "$root\CMakeLists.txt")) { $root = Split-Path $root -Parent }
if (-not (Test-Path "$root\build\bin\Frostpane.exe")) { throw 'Build the program first (see README.md).' }
try { New-Item -ItemType Directory -Force $Dir | Out-Null; $probe = "$Dir\.write-test"; Set-Content $probe 'x'; Remove-Item $probe }
catch {
    if (([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw }
    Start-Process powershell.exe -Verb RunAs -Wait -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Dir `"$Dir`""
    return
}
# Properly first: a killed Frostpane could leave the Windows taskbar hidden.
if (Test-Path "$Dir\Frostpane.exe") { Start-Process "$Dir\Frostpane.exe" '--quit' -Wait }
Get-Process Frostpane -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq "$Dir\Frostpane.exe" } | Stop-Process
Start-Sleep -Milliseconds 500
foreach ($f in 'Frostpane.exe', 'Frostpane.dll', 'Frostpane.Core.dll', 'Uninstall.exe', 'lua55.dll', 'libstdc++-6.dll', 'libgcc_s_seh-1.dll', 'libwinpthread-1.dll') {
    Copy-Item "$root\build\bin\$f" $Dir -Force
}
foreach ($d in 'themes', 'lang') {
    if (Test-Path "$Dir\$d") { Remove-Item "$Dir\$d" -Recurse -Force }
    Copy-Item "$root\assets\$d" "$Dir\$d" -Recurse
}
# With no plugins in the project, the catalog that is already installed stays.
if (Get-ChildItem "$root\example" -Directory -ErrorAction SilentlyContinue) {
    if (Test-Path "$Dir\plugins") { Remove-Item "$Dir\plugins" -Recurse -Force }
    Copy-Item "$root\example" "$Dir\plugins" -Recurse
}
$l = (New-Object -ComObject WScript.Shell).CreateShortcut("$([Environment]::GetFolderPath('Programs'))\Frostpane.lnk")
$l.TargetPath = "$Dir\Frostpane.exe"; $l.WorkingDirectory = $Dir; $l.Save()
# Settings > Apps > Installed apps
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if ($admin) {
    $version = [regex]::Match((Get-Content "$root\CMakeLists.txt" -Raw), 'project\(Frostpane VERSION ([\d.]+)').Groups[1].Value
    $size = [int]((Get-ChildItem $Dir -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
    $k = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Frostpane'
    New-Item $k -Force | Out-Null
    $values = @{ DisplayName = 'Frostpane'; DisplayVersion = $version; Publisher = 'Frostpane'; DisplayIcon = "$Dir\Frostpane.exe"; InstallLocation = $Dir
        UninstallString = "`"$Dir\Uninstall.exe`""; QuietUninstallString = "`"$Dir\Uninstall.exe`" /quiet" }
    foreach ($n in $values.Keys) { Set-ItemProperty $k $n $values[$n] }
    foreach ($n in 'NoModify', 'NoRepair') { Set-ItemProperty $k $n 1 -Type DWord }
    Set-ItemProperty $k EstimatedSize $size -Type DWord
}
"Installed: $Dir"
