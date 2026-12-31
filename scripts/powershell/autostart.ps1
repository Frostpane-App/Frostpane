$s=[Environment]::GetFolderPath('Startup'); $w=New-Object -ComObject WScript.Shell
$a=$w.CreateShortcut("$s\Windhawk.lnk"); $a.TargetPath='D:\Program Files\Windhawk\windhawk.exe'; $a.Arguments='-tray-only'; $a.WorkingDirectory='D:\Program Files\Windhawk'; $a.Save()
Copy-Item "$env:USERPROFILE\MacMenu\MacMenu.lnk" "$s\MacMenu.lnk" -Force
Get-ChildItem $s -Filter *.lnk | ForEach-Object { $l=$w.CreateShortcut($_.FullName); "$($_.Name) -> $($l.TargetPath) $($l.Arguments) | existuje: $(Test-Path $l.TargetPath)" }