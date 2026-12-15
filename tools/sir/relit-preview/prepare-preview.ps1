# prepare-preview.ps1: build feature/relit-port (no capture shim) and lay out a playable Relit preview on the PC.
# It starts nothing. Run on SINGULARITY (over tools/pc/sir-pc), after the branch is pushed to GitHub:
#   powershell -NoProfile -ExecutionPolicy Bypass -File C:\sir\relit-port\src\tools\sir\relit-preview\prepare-preview.ps1
# Makes C:\sir\relit-preview\{src, bin\Exult.exe, bin\data, exult.cfg, mods, saves, gamedat, launch.ps1}. The config points
# at nothing of James's: scratch saves, gamedat and mods under C:\sir\relit-preview, the Steam Black Gate files read only.
param(
	[string]$Branch = 'feature/relit-port',
	[string]$Repo = 'C:\sir\relit-port\src',          # the PC's GitHub clone (origin = renascence-engine/exult-renascence)
	[string]$Root = 'C:\sir\relit-preview',
	[string]$GameDir = 'D:\SteamLibrary\steamapps\common\Ultima VII\Ultima VII - The Black Gate'
)
$ErrorActionPreference = 'Stop'
function Fwd([string]$p) { $p.Replace('\', '/') }
New-Item -ItemType Directory -Force -Path $Root, "$Root\bin\data", "$Root\mods", "$Root\saves", "$Root\gamedat" | Out-Null
$env:MSYSTEM = 'CLANG64'; $env:CHERE_INVOKING = '1'
$src = "$Root\src"
$log = "$Root\build.log"
$s = (Fwd $src).Replace('C:/', '/c/'); $r = (Fwd $Repo).Replace('C:/', '/c/')
# 1. source: a detached worktree of the PC's clone at the branch tip (code arrives only through GitHub).
$cmd = "cd $r && git fetch origin $Branch && "
if (-not (Test-Path $src)) { $cmd += "git worktree add --detach $s FETCH_HEAD && " } else { $cmd += "git -C $s checkout --detach FETCH_HEAD && " }
# 2. build Exult.exe without RELIT_CAPTURE_SHIM, the data generator expack, and exult.flx (it holds the strings and key table).
$cmd += "cd $s && make -f Makefile.mingw DISTPATH=dist data/exult_flx.h && make -j 8 -f Makefile.mingw DISTPATH=dist Exult.exe expack.exe && " +
	"cd data && ../expack.exe -i fonts/original.in && ../expack.exe -i fonts/serif.in && ../expack.exe -i shortcutbar.in && ../expack.exe -i flx.in && " +
	"cd .. && git log --oneline -1"
$p = Start-Process -FilePath 'C:\msys64\usr\bin\bash.exe' -ArgumentList '-lc', "`"$cmd`"" -NoNewWindow -Wait -PassThru -RedirectStandardOutput $log -RedirectStandardError "$log.err"
Get-Content $log -Tail 5
if ($p.ExitCode -ne 0) { throw "build failed ($($p.ExitCode)); see $log and $log.err" }
# 3. layout. The other .flx files come from the PC's existing data build (same game data, no change in this branch).
Copy-Item "$src\Exult.exe" "$Root\bin\Exult.exe" -Force
foreach ($f in 'exult_bg.flx', 'exult_si.flx', 'midisfx.flx') { Copy-Item "$Repo\data\$f" "$Root\bin\data\$f" -Force }
Copy-Item "$src\data\exult.flx" "$Root\bin\data\exult.flx" -Force
Copy-Item "$src\data\hd_lights.txt" "$Root\bin\data\hd_lights.txt" -Force
Copy-Item "$src\data\luts" "$Root\bin\data\luts" -Recurse -Force
Copy-Item "$src\tools\sir\relit-preview\launch.ps1" "$Root\launch.ps1" -Force
$cfg = @"
<config>
  <disk>
    <data_path>$(Fwd "$Root\bin\data")</data_path>
    <game><blackgate>
      <path>$(Fwd $GameDir)</path>
      <mods>$(Fwd "$Root\mods")</mods>
      <gamedat_path>$(Fwd "$Root\gamedat")</gamedat_path>
      <savegame_path>$(Fwd "$Root\saves")</savegame_path>
      <waves>sqsfxbg.flx</waves><keys>(default)</keys><autonotes>(default)</autonotes>
    </blackgate></game>
    <save_compression_level>1</save_compression_level>
  </disk>
  <gameplay><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro><smooth_walk>yes</smooth_walk>
    <show_clock>yes</show_clock><enhancements>yes</enhancements><bg_paperdolls>yes</bg_paperdolls></gameplay>
  <audio><enabled>no</enabled></audio>
  <video>
    <game><width>1920</width><height>1080</height><border><red>0</red><green>0</green><blue>0</blue></border></game>
    <scale>1</scale><vsync>1</vsync><fullscreen>no</fullscreen>
    <display><width>1920</width><height>1080</height></display>
    <scale_method>Point</scale_method><fill_mode>Fit</fill_mode><fill_scaler>Point</fill_scaler>
    <share_video_settings>yes</share_video_settings>
    <relit><mode>yes</mode></relit>
    <hd_terrain>0</hd_terrain><hd_seasons>no</hd_seasons>
  </video>
</config>
"@
Set-Content -LiteralPath "$Root\exult.cfg" -Value $cfg -Encoding ASCII
Write-Output "prepared $Root (nothing started)"
