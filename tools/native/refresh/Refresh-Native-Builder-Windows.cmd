@echo off
setlocal
set "refresh=$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.Windows.Forms"
set "refresh=%refresh%; $picker=New-Object System.Windows.Forms.FolderBrowserDialog; $picker.Description='Choose the folder where FullDex is installed'; $picker.ShowNewFolderButton=$false"
set "refresh=%refresh%; if ($picker.ShowDialog() -ne 'OK') { exit 0 }"
set "refresh=%refresh%; $tools=Join-Path $picker.SelectedPath 'ds\builder\tools'; $kit=Join-Path $tools 'windows-kit'; $marker=Join-Path $kit 'fulldex-winkit.txt'"
set "refresh=%refresh%; foreach ($part in 'plat\lib','hgss\lib\heartgold','hgss\lib\soulsilver') { $file=Join-Path $tools ('switch-kit\'+$part+'\libsim.a'); if (Test-Path -LiteralPath $file -PathType Leaf) { $stream=[IO.File]::OpenRead($file); try { $bytes=New-Object byte[] 7; if ($stream.Read($bytes,0,7) -eq 7 -and [Text.Encoding]::ASCII.GetString($bytes) -eq '!<thin>') { $kit=$tools; $marker=Join-Path $tools 'fulldex-tools.txt'; break } } finally { $stream.Dispose() } } }"
set "refresh=%refresh%; if (!(Test-Path -LiteralPath $marker -PathType Leaf)) { throw 'No downloaded FullDex builder kit was found in that folder.' }"
set "refresh=%refresh%; $backup=(Split-Path $kit -Leaf)+'-old-' + [Guid]::NewGuid().ToString('N').Substring(0,8); Rename-Item -LiteralPath $kit -NewName $backup"
set "refresh=%refresh%; Write-Host 'Builder cache backed up. Reopen FullDex and retry the build.'"
powershell.exe -NoProfile -STA -Command "%refresh%"
if errorlevel 1 echo Cache refresh failed. Close FullDex, then try again.
pause
