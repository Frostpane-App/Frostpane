param([string]$Dir = "$env:ProgramFiles\Frostpane")
# The same as Settings > Apps > Installed apps > Frostpane > Uninstall.
if (-not (Test-Path "$Dir\Uninstall.exe")) { throw "There is no Uninstall.exe in $Dir." }
Start-Process "$Dir\Uninstall.exe" -Wait
