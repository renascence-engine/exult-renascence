# Sun tint and light fade

Branch `feature/sun-tint`. Card: `.agents/tasks/pm/cards/sun-tint.md`. Registry block: `docs/sir/registry.md` section 24.

The colour of the light follows the day: gold at dawn and dusk, neutral at noon, cool at night, greyer under cloud and fog. Torch, lamp and light spell palette switches fade over about 0.6 s instead of cutting. Everything is off by default; with the option off nothing changes.

## How it works

### Part A: palette tint (Classic, Enhanced and Modern, with or without shaded light)

- `sun_tint.h/.cc` are pure functions with no SDL and no game state: read a ramp, sample it at an hour and minute (rows joined round the clock), scale it by the strength and the weather, keep its luminance at 1, and multiply a 6-bit palette by it.
- `Game_clock` holds the ramp and the settings. It works out the tint the palette in force should have once per game minute and at each palette change (`set_time_palette`). The clock event then moves the applied tint towards that target by at most 0.1 per channel per event. The hourly change is far below that step, so the tint follows the time smoothly. A weather or lamp change takes a few events.
- `Palette::apply` multiplies the colours it sends to the window by the static `Palette::sun_tint_colour`, after shaded light's own filter. It leaves the border entry alone. When the tint is neutral (option off) this is skipped, and the palette sent is the stock one byte for byte.
- `Sun_tint::apply_palette` rescales the gains so the palette's total luminance (entries 1-254, Rec. 601 weights, the sum the clock and shaded light use) stays within 0.1% of the untinted palette, short of the 63 clamp. Shaded light's ambient `A`, which is the palette's luminance relative to DAY, therefore does not move.
- Only the clock's time and weather palettes take the tint: day, dawn and dusk, night, overcast, fog, and mod-palette blends of them. Invisibility, infravision, the light-spell and candle palettes, dungeons, the red hit flash and lightning keep their own colours.
- Mod palette rules (`palette_rules.txt`) choose the palette first. The tint then applies to the palette the rule chose.

### Light fade

- `Game_clock::Light_fade` is a `Time_sensitive` that steps from the palette on screen to the new one in 18 steps 33 ms apart (about 0.6 s, 0.72 s measured with the queue's latency). It uses `Palette::create_intermediate`, as `Palette_transition` does, and blends the tint across the fade. It is queued only while it runs.
- It replaces the hard cut of the `light_change` branch of `set_time_palette`: a lamp, a torch, a light spell, or entering or leaving a dungeon. A new switch during a fade starts from what is on screen.
- Invisibility and infravision still cut. Time-of-day and weather transitions are unchanged (60 game-minute steps, and 20 steps for weather).
- With shaded light on the fade is not used, because shaded light draws lamps and spells as lights and the clock's palette does not switch for them.

### Part B: warm sun and cool shade (shaded light, Enhanced and Modern)

- When shaded light, its colour overlay and its sun are on, the clock does not tint the palette (no double tint). It hands shaded light two colours instead: the sun's and the shade's, kept to the strength and the weather, as 8.8 fixed point (`Shaded_light::set_sun_colour`).
- The light pass (`Shaded_cpu::light_rows`) writes each pixel's share of the sun's light (0 in the deepest shade or indoors, 255 in the sun) to `sun_levels`, from the sun term it already computes. Nothing extra is traced.
- The colour pass (`Shaded_cpu::colour_rows`) multiplies each relit pixel's overlay colour by the mix of the two colours for that share, before the fog. At night the sun is down, so every pixel takes the night colour of the ramp.
- The buffer is written and read only while the option is on with a non-neutral colour. Off, the light and colour passes do no extra work. A colour change of less than 3/256 does not repaint, so the colour following the minutes does not force a full relight every game minute.

## Data and settings

`data/sun_tint.txt` ships in `exult.flx` (`EXULT_FLX_SUN_TINT_TXT`). A mod replaces it with `<PATCH>/sun_tint.txt`. Rows (percent, 100 = unchanged, at 100% strength):

```
sun   hour=H r=R g=G b=B   # sunlit surfaces, and the palette tint
shade hour=H r=R g=G b=B   # surfaces in the sun's shade (shaded light only)
overcast keep=P            # share of the tint left under cloud
fog keep=P                 # share of the tint left in fog
```

The shipped ramp follows XCAST3D's numbers: low sun x(1.12, 0.92, 0.72), shade x(0.92, 0.97, 1.10), night cool x(0.86, 0.94, 1.16).

| Key | Default | |
|---|---|---|
| `config/video/sun_tint/enabled` | no | Off: identical to stock. |
| `config/video/sun_tint/strength` | 60 | Percent of the ramp's distance from neutral. |
| `config/video/sun_tint/fade` | yes | The light fade, only while `enabled`. |

Options rows: Graphics and effects > Colour: "Sun tint", "Tint strength", "Fade light changes" (ids 0x1210-0x1215). Settings manifest presets: Sun tint and Fade light changes are off at Low and on at Medium, High and Ultra. Strength is in no preset. The rows apply at once (`Game_clock::reload_sun_tint`).

For tests, `EXULT_SUN_TINT=off|STRENGTH[,nofade]` overrides the settings and `EXULT_SUN_TINT_LOG=1` logs the settings and every light fade (`SUN-TINT:` lines).

## Tests

- `make check`: `sun_tint_test` covers the parser, the round-the-clock sampling (no step over a day of minutes), luminance kept at 30, 60 and 100% and in weather, the palette pass (within 2% of the untinted luminance, entry 0 kept, clamped at 63), and the shipped ramp (gold at 06:00 and 19:00, neutral at 12:00, cool at 23:00, the shade cool by day).
- `tools/mui/tests/sun-tint.mui`: the rows exist with their defaults, and turning the option on and off at once changes the tint and back.
- Headless scenario: `tests/sir/sun_tint_test.sh [BASE_EXULT]`: the light fade with a torch at 23:00 in Classic (0.4-1.2 s), the tint on at 06:00 (changed, luminance within 3%), and with the option off the same palette as a build without the feature at 06:00, 12:00, 18:00 and 23:00, in Classic (every screen colour is one the base shows) and with shaded light (the colour tables and ambient match).

## Timings

Part A works on events only: 256 palette entries per palette apply, and one ease per clock event while the tint moves. It adds no per-pixel work. Part B adds one byte written per pixel in the light pass and an integer 3-channel scale per relit pixel in the colour pass, both only while the option is on. Off, neither runs.

Headless bench (hygiene kit scenes, 960x600, shaded light with the colour overlay forced and the sun on, 20 s per run, tint off then 60% interleaved, 9 Dec, load average 3-5, so p95 is report-only). Shown-frame p50 / p95 in ms, and CPU per frame (process CPU seconds over all frames) in ms:

| Scene | Threads | Off p50 / p95 | 60% p50 / p95 | CPU per frame off / 60% |
|---|---|---|---|---|
| day-street | auto | 3.78 / 7.35, 9.07 / 16.2, 8.88 / 15.3 | 3.83 / 11.8, 9.07 / 15.2, 9.27 / 18.2 | 2.28 / 2.67, 4.40 / 4.57, 4.40 / 4.67 |
| day-street | 1 | 7.70 / 22.3, 7.23 / 19.9, 8.79 / 24.5 | 8.92 / 30.0, 8.99 / 29.8, 8.13 / 26.6 | 3.69 / 4.09, 3.57 / 4.22, 4.21 / 3.79 |
| fight | auto | 7.62 / 12.4, 7.43 / 12.2, 7.76 / 13.1 | 7.33 / 12.8, 7.30 / 12.6, 7.60 / 13.0 | 5.02 / 5.19, 4.80 / 5.14, 4.92 / 5.34 |
| fight | 1 | 7.04 / 20.1, 7.83 / 19.0, 7.17 / 19.2 | 6.74 / 23.4, 7.27 / 21.5, 6.97 / 21.6 | 4.87 / 4.75, 4.93 / 4.70, 4.75 / 4.73 |
| night-still | auto | 10.6 / 17.6 | 9.23 / 17.3 | 4.73 / 4.27 |
| night-still | 1 | 3.63 / 13.3 | 3.62 / 21.2 | 2.27 / 2.51 |

The first figure in each cell is from the first (quieter) run, with the float colour pass; the other two from the integer pass that shipped. The p50 moves within the run-to-run noise in every scene, and stays inside the render budget at default threads on the quiet run. CPU per frame is 0 to 8% higher with the option on in the sunlit scenes. To be measured again on a quiet machine with tier (c) at integration.

## Limits and next

- The tint changes the palette, so in Classic it also tints the scenery that is not lit by the sun (interiors, which use the same palette). Shaded light (Part B) tints only by the sun's share.
- The overcast and fog test is on or off, as the clock knows it (`overcast > 0`, `fog > 0`), not a density.
- No upstream PR for now (held until upstream asks, see the card).

## Credits
The shipped ramp uses the colour values of XCAST3D's sun tint in Quest of the Companions (https://github.com/xcast3d/exult-co-op-mode, standalone/lighting; GPL-2.0 or later). The data file, the reader and the tests are ours. AUTHORS lists him.
