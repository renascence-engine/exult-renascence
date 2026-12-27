# UI text size: design
**Edition:** T (shared technology). **Branch:** `feature/ui-font-size` (tip `74e427f80`, merged into sir-integration as `ca20cae0c`, batch 25). **Key:** `config/gameplay/ui_text_scale` (percent, 60-150, default 100).
This is the design document. [ui_text_size.md](ui_text_size.md) is the shorter reference written with the feature; the two agree.
## Why
James, 16 Dec: "i want the menu ui to have resizable fonts (this includes the menus the journal, the bestiary etc.) im finding the fonts are too large in those sections". Menu size already scales a whole window. This feature scales only the text, so a window keeps its size while its text grows or shrinks.
## What it does
Options, UI page, **Text size**, under Menu size (`row("text_scale", ...)` in `gumps/Mui_options_model.cc`). Steps: 80, 90, 100 (default), 110 and 125%. A stored value between 60 and 150 that is not a step is kept and shown as an extra step (`Mui_options_model.cc`, the `text_scale` branch). The setting applies at once, with no restart.
It reaches every themed (Mui) window: Options, the quest journal with the Bestiary and Library, the world map labels, the conversation panel, the party inventory and containers, paperdoll stats, books and tooltips. Classic's original gumps do not use `Mui_fonts` and are not touched. Text size works in Enhanced and Modern (batch 25 results, "How to turn the new options on").
At 100% every Mui window is drawn as before. Batch 25's stock-unchanged proof (70 headless shots, `light2/pngdiff.py`) found Enhanced and Modern windows pixel-identical to batch 24, except the Options scroll-bar thumb (the list has two more rows in that batch, Text size and Detailed world map) and two panels that differ between two batch 24 runs by the same amount (the speaking NPC's portrait frame, the Journey log's clock line).
## How it works
There is no new font system (engineering rule 13). The feature sits on the mechanism that already existed: `Mui_fonts::pick(face, px)` takes the theme role's pixel size times the menu scale and returns a font.
1. **The percent.** `Mui_theme::text_percent()` (`gumps/Mui_theme.cc`) reads `config/gameplay/ui_text_scale` and clamps it to 60-150. `Mui_theme::text_mul()` (`gumps/Mui_theme.h`) is that percent divided by 100.
2. **Every pick site multiplies by it.** Pixel size = role px x menu scale x `text_mul()`, at: `Mui_painter::font` (`gumps/Mui_painter.cc`), `Gump_skin::text` (`gumps/Gump_skin.cc`), the inventory layouts (`gumps/Inventory_gump.cc`), the conversation layout (`gumps/Mui_dialogue.cc`), books (`gumps/Mui_book.cc`) and the widget that sizes its own font (`gumps/Mui_widgets.cc`). At 100 the multiplier is 1.0f, so each site computes what it did before.
3. **Controls grow with the text above 100%.** `Mui_painter::control_px(ref)` returns `max(px(ref), px(ref * tmul))`. Below 100 it equals `px(ref)`, so rows keep their size and the text shrinks inside them; above 100 the row heights grow by the same factor. Widgets in `gumps/Mui_widgets.cc` take their control and row heights through it. `Mui_painter` reads the multiplier once, in its constructor (`tmul`).
4. **Live change.** `Mui_window::ensure_layers` (`gumps/Mui_window.cc`) already noticed a Menu size change. It now also compares `Mui_theme::text_percent()` with the window's stored `text_percent`, and on a difference recomputes the scale, marks the window dirty and resets its position.
5. **Fonts above and below 100%.** `Mui_fonts::pick` (`gumps/Mui_font.cc`) uses the run-time TrueType face whenever `ttf_on` or `text_percent() != 100`. The bundled bitmap fonts exist at only seven sizes (13, 16, 20, 24, 30, 36 and 48 px), so most steps would snap to a neighbour. TrueType gives the exact pixel size ([runtime_ttf.md](runtime_ttf.md)). At 100% the bitmap fonts stay unless `config/video/ttf/enabled` is on. If the TrueType file cannot be loaded, the face falls back to its bitmap font.
### Why a multiplier at each site
A single scale applied to the whole window (what Menu size does) cannot change the font alone. The pick sites are where the pixel size is decided, so that is where the multiplier goes. The cost is that a new pick site must remember to multiply; `expect-fonts-roles` in the self-test (below) catches one that does not.
## Data formats and config keys
| Item | Value |
|---|---|
| Key | `config/gameplay/ui_text_scale`, int, 60-150, default 100, `now` (applies live). Listed in `data/mui_config_keys.txt`. |
| Options row | id `text_scale`, `Mui_options_model.cc`. Steps 80, 90, 100, 110, 125. |
| Strings | `data/exultmsg.txt`: `0x13A0` "Text size", `0x13A1` its help ("... Text size other than 100% uses smooth fonts."). |
| Registry | `docs/sir/registry.md`, block `ui-text-size`, `0x13A0-0x13AF`; `0x13A0-0x13A1` used. |
| Data files | None. |
Batch 25 moved the world-map feature's strings out of `0x13A0-0x13A3` to `0x13B0-0x13B3` in the merge, because this feature owns the `0x13A0` block (batch 25 results, "What is in it").
## Tests
`tools/mui/tests/text-size.mui`, run by `tools/mui/tests/run.sh`: five steps, Enhanced and Modern, at 960x600, 1146x480, 1920x1080 and 3840x2160, on the journal (Quests, Bestiary, Library) and two Options pages, and a change of size with a window open. Two checks in `gumps/Mui_selftest.cc`:
- `expect-text-fits` fails on a single-line text taller or wider than its box, or a window off the display.
- `expect-fonts-roles` checks that each text is the role size times the text size; above or below 100 it also requires the exact size.
Recorded results: 404 pass, 0 fail (commit messages, and batches 25 to 28). The feature's review (`.agents/tasks/ui-font-size/review.md`) found no blocker, ran the tier (b) scripts, and took headless screenshots at 125% (Options/Combat 960x600, Bestiary 960x600, Quest Journal 1146x480) with no overlap.
## Timings against the budgets
The UI budget (window open, held, scrolled) was measured per batch, not per feature, so these numbers cover the whole batch and are a ceiling for this feature, not a measurement of it. The runs used the default 100%.
| Batch | Whole frame p50/p95 | UI paint | First paint | Repaints while held |
|---|---|---|---|---|
| 25 (`ui-summary.txt`) | at most 16.1/20.6 ms (limits 16/25, 14/25, 20/40) | at most 0.34 ms p50, 0.42 ms p95 (limits 1 and 2) | at most 36.6 ms (limit 40) | 0 |
| 26 | at most 14.1/17.3 ms at 960, 13.4/15.7 at 1146, 18.7/23.4 at 1280 | at most 0.47 ms p50, 0.49 ms p95 | at most 32.4 ms | 0 |
| 27 | 11.8/14.9 ms at 960, 11.4/14.6 at 1146, 15.9/18.2 at 1280 | at most 0.37 ms p50, 0.47 ms p95 | at most 36.5 ms (base 30.8) | not stated in the lines read |
Batch 28 did not rerun the UI budget (no UI code changed). Batch 25's run was on a machine that was not quiet (another exult was running, load 2.6 to 4.4), and batch 25 and 24 agreed within noise. All 48 batch 25 runs had `verify_paints=0`.
Other tier (c) results, batch 25 unless noted:
- **ASan + UBSan** (PC): 0 reports from the batch's code, including text-size (404 pass). The 6 UBSan reports were in stock `audio/AudioChannel.h`, which the batch does not touch.
- **leaks --atExit** (Mac): text-size 4 leaks, the common `Ireg_game_object` world-load leaks (batch 25). Batch 27 and 28 record text-size at 4 leaks, 896 bytes. No new leaks.
- **clang-tidy**: batch 25 reports 59 new style warnings, in `worldmap_hires.cc`, `quests/worldmap_render_test.cc` and `shadedlight.cc`, none in this feature's files; 0 bug-class.
- **Shaded budget:** this feature changes no render code, and batch 25 matched batch 24 within noise.
## Known problems and limits
- **Per-pick cost.** `Mui_fonts::pick` calls `Mui_theme::text_percent()`, a config-tree lookup, on every pick (`Mui_font.cc`), and `Gump_skin::text` calls `text_mul()` on every call (`Gump_skin.cc`). Only `Mui_painter` caches it. The UI paint numbers above stay far under the budget (at most 0.49 ms against 1 ms), so this has not been needed. The review raised it as a non-blocking note.
- **Picks that ignore the setting.** `Gump_skin::font_for`, `Hires_overlay` captions and `Mui_paperdoll::stats_text_w` do not multiply by the text size. Above or below 100 they now pick the TrueType face at their old size. `stats_text_w` measures without the multiplier, so the paperdoll stats panel can be a little narrow at 125% and its text elides (review note 2). The ui_text_size.md limit about the world map's marker captions is the same item.
- **Elision hides from the test.** `expect-text-fits` cannot see an ellipsis, so a truncated label passes. Journal paragraphs and the paperdoll, inventory and conversation windows are not covered by the script (review note 3).
- **Look change off 100%.** Any step except 100 uses TrueType, so at 80 or 90% the font face changes as well as its size. A way to keep the bitmap font at those steps would change the look, and was left for James (card, developer notes).
- **Options row order.** The row is inserted before `conversation_scale`, not appended, and the last commit mixes code with wiring files (rule 5 ordering). Recorded in the review, not changed.
- **Per-window override** (the journal is the densest window) is not built.
- `scan_config_keys.py --check` reported 2 `palette_rules` keys not in the table before this branch (card); not from this feature.
## What's next
- A per-window size, read through the existing `window_style` pattern, with the key `config/gameplay/ui_text_scale/<window>`, if the journal wants its own size (ui_text_size.md).
- Cache the percent once per paint or on change, if a UI paint measurement ever needs it.
- Cover the journal paragraphs, paperdoll, inventory and conversation windows in `text-size.mui`, and make `expect-text-fits` report elision.
- Decide with James whether 80 and 90% may keep the bitmap font.
- Upstream: possible later, once proven in our build (card). Not now.
## Credit
Written for Serpent Isle Restored by lucky-git-repo. It builds on the run-time TrueType fonts ([runtime_ttf.md](runtime_ttf.md)).
