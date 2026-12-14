# Britannia Relit reference build: capture and determinism shim

`relit-capture-shim.patch` is the capture and determinism shim for the **reference build only** (Phase 0 of the Relit port, `.agents/tasks/relit/full-analysis.md` section 6.3). It applies to Britannia Relit commit `f2fdb21` and nothing else. It is never part of a release build of our engine, and it is off unless the build is made with `RELIT_CAPTURE_SHIM=1`.

## Credit and licence

The patch is derived from Britannia Relit and is **GPL-2.0-or-later**, like the code it hooks into.

- Source: `britannia-relit/britannia-relit`, commit `f2fdb21` (author in its git log: Britannia Relit <britannia.relit@gmail.com>).
- Every copyright header in the patched files is unchanged. The one new file, `relit_shim.h`, carries their header plus a line for the shim additions.
- Commit trailer used for this patch (engineering-policy rule 16): `Co-authored-by: Britannia Relit <britannia.relit@gmail.com>`.

## What it does

Everything below is inside `#ifdef RELIT_CAPTURE_SHIM`. Without the define, the hooks are empty and the compiler removes them (checked: a build without the define has no shim strings and no define on any compile line).

| Part | Behaviour |
|---|---|
| Held clock | `SDL_GetTicks` in `gamerend.cc` and `imagewin/lightrender.cc` returns a held value (`EXULT_SHIM_CLOCK_MS`, default 10000; dev command `shimclock <ms>` moves it). So `u.tex_size[2]`, cloud drift, waves, flicker and sea steps read the same time every run. `start_ticks` is 0, so `tex_size[2]` is the held clock in seconds. |
| Seed | `srand` uses `EXULT_SHIM_SEED` (default 12345). The wildlife and particle generators in `gamerend.cc` are already fixed-seed xorshift. |
| Still scenes | `EXULT_SHIM_STILL=1` freezes the time queue from the first frame (no NPC walking or sleeping, no animation, no game-clock tick), smooth walking and wildlife updates, and palette colour cycling. Dev command `still on\|off` does the same mid-script and also turns the wildlife effect off (`off` restores it). |
| vsync | Forced off (`exult.cc`, `imagewin.cc`). |
| Hidden window | `EXULT_HIDDEN_WINDOW=1` creates the window with `SDL_WINDOW_HIDDEN` (replaces `tools/sir/relit-scenes/shim/br-hidden-window.patch`, which this patch includes). |
| Run-to-run order fixes | Walkers (people) were sorted by pointer address, `woods` was eased over frames, and equidistant lights had no tie-break. Each is made frame-count and address independent. |
| Dump | Dev command `dump <dir>` (see below). |

## The dump

`dump <dir>` makes the sea start afresh (so it doesn't depend on earlier frames), paints one frame, and writes into `<dir>` (created if missing):

| Group | Files (`.bin`, raw, rows packed tight) |
|---|---|
| Inputs (L1) | `index` (R8), `surface_plane`, `normal_plane`, `ceiling_plane` (RGBA8), `fx_layer`, `glass_layer` (R8), `palette_albedo`, `palette_live` (256 x RGB8), `roof_map` (RGBA8 192x160), `terrain_map` (R8), `leaf_map` (R16), `print_map` (R8 1024x1024), `river_map` (RGBA8 96x96). A map that this frame has not filled is size 0. |
| Uniforms (L1) | `uniform_block0` to `uniform_block3`, the four std140 blocks as set before the first pass. The passes change `pass[]`, `sea[]` and `tex_size[2]` as they run, so those fields differ per pass. |
| Pass targets (L2) | `occlusion0..3`, `blur0..3`, `ao`, `ao_blur`, `mask`, `shore`, `glow`, `bloom0..3`, then `lit` (after the lighting pass), `wet` (after water) and `air` (after the air pass). Only passes that ran in that frame are written. RGBA8 targets read back as `SDL_PIXELFORMAT_ABGR8888`; float targets as `SDL_PIXELFORMAT_RGBA64_FLOAT` (half floats, 8 bytes a pixel). |
| Final frame (L3) | `final.png`, the presented frame, taken from the same paint. |
| `manifest.txt` | Tab-separated: `name  file  bytes  width  height  format  hash`, after a header with `clock_ms` and `seed`. The hash is FNV-1a 64-bit over the file's bytes, lower-case hex. |

`lit`, `wet` and `air` are only written when the post chain runs (not for the Classic look or a debug `view`). Sizes on a 960x600 game: planes 1064x824 (the paint margin is included), `lit`/`wet`/`air` 1024x768.

The sea passes (`ocean`, `wake`, `sea_*`) are not dumped; `sea_dump` (their own command) still works.

## Dev commands added

`still on|off`, `shimclock <ms>`, `dump <dir>`. All other commands (`tp`, `time`, `weather`, `seasons`, `clouds`, `god`, `skippass`, `view`, `shot`, `quit`) are theirs and unchanged. Their `shot` command still saves a screenshot; `dump` takes its own `final.png`.

## Apply, build, run

On the PC (SINGULARITY), in a copy of their tree, never `br-clean`:

```
git clone <their tree> br-shim && cd br-shim && git checkout f2fdb21
git apply /path/to/relit-capture-shim.patch
make -f Makefile.mingw RELIT_CAPTURE_SHIM=1 -j10 Exult.exe
```

Run `make` inside the MSYS2 CLANG64 environment (`cmd /c "set MSYSTEM=CLANG64&& set CHERE_INVOKING=1&& C:\msys64\usr\bin\bash.exe -l -s"`; setting `MSYSTEM` after the shell starts is too late, the compiler then can't find libc++'s headers). Do not pass `DEBUG=1`.

Run it hidden, through `tools/pc/sir-pc`, with `run-hidden.ps1 -Direct` (see `.agents/tasks/relit/phase0/hidden-mode.md`). Environment for a capture:

```
SDL_VIDEODRIVER=windows
SDL_GPU_DRIVER=vulkan
EXULT_HIDDEN_WINDOW=1
EXULT_SHIM_STILL=1
EXULT_DEV_SCRIPT=tp 1046 2218;god on;time 23 0;wait 1500;still on;dump <dir>;quit
```

Use a scratch config, gamedat and saves (960x600, scale 1, `hd_lighting` yes, vsync 0, audio off). Start still (`EXULT_SHIM_STILL=1`): if the time queue runs for a while before `still on`, animation frames and palette cycling stop at a different phase each run.

## Result on 14 Dec (Black Gate, Trinsic night 23:00, 960x600, RTX 5080, Vulkan)

- It compiles with the define (log `C:\sir\relit-ref\br-shim-build4.log`) and without it (`br-shim-build-stock.log`, no define, no shim strings).
- A hidden dump writes 37 files (the table above plus `final.png` and `manifest.txt`). Every window the process opened reported `visible=0`.
- Three runs, two with a 1.5 s wait and one with 4 s, gave identical manifests: every input, every pass target and `final.png` hashed the same.
- Before the order fixes and `EXULT_SHIM_STILL`, two runs differed in the index image, the palette (colour cycling), uniform blocks 0 and 2 and everything lit downstream of them.

## Limits

- The determinism is proved on one scene in one session on one GPU and driver (NVIDIA 616.92). The noise floor over the full scene set is the next Phase 0 step.
- Weather, water, ships and the sea were not exercised. A scene with a moving effect (rain, a ship) needs its own check that frame count doesn't matter.
- With `still` the game clock does not tick. `tp`, `god` and `time` took effect in a script that was still from the first frame (the scene above). `weather`, `seasons` and `clouds` were not tried that way.
- The patch changes nothing in the engine's logic without the define. Our port (`feature/relit-port`) needs the same hook points under its own test define; this patch is the list of them.
