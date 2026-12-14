# check-hidden-br.ps1: one hidden Vulkan run of Britannia Relit (br-hidden build) on Black Gate, from SSH (session 0).
# Scratch config, gamedat and saves under C:\sir\relit-ref\hidden\<run>; prints windows seen (all must be visible=0),
# GPU DLLs loaded, the SDL GPU device lines and the screenshot size. Run as text over sir-pc with -EncodedCommand
# until the branch is pushed. 14 Dec result: see .agents/tasks/relit/phase0/hidden-mode.md.
param([string]$Run = 'br1')
$r="C:\sir\relit-ref\hidden\$Run"; New-Item -ItemType Directory -Force "$r\gamedat","$r\saves" | Out-Null
$f=$r -replace '\\','/'
$g='D:/SteamLibrary/steamapps/common/Ultima VII/Ultima VII - The Black Gate'
"<config><disk><data_path>C:/sir/relit-ref/br-hidden/data</data_path><game><blackgate><path>$g</path><gamedat_path>$f/gamedat</gamedat_path><savegame_path>$f/saves</savegame_path></blackgate></game></disk><gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro><cheat>yes</cheat></gameplay><audio><enabled>no</enabled></audio><video><game><width>960</width><height>600</height></game><scale>1</scale><vsync>0</vsync><hd_lighting>yes</hd_lighting></video></config>" | Set-Content "$r\exult.cfg" -Encoding ASCII
$env:PATH="C:\msys64\clang64\bin;$env:PATH"; $env:SDL_AUDIODRIVER='dummy'; $env:SDL_VIDEODRIVER='windows'; $env:SDL_GPU_DRIVER='vulkan'; $env:EXULT_HIDDEN_WINDOW='1'; $env:SDL_LOGGING='gpu=debug,render=debug'
$env:EXULT_DEV_SCRIPT="wait 9000;shot $f/shot.png;quit"
Add-Type -Namespace W -Name N -MemberDefinition '[DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, System.IntPtr l); public delegate bool EnumProc(System.IntPtr h, System.IntPtr l); [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid); [DllImport("user32.dll")] public static extern bool IsWindowVisible(System.IntPtr h); [DllImport("user32.dll")] public static extern int GetClassNameW(System.IntPtr h, [MarshalAs(UnmanagedType.LPWStr)] System.Text.StringBuilder s, int n);'
$p=Start-Process -FilePath 'C:\sir\relit-ref\br-hidden\Exult.exe' -ArgumentList '-c',"$r\exult.cfg",'--bg','--nomenu' -WorkingDirectory $r -PassThru -WindowStyle Hidden -RedirectStandardOutput "$r\out.txt" -RedirectStandardError "$r\err.txt"
$null=$p.Handle; $seen=@{}; $mods=@{}; $n=0; $t0=Get-Date
while(-not $p.HasExited){ $id=$p.Id
 $cb=[W.N+EnumProc]{param($h,$l) $q=0; [void][W.N]::GetWindowThreadProcessId($h,[ref]$q); if($q -eq $id){$c=New-Object Text.StringBuilder 128; [void][W.N]::GetClassNameW($h,$c,128); $seen["class=$c visible=$([int][W.N]::IsWindowVisible($h))"]=1}; $true}
 [void][W.N]::EnumWindows($cb,[IntPtr]::Zero)
 try{foreach($m in (Get-Process -Id $id).Modules){if($m.ModuleName -match '^(vulkan-1|nvoglv64|d3d12|d3d12core|dxgi)\.dll$'){$mods[$m.ModuleName]=1}}}catch{}
 $n++; if(((Get-Date)-$t0).TotalSeconds -gt 90){Stop-Process -Id $id -Force; 'KILLED'}; Start-Sleep -Milliseconds 100 }
"exit=$($p.ExitCode) polls=$n"; 'windows:'; $seen.Keys; "gpu_modules=$(($mods.Keys|sort) -join ',')"
Get-Item "$r\shot.png" -ErrorAction SilentlyContinue | % { "shot bytes=$($_.Length)" }
'--- out'; Get-Content "$r\out.txt" | Select-String -Pattern 'gpu|vulkan|nvidia|light|render|error|fail|dev\]' | select -First 30
'--- err'; Get-Content "$r\err.txt" | select -First 30
