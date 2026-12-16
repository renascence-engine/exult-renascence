# UI text size

**Edition:** T. **Branch:** `feature/ui-font-size`. **Key:** `config/gameplay/ui_text_scale` (percent, 60-150, default 100).

## What it does
The Options row "Text size" (UI page, under Menu size) scales the text of every themed (Mui) window: Options, the quest journal with the Bestiary and Library, the Journey log, the world map labels, the conversation panel, the party inventory, containers, paperdoll stats, books and tooltips. Steps: 80, 90, 100 (default), 110, 125. It applies at once, with no restart. Classic's original gumps are not touched.

At 100 every window is drawn exactly as before. Menu size scales the whole window; Text size scales only the font, so a window keeps its size and its text shrinks or grows.

## How it works
No new font system. Every themed font is picked with `Mui_fonts::pick(face, px)` from the theme role's pixel size times the menu scale. The multiplier `Mui_theme::text_mul()` is applied at each of those pick sites (`Mui_painter::font`, `Gump_skin::text`, the inventory and dialogue layouts, books). Above 100% the control and row heights grow by the same factor (`Mui_painter::control_px`), so text is not cut off; below 100% the rows keep their size. Open windows notice a change through the same check that handles Menu size (`Mui_window::ensure_layers`).

## Limits
- **Rule: a Text size other than 100% uses the run-time TrueType fonts** (the Options help says "Text size other than 100% uses smooth fonts"), whatever `config/video/ttf/enabled` says, so every step gives an exact pixel size. At 100% nothing changes: the bundled bitmap fonts are used unless that option is on. The bitmap fonts have only seven sizes (13, 16, 20, 24, 30, 36, 48 px), which is why they cannot serve the other steps. If the TrueType file cannot be loaded, a face falls back to its bitmap font.
- The world map's marker captions (`Hires_overlay`) size from their own box, not from the text size.
- Per-window override: the journal is the likeliest window to want its own size (it is the densest). Not built; the key would be `config/gameplay/ui_text_scale/<window>` read through the existing `window_style` pattern.

## Tests
`tools/mui/tests/text-size.mui` (run with `tools/mui/tests/run.sh`): five steps, Enhanced and Modern, at 960x600, 1146x480, 1920x1080 and 3840x2160, on the journal (Quests, Bestiary, Library) and two Options pages. `expect-text-fits` fails on a single-line text taller or wider than its box, or a window off the display; `expect-fonts-roles` checks every text is the role size times the text size. It also changes the size with a window open.
