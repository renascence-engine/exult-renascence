# run-scenes.ps1: run the Relit scene scripts hidden on SINGULARITY (RTX 5080, Vulkan) and collect one dump per run.
#
# One run = one scene x one time x one resolution = one process: scratch config, empty gamedat and saves (a new game),
# EXULT_DEV_SCRIPT from scripts\<scene>.script, run through run-hidden.ps1 -Direct (no window may be visible; exit 90 if
# one was). Output: <Out>\<scene>__<HHMM>__<W>x<H>\dump\ (manifest.txt, *.bin, final.png), plus run.out/.err/.watch,
# and <Out>\summary.tsv. Compare two output folders with relit_compare.py.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File run-scenes.ps1 -Exe C:\sir\relit-ref\br-shim\Exult.exe `
#       -Out C:\sir\relit-ref\runs\ref1 -Scenes trinsic-night-still -Times 23:00 -Res 960x600
#   -Scenes all | name,name ; -Times default (the scene's own list from scenes.tsv) | all | 06:00,12:00 ; -Res 960x600,1920x1080
#   -Repeat 3 writes <run>-r1, -r2, -r3 (noise floor: compare r1 against r2, r1 against r3).
#   -Phase air reads scenes-air.tsv (scripts air-*, si-air-*; the air pass on: -SkipPass defaults to 0). Same -SeaOff and -Game as weather.
#   -Phase weather reads scenes-weather.tsv (the scenes of the game chosen by -Game; scripts wx-*, wxc-*, si-wx-*), and
#   -SkipPass then defaults to 2 (air left out, water on).  -SeaOff puts 'sea off' first in every script, -SeaOn 'sea on' (the sea
#   simulation is not ported; the reference's is on by default).  Climate scenes (wxc-*) run without 'hd_seasons=no'.
# Needs a build with the capture shim (RELIT_CAPTURE_SHIM=1). Never run on a visible desktop window: the window is
# created hidden (EXULT_HIDDEN_WINDOW=1). Removes nothing except, with -Force, the exact run folder it is about to refill.
param(
	[Parameter(Mandatory)][string]$Exe,
	[Parameter(Mandatory)][string]$Out,
	[string]$Scenes = 'all',
	[string]$Times = 'default',
	[string]$Res = '960x600',
	[string]$SkipPass = '3',                 # phase 1: leave water (1) and air (2) out; -Phase weather: 2
	[string]$Phase = '',                     # '' (phase 1 and the SI set), 'weather' (scenes-weather.tsv) or 'air' (scenes-air.tsv)
	[switch]$SeaOff,                         # 'sea off' first in every script
	[switch]$SeaOffAtDump,                   # 'sea off' just before 'dump' (keeps a walking scene's timing as captured without it)
	[switch]$NoSmoothWalk,                    # smooth_walk=no (walking scenes: the drawn stride then needs no smoothing the two builds do differently)
	[switch]$SeaOn,                          # 'sea on' first: the phase 1 and SI goldens were captured with the reference's sea on, and this build's default is off
	[int]$Repeat = 1,
	[ValidateSet('bg','si')][string]$Game = 'bg',   # si: Serpent Isle scenes from scenes-si.tsv, scripts\si-*.script
	[string]$GameDir = '',                   # default: the Steam folder of the chosen game
	[string]$DataPath = '',                  # default: <Exe folder>\data
	[string]$PatchDir = '',                  # optional <patch> folder (diagnosis: e.g. one data file swapped in)
	[int]$TimeoutSec = 180,
	[string]$Display = '',                   # display size 'WxH' (default: the game size, or 1024x768 for 960x600): the 4K path is 3840x2160
	[int]$Scale = 1,                         # <video><scale>: 3 with 960x540 on a 3840x2160 display is James's 4K setting
	[string]$ScaleMethod = 'Point',          # <video><scale_method>: Point, bilinear, 2xBR ...
	[string]$FillScaler = 'Point',           # <video><fill_scaler>
	[string]$Video = '',                     # extra <video> keys for both builds: 'hd_terrain=0,hd_seasons=no'
	[switch]$NoCrc,                          # --nocrc: the reference reading an exult_si.flx rebuilt with our shape_info.txt
	[switch]$Force,
	[switch]$ListOnly
)
$ErrorActionPreference = 'Stop'
# (A key may be a path, 'hd_effects/wildlife=no' -> <hd_effects><wildlife>no</wildlife></hd_effects>.)
$VideoXml = ($Video.Split(',') | Where-Object { $_ } | ForEach-Object { $k, $v = $_.Split('='); $p = $k.Split('/')
	(($p | ForEach-Object { "<$_>" }) -join '') + $v + ((($p[($p.Count - 1)..0]) | ForEach-Object { "</$_>" }) -join '') }) -join ''
$here = $PSScriptRoot
$gkey = if ($Game -eq 'si') { 'silverseed' } else { 'blackgate' }
$scenefile = if ($Phase -eq 'weather') { 'scenes-weather.tsv' } elseif ($Phase -eq 'air') { 'scenes-air.tsv' } elseif ($Game -eq 'si') { 'scenes-si.tsv' } else { 'scenes.tsv' }
if ($Phase -eq 'weather' -and -not $PSBoundParameters.ContainsKey('SkipPass')) { $SkipPass = '2' }
if ($Phase -eq 'air' -and -not $PSBoundParameters.ContainsKey('SkipPass')) { $SkipPass = '0' }
$waves = if ($Game -eq 'si') { 'sqsfxsi.flx' } else { 'relitsfx.flx' }
if (-not $GameDir) { $GameDir = if ($Game -eq 'si') { 'D:\SteamLibrary\steamapps\common\Ultima VII\Ultima VII - Serpent Isle' } else { 'D:\SteamLibrary\steamapps\common\Ultima VII\Ultima VII - The Black Gate' } }
$runner = Join-Path $here 'run-hidden.ps1'
# The MSYS2 CLANG64 runtime DLLs (SDL3, libc++, libpng...) are not on an SSH session's PATH.
if ($env:PATH -notlike '*C:\msys64\clang64\bin*') { $env:PATH = 'C:\msys64\clang64\bin;' + $env:PATH }
if (-not $DataPath) { $DataPath = Join-Path (Split-Path $Exe -Parent) 'data' }
$all = @(Get-Content (Join-Path $here $scenefile) | Where-Object { $_ -and -not $_.StartsWith('#') } | ForEach-Object {
	$f = $_.Split("`t"); [pscustomobject]@{ Name = $f[0]; Times = $f[4]; Desc = $f[5]; Game = $f[6] } } |
	Where-Object { ($Phase -ne 'weather' -and $Phase -ne 'air') -or $_.Game -eq $Game })
$wanted = if ($Scenes -eq 'all') { $all } else { $names = $Scenes.Split(','); $all | Where-Object { $names -contains $_.Name } }
if (-not $wanted) { Write-Output "no scene matches '$Scenes'"; exit 2 }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$summary = Join-Path $Out 'summary.tsv'
if (-not (Test-Path $summary)) { "run`texit`tdump_files`twall_s" | Set-Content $summary }
$bad = 0
function Fwd([string]$p) { $p.Replace('\', '/') }
foreach ($sc in $wanted) {
	$tlist = if ($Times -eq 'default') { $sc.Times } elseif ($Times -eq 'all') { '06:00,12:00,18:30,23:00' } else { $Times }
	foreach ($t in $tlist.Split(',')) {
		$hh, $mm = $t.Split(':'); $hh = [int]$hh; $mm = [int]$mm
		foreach ($r in $Res.Split(',')) {
			$w, $h = $r.Split('x')
			for ($rep = 1; $rep -le $Repeat; $rep++) {
				$run = '{0}__{1:00}{2:00}__{3}x{4}' -f $sc.Name, $hh, $mm, $w, $h
				if ($Repeat -gt 1) { $run += "-r$rep" }
				$dir = Join-Path $Out $run
				if ($ListOnly) { Write-Output $run; continue }
				if (Test-Path $dir) {
					if (-not $Force) { Write-Output "$run exists (use -Force to redo it)"; continue }
					if ((Split-Path $dir -Parent) -ne (Resolve-Path $Out).Path) { throw "refusing to remove $dir" }
					Remove-Item -LiteralPath $dir -Recurse -Force    # exactly this run's folder
				}
				New-Item -ItemType Directory -Force -Path "$dir\gamedat", "$dir\saves" | Out-Null
				# 960x600 keeps the 1024x768 display of the proven run; other sizes use the game size as the display.
				$dw, $dh = if ($Display) { $Display.Split('x') } elseif ("$w`x$h" -eq '960x600') { 1024, 768 } else { [int]$w, [int]$h }
				$cfg = @"
<config>
  <disk>
    <data_path>$(Fwd $DataPath)</data_path>
    <game><$gkey>
      <path>$(Fwd $GameDir)</path>$(if ($PatchDir) { "<patch>$(Fwd $PatchDir)</patch>" })
      <gamedat_path>$(Fwd "$dir\gamedat")</gamedat_path>
      <savegame_path>$(Fwd "$dir\saves")</savegame_path>
      <waves>$waves</waves><keys>(default)</keys><autonotes>(default)</autonotes>
    </$gkey></game>
    <save_compression_level>1</save_compression_level>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro><cheat>yes</cheat>
    <smooth_walk>$(if ($NoSmoothWalk) { 'no' } else { 'yes' })</smooth_walk><smooth_walk_everyone>no</smooth_walk_everyone><show_clock>yes</show_clock>
    <enhancements>yes</enhancements><bg_paperdolls>yes</bg_paperdolls><monster_respawn>7</monster_respawn></gameplay>
  <audio><enabled>no</enabled></audio>
  <video>
    <game><width>$w</width><height>$h</height><border><red>0</red><green>0</green><blue>0</blue></border></game>
    <scale>$Scale</scale><vsync>0</vsync><hd_lighting>yes</hd_lighting><fullscreen>no</fullscreen>
    <display><width>$dw</width><height>$dh</height></display>
    <scale_method>$ScaleMethod</scale_method><fill_mode>Fit</fill_mode><fill_scaler>$FillScaler</fill_scaler>
    <share_video_settings>yes</share_video_settings>$VideoXml
  </video>
</config>
"@
				Set-Content -LiteralPath "$dir\exult.cfg" -Value $cfg -Encoding ASCII
				$dump = Fwd "$dir\dump"
				$lines = Get-Content (Join-Path $here "scripts\$($sc.Name).script") | Where-Object { $_.Trim() -and -not $_.TrimStart().StartsWith('#') }
				if ($SeaOff) { $lines = @('sea off') + $lines }
				# (-SeaOn goes just before 'dump', after 'still on': at the start its 50 ms would move every later step of
				# the script, and the trees' sway and the animations with it.)
				if ($SeaOn) { $lines = @($lines | ForEach-Object { if ($_.Trim().StartsWith('dump ')) { 'sea on' }; $_ }) }
				if ($SeaOffAtDump) { $lines = @($lines | ForEach-Object { if ($_.Trim().StartsWith('dump ')) { 'sea off' }; $_ }) }
				$script = ($lines -join ';').Replace('@HOUR@', "$hh").Replace('@MIN@', "$mm").Replace('@DUMP@', $dump).Replace('@SKIP@', $SkipPass)
				# Process-scope environment for the child only (run-hidden.ps1 -Env cannot carry ';').
				$env:SDL_VIDEODRIVER = 'windows'; $env:SDL_GPU_DRIVER = 'vulkan'; $env:EXULT_HIDDEN_WINDOW = '1'
				$env:EXULT_SHIM_STILL = '1'; $env:EXULT_DEV_SCRIPT = $script
				$env:EXULT_SHIM_STEP_MS = '16'    # the game clock moves 16 ms a main-loop pass (walking, waits), not with real time
				Get-ChildItem Env: | Where-Object { $_.Name -like 'EXULT_SHADED_*' } | ForEach-Object { Remove-Item "Env:$($_.Name)" }
				$sw = [Diagnostics.Stopwatch]::StartNew()
				& powershell.exe -NoProfile -ExecutionPolicy Bypass -File $runner -Direct -Tag run -OutDir $dir -Exe $Exe -ExeArgs "-c `"$dir\exult.cfg`" --game $gkey --nomenu$(if ($NoCrc) { ' --nocrc' })" -WorkDir (Split-Path $Exe -Parent) -TimeoutSec $TimeoutSec | Out-Null
				$code = $LASTEXITCODE
				$sw.Stop()
				$n = if (Test-Path "$dir\dump") { @(Get-ChildItem "$dir\dump").Count } else { 0 }
				if ($code -ne 0 -or $n -lt 20) { $bad++ }
				"$run`t$code`t$n`t$([int]$sw.Elapsed.TotalSeconds)" | Add-Content $summary
				Write-Output ("{0}: exit={1} dump_files={2} ({3:N0}s)" -f $run, $code, $n, $sw.Elapsed.TotalSeconds)
			}
		}
	}
}
Remove-Item Env:EXULT_DEV_SCRIPT -ErrorAction SilentlyContinue
if ($bad) { Write-Output "$bad run(s) failed or wrote no dump"; exit 1 }
