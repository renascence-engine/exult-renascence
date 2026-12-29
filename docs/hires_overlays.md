# Hi-res overlays (party health display and shortcut bar)
Branch `feature/hires-overlays`, cut from `sir-integration` 012cb9988 (batch 21; transitional exception: needs shortcut bar v2, the Edition's UI layers and runtime TTF). Card: `.agents/tasks/pm/cards/hires-overlays.md`. Registry block: `docs/sir/registry.md` section 31 (ids 0x1380-0x138F). Edition T.

James plays on a 3840x2160 TV with a 960x540 game area (4x). The party health display (`Face_stats`) and the shortcut bar (`ShortcutBar_gump`, and the Edition's `Custom_bar`) were painted at game resolution and blown up 4x, so their art and bars were blocky. With **Options > Display > Hi-res overlays** on, in the Enhanced and Modern styles, both are painted at the screen's own resolution. Off by default; off, in Classic, or with no art set, they are painted exactly as before.

## What Exult already had (rule 13)
- `Image_window::create_layer` with `layer_set_ui_kind(UiLayerMenus)` makes a layer drawn 1:1 at display resolution, and `layer_set_dest` places it. Themed menus (`Mui_window`), runtime TTF text and the themed gump skins (`Gump_skin`) already paint into such layers. The overlays use the same kind of layer, sized to the HUD's display rectangle, not the whole screen.
- `layer_set_index_argb` gives a layer its own 256-entry ARGB table, so the overlay layer carries the art set's palette plus the bar and backing colours, with real alpha. No 32-bit layer was needed (the colours fit, see Known limits).
- `Gump_manager::render_gump_part_to_layer` already computes each HUD part's display rectangle (anchoring, the HUD size setting, mode 3's two columns). The native pass takes that rectangle as it is, so placement follows every existing setting.
- `Custom_bar` already repaints only on events (`needs_layer_render`), and the stock bar and the party display repaint when the gumps repaint. The native pass runs at exactly those times; it adds no timer or polling.
- The engine's scalers (`imagewin/scale_2x.h`, hq2x/3x/4x, xBR, ScaleFX shaders from #1066) scale the whole screen. Scale2x/Scale3x are the AdvanceMAME algorithms the `scale_2x.h` family comes from; the overlay code uses them per sprite, offline in the art tool and at run time for game art.
- Data follows the `<PATCH>` override pattern of `seasons.txt` and `moons.txt`: a bundled set in `exult_bg.flx` / `exult_si.flx`, replaced by `<PATCH>/hires_overlays.flx`.

No upstream PR or issue covers hi-res HUD overlays (searched 12 Dec). Nothing in Exult maps "this HUD's game-pixel rectangle" to "a native layer with art at a chosen scale", so that is the only new piece; the layer API is unchanged.

## How it works
- `Gump_manager::render_gump_part_to_layer` asks `Hires_overlay::wanted(window)` for a HUD gump. That is a cached bool (the option, read once and again on `refresh_config()`), then the window's style (`Mui::window_style("shortcutbar" or "facestats")`; Classic returns false), then whether an art set loaded. False: the stock path, unchanged.
- True: the gump's game-resolution layer is still made, placed and cleared (it keeps hit testing and input as they are), but the gump's `paint()` runs inside a `Hires_overlay::Pass`. The pass makes (or reuses) a `UiLayerMenus` layer the size of the part's display rectangle and sets `Hires_sink::current()`.
- `Hires_sink` (`shapes/Hires_sink.h`) is the one hook in shared drawing code: `ShapeID::paint_shape` and the HUD paint code test `Hires_sink::current()` (a static pointer, null outside a pass) and hand the drawing to the sink. Geometry stays in game pixels; the sink multiplies by the layer's ratio (display pixels per game pixel).
- Shapes: the sink looks up (file, shape, frame) in the art set at the scale nearest the ratio and draws it 1:1, or resampled when the ratio is between sets. A shape with no entry (a face, an item icon, a mod's art) is taken from the game's own files and scaled with Scale2x, Scale3x or Scale2x twice (whichever is nearest), then resampled to the ratio. So a missing entry still looks smoothed, never blank. Sprites are cached per (file, shape, frame, ratio); the cache is cleared at 512 entries or when the set changes.
- Stat bars (`Stat_bar::paint`): drawn in code by `Hires::layout_bar` (pure): a 1 native-pixel dark edge round the fill and a gradient of up to six steps (`Hires::bar_steps(fill.h, 6)`, `Hires_overlay.cc`) from the stock bar colour (lighter on top, darker below). The colour comes from the stock palette index (red, green, blue), not from art.
- The bar frame art (`hp_bar.shp`), the status badges (`fs_badges.shp`) and the stock bar's icons (`shortcutbar.vga`) are in the bundled set.
- `Custom_bar` backing, lines, plates and focus ring: the same rectangles as at game resolution, filled at native resolution in the style's own colours (`set_index_colour`). Text (slot keys, counts, "C", the character button) is drawn with the runtime fonts (`Mui_fonts`, sans bold) into a second native layer, made only when there is text.
- Status outlines round a portrait (hit, charmed, paralysed, protected, cursed, poisoned) are drawn round the scaled sprite, one game pixel thick.
- The shortcut bar keeps its opacity (`config/gameplay/menu_opacity`) and its z order; the live-windows layer order is unchanged.
- A HUD part that goes empty (mode 3 with the party shrinking, or fewer than two parts) calls `Hires_overlay::hide(g, part)` (`Gump_manager.cc`, in `render_gump_part_to_layer`) so the native layer never keeps showing departed members. Review found this as a blocker; the scenario that covers it failed 12/1 with the fix reverted and passed with it (`.agents/tasks/hires-overlays/review.md`).
- Turning the option off hides the native layers at the next HUD paint; `Gump::free_render_layer` destroys them with the gump's own layers.

## Data: `hires_overlays.flx`
A FLEX file (`Hires_assets.h`):
- record 0: the palette, 256 x RGBA (index 255 transparent). Indices 0-191 are the set's; 192-254 are filled per pass with the bar, backing and fallback colours;
- record 1: the manifest, text rows `source shape frame scale record` (`#` comments). Sources: `shapes`, `gumps`, `paperdol`, `sprites`, `faces`, `exult` (exult.flx), `game`, `shortcut` (shortcutbar.vga), numbered as the engine's `ShapeFile`;
- every other record: one sprite, `u16 w, u16 h, s16 hotx, s16 hoty` (little endian, art pixels at that scale), then `w*h` palette indices packed with PackBits.

A set that is truncated or malformed does not load (one message, the stock path); a damaged sprite record falls back to the game art.

Bundled: `data/bg/hires_overlays.flx` (23 sprites, 69 colours, 37 KB) and `data/si/hires_overlays.flx` (25 sprites, 76 colours, 40 KB), each at scales 2, 3 and 4, packed into `exult_bg.flx` / `exult_si.flx` (`files/hires_overlays`). `<PATCH>/hires_overlays.flx` replaces the bundled set (read while the option is on).

### The art tool (`tools/sir/hires/`)
`make_hires.py` reads the shapes named in `hires_overlays.txt` (the bar frame and badges, every icon in `gump_info.txt`'s `shortcutbar_icon` section, every head in `paperdol_info.txt`, the tool shapes in `shortcut_items.txt`), scales each 2x, 3x and 4x with Scale2x/Scale3x, builds one palette of at most 192 colours (`quantise.py`; the scalers never blend, so the set holds the game's own colours) and writes the FLEX (`pack_flx.py`). `stills.py` renders a review sheet.

```
# The bundled set: only art Exult ships itself
tools/sir/hires/make_hires.py --bundle --game si --static "<Serpent Isle>/STATIC" --data data --out data/si/hires_overlays.flx
# A full set for a player's or a mod's own patch folder, from their own game files
tools/sir/hires/make_hires.py --game si --static "<Serpent Isle>/STATIC" --data data --out "<mod>/data/hires_overlays.flx"
```
Faces and item icons belong to the original games, so the bundled sets leave them out and the engine scales them from the player's own files at run time with the same Scale2x/3x. A full set made without `--bundle` gives the same pixels, decoded once instead of scaled; hand-cleaned frames go into such a set. Black Gate's paperdoll heads come from Serpent Isle's file when it is installed and from `bg_paperdol.vga` otherwise, with different numbers, which is a second reason to leave faces to run time.

Scaler licences: Scale2x/Scale3x (AdvanceMAME) are GPL-2.0-or-later. xBRZ is GPL-3.0-only and is not used.

## Config keys and ids
| Key | Values | Default | Notes |
|---|---|---|---|
| `config/video/hires_overlays/enabled` | `yes`, `no` | `no` | Options > Display, row "Hi-res overlays" (0x1380, help 0x1381). Applies at once. Stored in every style; acts only in Enhanced and Modern. |

Environment: `EXULT_HIRES_OVERLAYS=1|0` overrides the key (test hook). Manifest row `display/hires_overlays` (group look/hud, no preset values).

Test commands (headless, `shortbar hires ...`): `clear`, `paint`, `game-area W H`, `facestats on|off`, `report`, `expect-passes|expect-sprites|expect-fallbacks yes|no`, `expect-scale N`, `expect-rect W H`.

## Tests
- `make check`: `hires_overlay_test` (scale choice, PackBits, truncated and malformed sets, missing entries, Scale2x/3x, resample, bar layout clamps, zero size, huge scale).
- `tools/mui/tests/hires-overlays.mui`: off by default, on in Enhanced and Modern with the stock and the custom bar and the party display, Classic ignores the key, no pass while nothing changes, off again.
- `tools/mui/tests/hires-overlays-tv.sh` (runs `hires/tv.mui`): the UI layers on Auto as on James's TV; 3840x2160 with a 960x540 game area picks the 4x art, 1920x1080 the 2x, 2880x1620 the 3x.
- `tools/mui/tests/hires-overlays-off.sh BASE_WORKTREE`: the stock-unchanged proof (below).
- `tools/mui/tests/frame/hires-overlays.mui`: the UI frame counter script (Timings).

## Stock unchanged
`hires-overlays-off.sh ../sir-batch21` runs `hires-overlays-off.mui` three times with the base build (012cb9988) and three times with this build, standing in a still room so runs repeat, and compares the shortcut bar (top 300 rows) and the party display (bottom 120 rows) of eight shots: option off in Classic, Enhanced and Modern with the stock bar and with the custom bar, and option on in Classic with each bar. Result: every shot matches the base with 0 pixels different.

## Timings (rule 9, UI budget)
Smoke run, not a bench measurement: the bench kit's `go-ui.sh` failed to start on 12 Dec (the mod's test usecode did not compile: `michelle_extra.uc` missing, not this feature), and the machine was not quiet (load 15-25 from other streams), so the numbers below carry that noise. The bench-lock measurement is at integration for the batch (rule 9, tier c).

Run: `tools/mui/tests/frame/hires-overlays.mui` through `run.sh` with `EXULT_UI_FRAME_TIMING=1`, Modern, the custom bar with quick slots and the party display, `UI_HOLD=120 UI_STEPS=3`, the default start scene (not Fawn at night), option off and on. Whole frame and UI paint are the frame counter's `UI-REPAINT` and `UI-PAINT` (the native pass is counted in UI paint).

| Size | Phase | Off: frame p50/p95 ms | On: frame p50/p95 ms | On: UI paint p50/p95 ms | Repaints off/on | Budget |
|---|---|---|---|---|---|---|
| 960x600 | act | 1.69 / 2.86 | 3.47 / 4.49 | 0.47 / 0.51 | 9 / 9 | 16 / 25, paint 1 / 2 |
| 960x600 | open | 1.16 / 1.28 | 3.05 / 3.35 | 0.19 / 0.29 | 8 / 9 | first paint 40 |
| 960x600 | hold | 1.56 / 3.57 | 2.79 / 6.56 | 0.19 / 0.32 | 32 / 34 | |
| 1146x480 | act | 1.03 / 1.56 | 2.57 / 6.48 | 0.39 / 0.54 | 7 / 10 | 14 / 25 |
| 1146x480 | hold | 0.99 / 1.78 | 2.68 / 4.01 | 0.19 / 0.32 | 31 / 34 | |
| 1280x800 | act | 1.67 / 2.34 | 3.15 / 4.17 | 0.29 / 0.46 | 9 / 9 | 20 / 40 |
| 1280x800 | hold | 1.69 / 4.35 | 3.46 / 5.56 | 0.20 / 0.31 | 34 / 34 | |
| 3840x2160 | act | 18.02 / 23.45 | 14.61 / 15.87 | 0.30 / 0.58 | 15 / 13 | (none set) |
| 3840x2160 | hold | 19.84 / 41.26 | 33.10 / 129.67 | 0.37 / 0.85 | 82 / 76 | (none set) |

- Every budgeted cell is inside the UI budget, and the overlay's own paint is at most 0.54 ms p95 at the budget sizes (0.85 ms at 4K).
- The 4K hold p95 is noise under load (one run per cell; act at 4K is faster with the option on).
- A native pass at 4K with the UI layers on Auto (`hires-overlays-tv.sh`, `shortbar hires report`): 130 us mean cold (sprites decoded and scaled on the first pass), 190 us mean, 202 us max over the next passes. The party display's layer is 352x172.
- Hold repaints: the default start scene animates (water), so the stock HUD repaints in hold too (31-34 times in 244 frames). The option adds no repaint of its own (the same counts within one or two); the native pass runs only when the stock path would have painted.
- Option off or Classic: one cached bool test per HUD paint; the stock-unchanged proof shows identical pixels.

## Integration results (batch 24, recorded in `.agents/tasks/batch24/batch-results.md`; batch 25 repeats the leak counts)
Rule 10 and 11 checks run once for the batch, on merge 63e360709:
- ASan + UBSan: zero reports on `hires-overlays.mui` and `hires-overlays-off.mui` (14 MUI scripts, 296 pass, 0 fail) and on `run-headless.sh 0x1E01` (PASS, 0 FAIL). No threads are added, so no TSan.
- `leaks --atExit` (Mac, release): `hires-overlays` 3 leaks (672 B, the same 3 as the options scripts); `hires-overlays-off` 285, the usual world-teardown class. No new leaks; batch 25 reports the same numbers.
- clang-tidy: 35 new warnings, all in `gumps/Hires_overlay_test.cc` (style classes: simplify-boolean-expr 19, use-anonymous-namespace 10, include-cleaner 4, const-correctness 1, implicit-bool-conversion 1). Bug-class warnings: 0. Compiler warnings at -Wall -Wextra: 13 in the whole build, the same as batch 22, none in new code.
- UI budget (frame script, head only): UI paint with the option on p50 0.16 to 0.54 ms, p95 0.17 to 0.89 ms against limits of 1 and 2 ms; off 0.02 to 0.12 ms. Hold repaints 26 to 39 off, 28 to 37 on.
- Render budget: the matrix (4 scenes, 2 sizes, default and 1 thread, option off) showed no consistent regression, but the machine was not quiet (load 2 to 6), so it is not a signed-off pass; the batch report recommends a rerun on a quiet Mac or the PC.
- Stock unchanged: `hires-overlays-off.sh` against the batch 22 build, three runs each, every screenshot 0 px different. CI (Format check, ci-linux, ci-macos, ci-windows, ci-msvc) green on `fix/batch-24-ci`.
The conversation face has its own option and doc: `config/video/hires_overlays/conversation_faces`, `docs/hires_conversation_portraits.md` (it reads `faces` rows from the same file, with per-sprite palettes).
## Known limits
- One overlay layer is 8-bit indexed: 192 colours for the art set, 63 made per pass. The bundled sets use 69 and 76. A full set with every face (172 colours for Serpent Isle) still fits; past 192 the tool merges the nearest colours. If hand-cleaned art ever bands, the fallback is a 32-bit layer variant, a shared `imagewin` change that goes back to Kiro first.
- The HUD's size follows the UI layer settings (`config/video/ui`). With the default fixed UI frame (420x263, "Full") the HUD on a 4K screen is about 10.8 display pixels per game pixel, so the 4x art is resampled up by 2.7 (still far finer than the 10.8x blow-up before). On Auto (James's settings) the ratio is the game area's, 4 at 960x540 on 4K, and the 4x art draws 1:1.
- The party display repaints when the gumps repaint, as the stock one does; each native pass refills the layer (cached sprites, so a pass is cheap; see Timings).
- Run-time scaling uses Scale2x/Scale3x, not hand-cleaned art. Hand-cleaning faces needs a full set in a patch folder.
- `feature/health-bars` (foe bars) was merged in batch 22, before this feature (batch 24), but the two were not run together in one scenario. They share no code: foe bars are drawn on the world in `Game_window::paint_health_bars`, outside any HUD pass, where `Hires_sink::current()` is null. A merge-tree test against `feature/health-bars` gives the same conflicts as the base (all from the different base of that branch), none from this feature.
- The classic stock Options gumps have no row (themed Options only, as the other Edition rows).

## What's next
- A clean-machine render budget run and the bench-lock UI run (the timings above are smoke runs).
- Hand-cleaned 4x frames for the bar frame, the badges and the stock bar icons (a stills page for James).
- A full per-game set for the faces, in the mod's patch folder, once the art is cleaned.
- Re-check with `feature/gpu-scaling` when it lands (the overlay layers are display-resolution already).
- Upstream: once the UI layer work is upstream, offer `Hires_overlay`, the reader and the option as a small PR, off by default.
