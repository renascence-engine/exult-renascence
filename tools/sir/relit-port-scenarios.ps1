# relit-port-scenarios.ps1: the Relit port's fallback cases and its stock-unchanged proof, on SINGULARITY.
#
# Approach as feature/relit-tier's relit-scenarios.sh (not that file): one fresh game per case (scratch config,
# empty gamedat and saves, never James's), driven by the engine's own MUI self-test script (EXULT_MUI_TEST: teleport,
# Ctrl-T for the next time period, a screenshot, quit), and the log and the screenshot checked afterwards.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File relit-port-scenarios.ps1 -Out C:\sir\relit-port\scenarios\s1 `
#       -Base C:\sir\relit-port\stock-base\Exult.exe -Ours C:\sir\relit-port\stock-ours\Exult.exe `
#       -Shim C:\sir\relit-port\src\Exult.exe [-Cases fallback,stock]
#
# fallback  Relit mode on in our test build (-Shim, made with RELIT_CAPTURE_SHIM=1 for its hidden window), four ways
#           it can't run: no GPU device (SDL's software renderer), scaler_gpu=no, a forced pipeline failure
#           (EXULT_RELIT_FAIL_INIT) and an hd_lights.txt with no [bg] or [si] section. Each must log 'RELIT: fallback'
#           and still draw the game (the screenshot is not one flat colour).
# stock     Relit mode off: the base build (-Base, fix/upstream-sync-2026-12-12) and our build (-Ours, the branch
#           without the shim) on trinsic-day, trinsic-night-still and britain-bakery. SDL's dummy video driver (no
#           window at all; both builds draw with SDL's software renderer). Each build is run -Repeat times, for
#           the noise between runs of one build (the time queue is paused from the start, but colour cycling and
#           the random seed follow the real clock).
# Output: <Out>\<case>\ (exult.cfg, test.mui, run.out/.err/.watch, shot.png) and <Out>\summary.tsv, then
# relit-port-scenarios.py compares the stock shots. Removes nothing.
param(
	[Parameter(Mandatory)][string]$Out,
	[string]$Base = '',
	[string]$Ours = '',
	[string]$Shim = '',
	[string]$Cases = 'fallback,stock',
	[string]$GameDir = 'D:\SteamLibrary\steamapps\common\Ultima VII\Ultima VII - The Black Gate',
	[int]$TimeoutSec = 150,
	[int]$Repeat = 3,                     # stock: runs of each build (the noise between runs of one build)
	[switch]$Deterministic                # stock: still from the first frame (EXULT_SHIM_STILL); both builds made with
	                                      # RELIT_CAPTURE_SHIM=1 (the base with relit-ref/stock-base-shim.patch)
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$runner = Join-Path $here 'relit-scenes\run-hidden.ps1'
if ($env:PATH -notlike '*C:\msys64\clang64\bin*') { $env:PATH = 'C:\msys64\clang64\bin;' + $env:PATH }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$summary = Join-Path $Out 'summary.tsv'
if (-not (Test-Path $summary)) { "case`texit`tfallback_logged`tshot" | Set-Content $summary }
function Fwd([string]$p) { $p.Replace('\', '/') }
# One game: $exe with $data, Relit mode on or off, extra <video> keys, environment for the child, MUI commands.
function Run-Case([string]$name, [string]$exe, [string]$data, [bool]$relit, [string]$videoXml, [hashtable]$envs,
		[string[]]$mui) {
	$dir = Join-Path $Out $name
	if (Test-Path $dir) { Write-Output "${name}: exists, skipped"; return }
	New-Item -ItemType Directory -Force -Path "$dir\gamedat", "$dir\saves" | Out-Null
	$hd = if ($relit) { 'yes' } else { 'no' }
	$cfg = @"
<config>
  <disk>
    <data_path>$(Fwd $data)</data_path>
    <game><blackgate>
      <path>$(Fwd $GameDir)</path>
      <gamedat_path>$(Fwd "$dir\gamedat")</gamedat_path>
      <savegame_path>$(Fwd "$dir\saves")</savegame_path>
      <keys>(default)</keys><autonotes>(default)</autonotes>
    </blackgate></game>
    <save_compression_level>1</save_compression_level>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro><cheat>yes</cheat></gameplay>
  <audio><enabled>no</enabled></audio>
  <video>
    <game><width>960</width><height>600</height></game>
    <scale>1</scale><vsync>0</vsync><hd_lighting>$hd</hd_lighting><fullscreen>no</fullscreen>
    <display><width>960</width><height>600</height></display>
    <scale_method>Point</scale_method><fill_mode>Fit</fill_mode><fill_scaler>Point</fill_scaler>
    <share_video_settings>yes</share_video_settings>$videoXml
  </video>
</config>
"@
	Set-Content -LiteralPath "$dir\exult.cfg" -Value $cfg -Encoding ASCII
	$shot = Fwd "$dir\shot.png"
	($mui + @("shot $shot", 'quit')) | Set-Content -LiteralPath "$dir\test.mui" -Encoding ASCII
	Get-ChildItem Env: | Where-Object { $_.Name -like 'EXULT_*' -or $_.Name -like 'SDL_*' } | ForEach-Object { Remove-Item "Env:$($_.Name)" }
	$env:EXULT_MUI_TEST = "$dir\test.mui"; $env:EXULT_MUI_TEST_TIMEOUT = "$TimeoutSec"
	foreach ($k in $envs.Keys) { Set-Item "Env:$k" $envs[$k] }
	& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $runner -Direct -Tag run -OutDir $dir -Exe $exe `
		-ExeArgs "-c `"$dir\exult.cfg`" --game blackgate --nomenu" -WorkDir (Split-Path $exe -Parent) -TimeoutSec ($TimeoutSec + 30) | Out-Null
	$code = $LASTEXITCODE
	Get-ChildItem Env: | Where-Object { $_.Name -like 'EXULT_*' -or $_.Name -like 'SDL_*' } | ForEach-Object { Remove-Item "Env:$($_.Name)" }
	$fb = [bool](Select-String -LiteralPath "$dir\run.out" -Pattern 'RELIT: fallback' -SimpleMatch -Quiet -ErrorAction SilentlyContinue)
	$has = Test-Path "$dir\shot.png"
	"$name`t$code`t$fb`t$has" | Add-Content $summary
	Write-Output ("{0}: exit={1} fallback_logged={2} shot={3}" -f $name, $code, $fb, $has)
}
$start = @('pause-world on', 'wait 3000')    # (Paused first: no idle animation or schedules from the real clock.)
$want = $Cases.Split(',')
if ($want -contains 'fallback') {
	if (-not $Shim) { throw '-Shim is needed for the fallback cases' }
	$data = Join-Path (Split-Path $Shim -Parent) 'data'
	$hidden = @{ SDL_VIDEODRIVER = 'windows'; SDL_GPU_DRIVER = 'vulkan'; EXULT_HIDDEN_WINDOW = '1' }
	$scene = $start + @('teleport 1046 2218 0', 'wait 2500')
	# A data folder whose hd_lights.txt is not one (the flx files copied from the build's own data folder).
	$bad = Join-Path $Out 'bad-data'
	if (-not (Test-Path $bad)) {
		New-Item -ItemType Directory -Force -Path $bad | Out-Null
		Copy-Item "$data\*.flx" $bad
		[IO.File]::WriteAllBytes("$bad\hd_lights.txt", [byte[]](0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x5B, 0x62, 0x67, 0xFF))
	}
	Run-Case 'fallback-no-gpu-device' $Shim $data $true '' ($hidden + @{ SDL_RENDER_DRIVER = 'software' }) $scene
	Run-Case 'fallback-scaler-gpu-no' $Shim $data $true '<scaler_gpu>no</scaler_gpu>' $hidden $scene
	Run-Case 'fallback-pipeline-failure' $Shim $data $true '' ($hidden + @{ EXULT_RELIT_FAIL_INIT = '1' }) $scene
	Run-Case 'fallback-corrupt-hd-lights' $Shim $bad $true '' $hidden $scene
	Run-Case 'relit-on-control' $Shim $data $true '' $hidden $scene    # (Not a fallback: must NOT log it.)
	# Enemy health bars (Combat::health_bars) with Relit on and off: the bar is seen above the light (on Relit's effects
	# layer) and, with Relit on, is not in the world buffer. expect-health-bar checks both (gumps/Mui_selftest.cc).
	$bars = $scene + @('npc-to-avatar 30 3 0', 'set-npc-stat 30 strength 20', 'set-npc-stat 30 health 10',
		'set-config config/gameplay/combat/health_bars yes', 'wait 500', 'expect-health-bar 30 yes')
	Run-Case 'healthbars-relit-on' $Shim $data $true '' $hidden $bars
	Run-Case 'healthbars-relit-off' $Shim $data $false '' $hidden $bars
}
if ($want -contains 'stock') {
	if (-not $Base -or -not $Ours) { throw '-Base and -Ours are needed for the stock cases' }
	$dummy = @{ SDL_VIDEODRIVER = 'dummy'; SDL_VIDEO_DRIVER = 'dummy' }
	if ($Deterministic) { $dummy['EXULT_SHIM_STILL'] = '1' }    # (Held clock, fixed seed, nothing moves: byte-comparable.)
	$ctrl_t = @('key ctrl+t', 'wait 300')
	$scenes = [ordered]@{
		'trinsic-day'         = $start + @('teleport 1040 2214 0', 'wait 2500')
		'trinsic-night-still' = $start + @('teleport 1046 2218 0') + $ctrl_t * 5 + @('wait 2500')    # 21:00
		'britain-bakery'      = $start + @('teleport 884 1404 0') + $ctrl_t * 4 + @('wait 2500')     # 18:00
	}
	foreach ($s in $scenes.Keys) {
		for ($i = 1; $i -le $Repeat; $i++) {
			Run-Case "stock-$s-base$i" $Base (Join-Path (Split-Path $Base -Parent) 'data') $false '' $dummy $scenes[$s]
			Run-Case "stock-$s-ours$i" $Ours (Join-Path (Split-Path $Ours -Parent) 'data') $false '' $dummy $scenes[$s]
		}
	}
}
