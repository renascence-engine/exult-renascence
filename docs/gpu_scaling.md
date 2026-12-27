# GPU scalers and ScaleFX

Branch `feature/gpu-scaling` (merged in batch 22, `a978b8951`), edition T (shared technology). Card: `.agents/tasks/pm/cards/gpu-scaling.md`. Registry: `docs/sir/registry.md` section 28.

The Edition adopts upstream's GPU scaler path, exult/exult#1066 by drcarademono (merged; it reached our tree through the 12 Dec upstream sync, base 56970e0ff). We wrote none of the scaler or shader code. The branch adds a screenshot fix, two test hooks, the themed Options row and this doc.

## How it works

- **Renderer choice at start-up** (`Image_window::create_surface`, `imagewin/imagewin.cc`). When GPU scaling is on and no other render driver is forced, Exult asks SDL 3.4 for its GPU renderer (`SDL_CreateGPURenderer`). If SDL cannot create one, or the device lacks what the shaders need (`ScaleFX::GPU::available`), Exult logs `Scalers: GPU renderer unavailable, using CPU` and creates the usual SDL renderer. With SDL older than 3.4 the CPU path is the only one.
- **Scalers on the GPU.** On the GPU renderer, Hq2x, Hq3x, 2xBR and ScaleFX (a new scaler from #1066) run as shader passes (`imagewin/scalefx_gpu.h`, `scalefx_gpu_ui.h`, `scaler_shaders.h`, shaders in `imagewin/shaders/` with SPIR-V, DXIL and MSL generated from GLSL). The 8-bit game picture and its palette are uploaded and the passes turn them into the scaled picture. Point, Bilinear and the other scalers stay on the CPU and use the same renderer API.
- **UI layers** (`UiLayerGumps`, `UiLayerConversations` and the rest) go through the same path with their own scaler (`scalefx_gpu_ui.h`). The themed Mui windows are a `UiLayerMenus` layer that is not scaled, so they look the same on either path.
- **Fallback.** Every GPU step has a CPU equivalent. If a world pass fails at run time, `scaler_gpu_world_failed` switches that picture back to the CPU scaler. Headless and CI runs (dummy video driver) have no GPU device and always take the CPU path.
- **Metal.** Upstream's `a452a21d3` (tight upload rows on SDL up to 3.4.22, and the binding order set by `--msl-decoration-binding`) covers both Metal fixes we sent on the PR, so the Edition carries nothing extra for Metal.

Why adopt it rather than build our own: it is upstream's mechanism (engineering-policy rule 13), it was reviewed and merged there, and it gives us the SDL GPU device that later render passes need (the Relit tier).

### What the branch adds

| Commit | What |
|---|---|
| 72bdd6e78 | Screenshots taken on the GPU renderer were black. The 8-to-32 scalers write alpha 0 and `SaveIMG_RW`'s blit used the surface's blend mode. The copy now has blending off (`imagewin/save_screenshot.cc`). Upstream candidate. |
| 218c03c86 | Test hook `EXULT_HIDDEN_WINDOW=1`: the game window opens hidden, so a headless test can run the real GPU renderer and read its frames back. |
| fed53e727 | Mui self-test command `open classic-video` (the classic Video Options gump). |
| wiring | The themed Options row, `exultmsg.txt` ids 0x1240-0x1243, `mui_config_keys.txt` rows, the manifest entry and the registry block. |

## Options and config keys

The themed Options window has a **GPU scaling** row in the Video page, under Scaler: **Automatic** (the default) or **Off**. It takes effect at the next start. The classic Video Options gump has no such row, as upstream.

| Key | Type | Default | Meaning |
|---|---|---|---|
| `config/video/scaler_gpu` | `auto`, `no` | `auto` | `auto` tries the GPU renderer; `no`, `off` or `0` always uses the CPU. Read at start-up. Overrides `scalefx_gpu`. |
| `config/video/scalefx_gpu` | `auto`, `no` | `auto` | Older name, used when `scaler_gpu` is not set. |
| `config/video/vsync` | 0 or 1 | 1 | Wait for vertical refresh. Was already in the table. |

All three are upstream's names and defaults. With `auto`, the GPU renderer is used even with the Point scaler; Point gives the same pixels on both paths (see below).

exultmsg ids: 0x1240 "GPU scaling", 0x1241 its help, 0x1242 "Automatic", 0x1243 "Off". 0x1244-0x124F free.

## Tests and proofs

Source: the retest report written for the 12 Dec run (M3 Pro, macOS 15, SDL 3.4.20, Metal). That report's folder, `.agents/tasks/gpu-scaling/`, is no longer in the project tree, so the results below are the ones recorded in the card's 12 Dec status update (`.agents/tasks/pm/cards/gpu-scaling.md`) and in the first version of this doc (commit d4da3975e).

- **Themed windows, every GPU scaler** (Hq2x, Hq3x, 2xBR, ScaleFX x Classic, Enhanced, Modern x scale 1, 2, 3 x Fit, Fill): no see-through layers, no black UI, no blurred UI in any of the 98 combinations.
- **Shaded light's colour overlay**: in clear weather, 0 pixels differ between the GPU renderer and Metal for every scaler compared. In weather, only animated pixels differ (sparkles, rain streaks, cloud-shadow edges), and two GPU runs that differ only in vsync differ in the same pixels.
- **Stock unchanged without a GPU**: headless, the branch matches the pre-#1066 base pixel for pixel on 128 of 192 screens; the rest differ only in sprite animation frames, as two runs of one binary do.
- `make check`, upstream's `imagewin/tests/run_gpu_tests.sh`, `tools/mui/tests/run.sh`, `textinput-run.sh` and `run-headless.sh 0x1E01` pass.

## Timings

Source: the 12 Dec bench report (folder gone, see above; table copied from d4da3975e). Rule 9 render kit, shaded light on at James's values, animation fps 20, headless with a hidden window (GPU on, Metal) or the dummy driver with `scaler_gpu=no` (GPU off). The machine was loaded (load 3-16), so p95 tails are noisy. p50/p95 ms, default threads:

| Size | Scene | GPU off | GPU on |
|---|---|---|---|
| 960x600 | night-still | 12.3/42.8 | 5.7/33.1 |
| 960x600 | night-walk | 5.7/23.3 | 3.7/13.3 |
| 960x600 | day-street | 9.4/25.5 | 5.1/25.7 |
| 960x600 | fight | 5.0/14.0 | 3.2/13.2 |
| 1146x480 | night-still | 5.4/14.3 | 5.6/21.6 |
| 1146x480 | night-walk | 7.5/23.8 | 5.6/31.6 |
| 1146x480 | day-street | 16.8/55.0 | 6.5/23.5 |
| 1146x480 | fight | 12.7/32.4 | 5.2/15.4 |
| 1720x720 | night-still | 12.1/33.7 | 9.5/44.2 |
| 1720x720 | night-walk | 11.5/30.1 | 10.1/37.4 |
| 1720x720 | day-street | 46.1/73.8 | 26.9/44.6 |
| 1720x720 | fight | 36.2/58.4 | 36.4/57.8 |

The p50 is equal or lower with the GPU on in 10 of the 12 cells. The two exceptions are each 0.2 ms higher, within noise: 1146x480 night-still (5.4 to 5.6) and 1720x720 fight (36.2 to 36.4). Several p95 tails are higher with the GPU on (for example 1146x480 night-still 14.3 to 21.6, 1720x720 night-still 33.7 to 44.2); these are within the noise of a loaded machine (load 3-16), so the PC figures decide it. The cells over budget (1720x720 day-street and fight, some p95 tails) fail the same way with the GPU off; they are the CPU shaded-light cost. Idle CPU was not measured properly (no quiet machine); the whole-run figures suggest the GPU path adds about 5 points of one core when lit.

### PC figures (SINGULARITY, RTX 5080): owed
Not measured. On 25 Dec 2026 the branch tip `9f3419fe9` was built on the PC with `build-branch.ps1 -Branch feature/gpu-scaling` (exit 0, `C:\sir\build-feature_gpu-scaling.log`). The bench then failed before running any scene: `run-bench.ps1 -Windowed -Size <size> -Secs 20 -EnvVars EXULT_HIDDEN_WINDOW=1 -Tag gpuscale-on|gpuscale-off -VideoXml "<scaler_gpu>auto|no</scaler_gpu>"` stops at its `ucc.exe` step. The mod snapshot on the PC emits a compiler warning (`restored/moonshade/s4_ghosts.uc:227`, `'if' condition is always true`), and the script's `$ErrorActionPreference = 'Stop'` under Windows PowerShell 5.1 turns that stderr line into a fatal error. No frame figures exist, so none are quoted. To get them: either fix that warning in the mod, or allow `run-bench.ps1` to treat ucc warnings as non-fatal. The planned run is 1080p, 1440p and 1720x720, GPU on (`auto`) against GPU off (`no`), both on the hidden-window GPU path, one size per call (`-Size` takes one value through `-File`).

## Known limits

- **Hq3x and ScaleFX at a window size that is not a multiple of 3** (for example 1280x800): the scaled picture is stretched a few pixels to fit. The GPU path stretches it point-sampled, the CPU path filtered, so the world looks slightly sharper on the GPU. At a whole multiple (1200x720) the two are identical. This is upstream's behaviour; we left it alone.
- The dummy software renderer used by headless runs has no custom blend modes, so shaded light's overlay there is 1 level darker on most lit pixels. That predates #1066.
- Not measured: PC (RTX 5080, D3D12 and Vulkan) frame figures (see "PC figures" above), a visible window with vsync on screen, a quiet-machine idle CPU run, and Linux (Vulkan) and Windows (D3D12, Vulkan) by hand. CI's scaler conformance jobs cover Vulkan and Metal.

## What's next

- Offer 72bdd6e78 (black screenshots) upstream, with James's OK (`.agents/tasks/gpu-scaling/upstream-candidates.md`).
- The 1720x720 day-street and fight budgets belong to the light pass (cloud cover map) or the Relit GPU pass, which can build on this GPU device.
- Re-run the PC bench once `run-bench.ps1` tolerates the ucc warning, with the same commands as in "PC figures", and replace that section with the table.
- A quiet-machine idle CPU run with `perf2/idle.sh` at the next integration bench.
