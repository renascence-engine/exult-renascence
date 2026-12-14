# run-hidden.ps1: run one program on SINGULARITY's RTX 5080 (Vulkan) with no window on James's screen, and record
# every top-level window the program owns, so a run that showed one is rejected.
#
# Tested way (14 Dec, see .agents/tasks/relit/phase0/hidden-mode.md): -Direct, from an SSH session (session 0, which
# has no desktop James can see), with the program creating its window with SDL_WINDOW_HIDDEN and
# SDL_VIDEODRIVER=windows + SDL_GPU_DRIVER=vulkan. SDL's offscreen video driver does NOT work with Vulkan here
# (the NVIDIA driver has no VK_EXT_headless_surface), and D3D12 (SDL's default) gets no swap chain in session 0.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File run-hidden.ps1 -Direct -Tag probe1 -Exe C:\...\hidden-probe.exe `
#       -ExeArgs 'hidden 60' -Env 'SDL_VIDEODRIVER=windows;SDL_GPU_DRIVER=vulkan' [-WorkDir C:\...]
#   Britannia Relit / our build: add EXULT_HIDDEN_WINDOW=1 to -Env (the harness shim's hidden-window flag).
#
# Task mode (no -Direct; for a check that truly needs James's desktop session, e.g. D3D12): registers task
# SIR-relit-hidden-<Tag> (Interactive, hidden), starts it, waits, prints, and removes only that exact task. The action
# is `conhost.exe --headless powershell`, so no console window appears. It needs James to be logged on; untested
# so far (nobody was logged on at the console on 14 Dec, so the task never started, result 0x41303).
# Inner mode (-Inner, used by both): runs the child with a hidden window style, polls its top-level windows and
# loaded graphics DLLs every 100 ms, and writes <OutDir>\<Tag>.out/.err (child output), .watch (windows and
# gpu_modules seen) and .done (child exit code).
# Exit code: the child's, or 90 if any VISIBLE top-level window was seen (the run is invalid and must be reported),
# or 91 on timeout. Never run a program here that shows a window; it must create its window hidden.
param(
	[Parameter(Mandatory)][string]$Tag,
	[Parameter(Mandatory)][string]$Exe,
	[string]$ExeArgs = '',
	[string]$Env = '',                    # 'A=b;C=d' set only for the child
	[string]$WorkDir = '',
	[string]$OutDir = 'C:\sir\relit-ref\hidden',
	[int]$TimeoutSec = 180,
	[string]$User = (whoami),
	[switch]$Inner,
	[switch]$Direct                       # no task: run in this (SSH, session 0) process; works for Vulkan, see hidden-mode.md
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$base = Join-Path $OutDir $Tag
$task = "SIR-relit-hidden-$Tag"

if ($Direct) {
	foreach ($e in 'out', 'err', 'watch', 'done') { Remove-Item "$base.$e" -ErrorAction SilentlyContinue }
	# Empty strings are dropped when calling powershell.exe, so pass only the parameters that have a value.
	$a = @('-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $MyInvocation.MyCommand.Path, '-Inner', '-Tag', $Tag, '-Exe', $Exe, '-OutDir', $OutDir, '-TimeoutSec', $TimeoutSec)
	if ($ExeArgs) { $a += '-ExeArgs', $ExeArgs }
	if ($Env) { $a += '-Env', $Env }
	if ($WorkDir) { $a += '-WorkDir', $WorkDir }
	& powershell.exe @a
	foreach ($e in 'out', 'err', 'watch') { if (Test-Path "$base.$e") { Get-Content "$base.$e" } }
	if (Select-String -Path "$base.watch" -Pattern ' visible=1$' -Quiet) { Write-Output 'VISIBLE WINDOW SEEN: run invalid'; exit 90 }
	exit [int](Get-Content "$base.done" | Select-Object -First 1)
}
if (-not $Inner) {
	foreach ($e in 'out', 'err', 'watch', 'done') { Remove-Item "$base.$e" -ErrorAction SilentlyContinue }
	$self = $MyInvocation.MyCommand.Path
	$argline = "--headless powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$self`" -Inner -Tag `"$Tag`" -Exe `"$Exe`" -ExeArgs `"$ExeArgs`" -Env `"$Env`" -WorkDir `"$WorkDir`" -OutDir `"$OutDir`""
	$act = New-ScheduledTaskAction -Execute 'conhost.exe' -Argument $argline
	$pri = New-ScheduledTaskPrincipal -UserId $User -LogonType Interactive -RunLevel Limited
	$set = New-ScheduledTaskSettingsSet -Hidden -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Seconds ($TimeoutSec + 60))
	Register-ScheduledTask -TaskName $task -Action $act -Principal $pri -Settings $set -Force | Out-Null
	try {
		Start-ScheduledTask -TaskName $task
		$t0 = Get-Date
		while (-not (Test-Path "$base.done")) {
			if (((Get-Date) - $t0).TotalSeconds -gt $TimeoutSec) { Write-Output "TIMEOUT after $TimeoutSec s"; Stop-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue; exit 91 }
			Start-Sleep -Milliseconds 200
		}
	} finally {
		Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue
	}
	if (Test-Path "$base.out") { Get-Content "$base.out" }
	if (Test-Path "$base.err") { Get-Content "$base.err" | Select-Object -First 20 }
	Write-Output '--- watch ---'
	if (Test-Path "$base.watch") { Get-Content "$base.watch" }
	$code = [int](Get-Content "$base.done" | Select-Object -First 1)
	if ((Test-Path "$base.watch") -and (Select-String -Path "$base.watch" -Pattern ' visible=1$' -Quiet)) { Write-Output 'VISIBLE WINDOW SEEN: run invalid'; exit 90 }
	exit $code
}

# ---- inner mode (runs in James's session, no console) ----
Add-Type -Namespace W -Name N -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, System.IntPtr l);
public delegate bool EnumProc(System.IntPtr h, System.IntPtr l);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool IsWindowVisible(System.IntPtr h);
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)] public static extern int GetClassNameW(System.IntPtr h, System.Text.StringBuilder s, int n);
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)] public static extern int GetWindowTextW(System.IntPtr h, System.Text.StringBuilder s, int n);
'@
function Get-Windows([int[]]$pids) {
	$res = New-Object System.Collections.Generic.List[string]
	$cb = [W.N+EnumProc]{ param($h, $l)
		$p = 0; [void][W.N]::GetWindowThreadProcessId($h, [ref]$p)
		if ($pids -contains [int]$p) {
			$c = New-Object System.Text.StringBuilder 128; $t = New-Object System.Text.StringBuilder 128
			[void][W.N]::GetClassNameW($h, $c, 128); [void][W.N]::GetWindowTextW($h, $t, 128)
			$res.Add(("pid={0} hwnd={1} class={2} title='{3}' visible={4}" -f $p, $h, $c, $t, [int][W.N]::IsWindowVisible($h)))
		}
		$true }
	[void][W.N]::EnumWindows($cb, [IntPtr]::Zero)
	$res
}
if ($Env) { foreach ($kv in $Env.Split(';')) { if ($kv) { $k, $v = $kv.Split('=', 2); Set-Item -Path "Env:$k" -Value $v } } }
$sp = @{ FilePath = $Exe; PassThru = $true; WindowStyle = 'Hidden'; RedirectStandardOutput = "$base.out"; RedirectStandardError = "$base.err" }
if ($ExeArgs) { $sp.ArgumentList = $ExeArgs }
if ($WorkDir) { $sp.WorkingDirectory = $WorkDir }
$p = Start-Process @sp
$null = $p.Handle    # keeps ExitCode readable
$seen = @{}
$mods = @{}
$n = 0
$t0 = Get-Date
$timedOut = $false
while (-not $p.HasExited) {
	if (((Get-Date) - $t0).TotalSeconds -gt $TimeoutSec) { $timedOut = $true; $p.Kill(); break }    # this child only, by handle
	# GPU evidence: which graphics runtimes the child loaded (vulkan-1 + nvoglv64 = NVIDIA Vulkan ICD; d3d12 = D3D12)
	try { foreach ($m in (Get-Process -Id $p.Id).Modules) { if ($m.ModuleName -match '^(vulkan-1|nvoglv64|nvwgf2umx|d3d12|d3d12core|dxgi)\.dll$') { $mods[$m.ModuleName] = $true } } } catch {}
	# the child and its direct children
	$pids = @($p.Id) + @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($p.Id)" -ErrorAction SilentlyContinue | ForEach-Object { [int]$_.ProcessId })
	foreach ($w in Get-Windows $pids) { $seen[$w] = $true }
	$n++
	Start-Sleep -Milliseconds 100
}
$p.WaitForExit()
@('windows seen for the child process (visible=1 would be a failure):') + @($seen.Keys | Sort-Object) + @("polls=$n", "gpu_modules=$(($mods.Keys | Sort-Object) -join ',')") | Set-Content "$base.watch"
if ($seen.Count -eq 0) { Add-Content "$base.watch" 'none seen' }
$(if ($timedOut) { Add-Content "$base.watch" "timeout=$TimeoutSec"; '91' } else { "$($p.ExitCode)" }) | Set-Content "$base.done"
