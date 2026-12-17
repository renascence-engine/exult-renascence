# launch.ps1: start the Relit preview in the logged-in user's desktop session (a scheduled task; a plain SSH session is
# session 0 and gets no swap chain). Run over tools/pc/sir-pc only when James asks to play:
#   powershell -NoProfile -ExecutionPolicy Bypass -File C:\sir\relit-preview\launch.ps1
# Fresh Black Gate game, scratch config, scratch saves. It touches no other config or save.
$ErrorActionPreference = 'Stop'
$root = 'C:\sir\relit-preview'
$user = (Get-CimInstance Win32_ComputerSystem).UserName
if (-not $user) { throw 'no user is logged on at the console; sign in first' }
if (Get-Process -Name Exult -ErrorAction SilentlyContinue) { throw 'an Exult is already running; close it first' }
$inner = "set PATH=C:\msys64\clang64\bin;%PATH%&& set SDL_GPU_DRIVER=vulkan&& set SDL_VIDEODRIVER=windows&& " +
	"`"$root\bin\Exult.exe`" -c `"$root\exult.cfg`" --game blackgate --nomenu"
$action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument "/c $inner" -WorkingDirectory "$root\bin"
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Hours 12)
Register-ScheduledTask -TaskName 'SirRelitPreview' -Action $action -Principal $principal -Settings $settings -Force | Out-Null
Start-ScheduledTask -TaskName 'SirRelitPreview'
Write-Output "started SirRelitPreview as $user; log: Exult writes to $root\bin\stdout.txt and stderr.txt if present"
