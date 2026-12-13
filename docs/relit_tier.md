# The Relit render tier
Edition: T (shared technology). Branch `feature/relit-tier`. Card: `.agents/tasks/pm/cards/relit-gpu-world-pass.md`.
An opt-in tier for strong graphics cards. The world is lit on the GPU with the look of Britannia Relit: sun and moon
shadows, lamp shadows, glow, a colour grade, a tilt-shift and a vignette. The CPU Shaded light stays the fallback and is
what you get with the option off, with no GPU renderer, or if anything in the GPU path fails.
## How it works
- The shaded-light recorder (`shadedlight.cc`) still records the frame: the unlit picture (palette indexes), height,
  facing and normal planes, the lights and the sun. With the option on and the pipelines built,
  `Shaded_light::relit_show` hands those to `Gpu_world::render` (`imagewin/gpuworld/gpuworld.cc`) instead of running the CPU
  light and colour passes.
- `Gpu_world` runs Britannia Relit's four passes on the SDL GPU device of the window's renderer (SDL 3.4, the device from
  upstream PR #1066): occlusion and blur per group of lights, lighting, then post (grade, tilt-shift, vignette, colour
  look table). The result is an SDL texture drawn over the game and under the gumps.
- Pipelines are made on a worker thread. Until `RELIT: ready` is logged the CPU path draws. A pipeline, texture or submit
  failure logs `RELIT: fallback cpu (reason)` and the CPU path takes over for good (until the option is toggled).
- The packing of planes and uniforms is plain C++ with no SDL (`gpuworld_core.*`, tested by `gpuworld_test`). Each pass is
  a self-contained shader with explicit inputs and outputs, so it can move to a compute pass later (policy rule 12).
- Shaders ship precompiled in three formats (`gpuworld_{spirv,metal,dxil}.h`, picked by `SDL_GetGPUShaderFormats`).
  `imagewin/gpuworld/compile_gpuworld.py` builds them; the `ci-relit-shaders` job checks the SPIR-V and Metal headers
  against the script and makes the DXIL (there is no `dxc` on the Mac).
- **Unchanged frames cost no GPU work.** `Gpu_world::render` keeps the uniform blocks of the last frame drawn. If the blocks
  are identical and no plane row, palette or look table changed, it returns at once and the output texture stays as it
  was (`cached_frames()` counts these). Nothing runs on a timer.
- **Lamp posts match the CPU path** (fix/lamppost-falloff). Lights whose `shaded_light.txt` row sets the soft flag (16;
  SI's lit lamp 526 at radius 12) reach the shader with radius x1.275 and gain x0.829, which brings Britannia Relit's
  falloff curve closest to the CPU path's soft curve (least squares, RMS 0.03 of the peak; `Gpu_world_core::soft_radius`,
  `soft_gain`). The shaders are unchanged. Rows with the hidden flag (8; SI's lamp disc 440) are not drawn while shaded
  light is lit, which covers the Relit route as well (`Shaded_light::hides`).
## Why this design
Rule 13: it builds on #1066's GPU device and shader chain, the recorder, `environment.txt` materials, `Lut_look` tables and
the `<PATCH>` override convention. The only new data file is `relit_look.txt`, because the sky, sun and grade constants
have no existing home. Our sun model is kept (James, 12 Dec: "your GPU tier is better than relit"), so the GPU and CPU
shadows fall the same way.
## Config
| Key | Default | Meaning |
|---|---|---|
| `config/video/relit/enabled` | no | The tier. Needs shaded light on with its colour option, and the GPU renderer (`scaler_gpu` auto or yes). Options row "Relit light (GPU)" (ids 0x1220-0x1221). |
Debug environment: `EXULT_RELIT_FAIL=pipeline` forces the fallback. The keys `quality`, `occlusion_scale`, `sun_steps` and
`grade` reserved in the registry are **not built** (see "Not done").
## relit_look.txt
Bundled per game (`data/{bg,si}/relit_look.txt`), or replaced whole by `<PATCH>/relit_look.txt`. One key per line, numbers
in linear light: `sky sky_night bounce bounce_night sun sun_low fog` (R G B), `grade_dark grade_light grade_dark_night
grade_light_night` (R G B and a fourth number), `sun_gain moon_gain tilt_shift vignette` (one number; 0 turns tilt-shift and
vignette off). A bad line ignores the whole file: `RELIT: ... relit_look.txt: line N: why`, then the bundled copy is used
for a bad patch file, or the built-in values (the same as the bundled ones) for a bad bundled file. No file means the
built-in values. The file is read only while the option is on.
## Edition and wiring
Edition T. Wired in the wiring commit (66af8ee08): `Makefile.common`, the msvc project and filters, the iOS project, `data/mui_config_keys.txt`,
`data/exultmsg.txt`, the Options row, the settings manifest (`display/relit`, graphics/light, cost gpu), `AUTHORS`. The
autotools lists were added with the module. `data/{bg,si}/flx.in` and the resource names came with the data file.
## Tests
- `make check`: `gpuworld_test` (planes, overhang, material table, lights, `Fill_frame`, the `relit_look.txt` parser with
  ten malformed cases, sky and moon values, the look-table mix).
- `tools/sir/relit-scenarios.sh [-b BASE_EXULT]`: option off (no `RELIT:` line, and the base binary's picture), no GPU
  device, `scaler_gpu=no`, `EXULT_RELIT_FAIL=pipeline`, one light-pass thread, and a corrupt `relit_look.txt`. Windowed
  (the tier needs a GPU device); a scratch config and folder per run.
- `tools/sir/relit-geometry-test.sh`: no bent paths at 960x600, 1146x480 and 1720x720, day and night. Windowed; CI can run
  only its `--self-test`.
- `tools/sir/relit-parity.py`: the look targets on the four approved scenes (`.agents/tasks/relit/tier/calibration/approved/`).
- `tools/mui/tests/options-coverage.mui` and `options-manifest.mui` count the new row (172).
## Timings against the budget (policy rule 9b)
Budget: p50 <= 8 ms and p95 <= 16 ms at 1080p, p50 <= 16 ms at 1440p on James's PC (RTX 5080, Ryzen 9800X3D); the Shaded
tier keeps the rule 9 budgets on the MacBook.
**Not measured.** The Mac was under a load average of 40 to 70 for the whole of this step (the rule is a load below 4 and the
bench lock), so no benchmark was taken and the R0 figures (16.9 ms of 24 ms for occlusion at 960x600, 40.8 of 54 ms at
1720x720, on a loaded machine) are upper bounds only. **Not measured on the 5080** either: the PC address was not confirmed, and the four
budget scenes need the private mod cloned on the PC. `.agents/tasks/relit/tier/pc-bench-commands.md` has the commands.
Cold pipeline compile: 4 ms for Metal pipeline creation (the driver's real shader compile may be lazy; check the first
lit frame). AMD and Intel are unmeasured.
## Proofs
- Option off: no `RELIT:` line and the recorder is untouched (no new planes are recorded; FEAT-002 deviation 1). The scene
  logs of `run-headless.sh 0x1E01` match the base binary apart from paths, pids and revision (FEAT-001, FEAT-002).
- Fallbacks (`relit-scenarios.sh`, Black Gate, noon street, 960x600, Metal, 12 Dec): no GPU device (SDL dummy video), `scaler_gpu=no`
  and `EXULT_RELIT_FAIL=pipeline` each log `RELIT: fallback cpu` and the last two give the CPU picture (mean abs difference
  0.07 and 0.26 per channel against the option-off screen, limit 2.0). One light-pass thread (`EXULT_SHADED_THREADS=1`): the tier
  still draws (`route gpu`). A corrupt `relit_look.txt`: logged, ignored, the tier still draws.
- Option off against the base binary: not re-run in the scenario script (the base build dumps no screen with the same
  data); the 0x1E01 log comparison of FEAT-001 and FEAT-002 stands.
## Not done, and what next
- `occlusion_scale` (occlusion at half resolution) and `sun_steps` (a cap on the sun trace) need a change in
  `occlusion.frag`/`trace.glsl` and so new SPIR-V, which only CI (glslang) can build. Not built, no config key. The frame cache
  above is the cost work that landed.
- Bloom, CRT, sea and weather passes: absent (`post.frag` binds no bloom textures).
- LUT looks while the GPU route draws: applied through the post pass as a 3D texture; `lut_wanted()` is unchanged.
- ASan+UBSan, TSan and `leaks --atExit` on `relit-scenarios.sh` (with the toggle case): clean (commands and results
  in the feature card). TSan found the pipeline worker never joined on quit, fixed by `Gpu_world::reap`. clang-tidy:
  not run (no binary on the Mac), left for the integration batch (rule 11).
- Vulkan and D3D12: the SPIR-V and DXIL build in CI; D3D12 pipeline creation is unproven until the PC run.
## Credits and licence
Source: https://github.com/britannia-relit/britannia-relit, branch `master`, commit `f2fdb21680d1b3383d1d5e1d78c749745df64479`
(parent `59d77e2`; their public history is those two commits).
Author: Britannia Relit <britannia.relit@gmail.com> (the repo owner is the GitHub organisation `britannia-relit`; the project site
names "Max, 3D VFX artist"). Licence: GPL-2.0-or-later (`COPYING`, "version 2 or later" in the file headers).

What is theirs: the six shader sources `occlusion.frag`, `blur.frag`, `lighting.frag`, `post.frag`, `frame.glsl` and `trace.glsl`
and their SPIR-V headers, copied unchanged apart from a `// clang-format off` first line on the `*.spv.h` files; the pass
sequence and bindings (`lightrender.cc`), the plane layout (`gbuffer.h`), the sky, sun and grade constants (`compute_sky()`,
used in `relit_look.txt`) and the SPIR-V to Metal step (`spv_to_msl.py`). Their copyright and licence headers are kept in the
copied files, and each file of ours that follows their code says so in its header.

What is ours: the data model (recorder planes, `relit_look.txt`, `environment.txt` materials, registry ids), the CPU fallback,
the async pipeline creation, the option, the tests and the DXIL and Metal headers made by `compile_gpuworld.py`.

What is not taken: their `gamerend.cc` and the rest of their game code, and their sounds (`data/relit_sounds/`, CC BY-NC 4.0).
The seasons, roof map, colour looks and moons use ideas from their public description only; no code or data.

Credit is in `AUTHORS`, in the `Co-authored-by` trailer and source line of the credit commit on `fix/relit-credits`, and in this
section. The source is public in renascence-engine/exult-renascence. If Britannia Relit would like the credit worded differently,
change it here and in `AUTHORS`.

Our commits it covers: a1ab8a8bc 06f1d7cfe 23b6c9cc5 939fa8807 a6d3f25c1 3b8389f8d d5128673e fb6cb843f 388635abc 29a525d5e
bb2373947 1ab35ad92 821573382 860ab8162 37546597d 111f930cc 26c6112e2 4824bcb25.
