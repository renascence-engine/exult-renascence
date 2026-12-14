# Themed Menus (Modern UI) — Implementation Summary
## Overview
This document describes the themed menu system on the `feature/modern-ui` branch. It adds a small widget toolkit, two built-in themes ("Enhanced" and "Modern") and five themed screens: the game menu, the Options window (six classic tabs plus an Advanced exult.cfg editor), Save / Load (the former Journey Log), and the cheat window.

The themed conversation screen, which uses this toolkit, is described in [modern_dialogue.md](modern_dialogue.md).

**Design Philosophy:** The classic gumps stay the default and are untouched in classic style. Every themed screen is an ordinary `Modal_gump`, so pausing, quitting, Escape and the modal loop behave as before. Where a classic screen already holds the behaviour (option gumps, Newfile_gump's save model, the text-mode cheat menus), the themed screen reuses it instead of copying it.

---
## Table of Contents
1. [Selecting the Style](#selecting-the-style)
2. [Architecture](#architecture)
   - Mui_window and the Modal Loop
   - The UiLayerMenus Layer and the Scrim
   - Input Mapping
   - Z Hints and Nested Classic Gumps
   - Router
3. [Toolkit](#toolkit)
   - Widgets
   - Keyboard Model
   - Window Services
4. [Themes](#themes)
   - File Format
   - Adding a Theme from a Mod
5. [Fonts](#fonts)
6. [Screens](#screens)
   - [UI Standard](#ui-standard)
7. [Themed Dynamic Gumps](#themed-dynamic-gumps)
   - What Is Themed
   - The Skin Layer
   - Fonts and Colours
   - Controls
   - Opting Out: `gump_theme`
   - Limits
8. [Configuration Keys](#configuration-keys)
9. [Config Metadata Table](#config-metadata-table)
10. [Save Format: Play Time and Rename](#save-format-play-time-and-rename)
11. [Quest Journal](#quest-journal)
12. [Self-Test Driver](#self-test-driver)
13. [Files](#files)
14. [Known Limits](#known-limits)

---
## Selecting the Style
`config/gameplay/menu_style` selects the style:

| Value | Effect |
|---|---|
| `classic` (default, also when the key is missing) | The classic Gamemenu_gump, Newfile_gump, option gumps and text-mode cheat screen, exactly as before. |
| `ultima` (also `classic_enhanced`; shown as Enhanced) | The look of Exult's original menu gumps (black outline, bevelled brown body) with the themed layout and controls, gold accents, serif type, tabs on top. |
| `modern` | Dark flat panels, rounded corners, blue accent, sans type. |
| any other name | A theme file of that name (see [Adding a Theme from a Mod](#adding-a-theme-from-a-mod)). |

Ways to change it:
- Menu style on the UI page of Options, with a description of each style. Apply writes the key; every open themed window follows (the game menu when the nested window closes). Choosing Classic closes the themed windows and the game menu goes on as the classic Gamemenu_gump.
- The classic game menu (Gamemenu_gump) has one extra line, "Menu style: Classic" (also Enhanced, Modern), outside the Exult launcher menu. Each press cycles classic → ultima → modern → classic and writes the key, so Classic is never a dead end. It needs no restart: the next game menu, Options, Save / Load or cheat window that opens follows the setting. The rest of the classic menu code is unchanged.
- The new key action `MENU_STYLE` ("Cycle menu style", unbound by default) cycles classic → ultima → modern → classic.
- Options → Advanced → `config/gameplay/menu_style`.

The Exult launcher menu (no game loaded) always stays classic.

---
## Architecture
### Mui_window and the Modal Loop
`Mui_window` (gumps/Mui_window.h) derives from `Modal_gump` and is run with `gumpman->do_modal_gump(win, Mouse::hand)`. A screen subclasses it and overrides:

| Hook | Purpose |
|---|---|
| `build(Mui_box& body)` | Create the widgets of the current tab. |
| `tab_labels()`, `tab_keys()`, `on_tab(i)` | Tabs (top or left sidebar, as the theme says). |
| `build_title(Mui_box& bar)`, `title_bar_width()` | Extra widgets in the title bar (search fields). |
| `build_footer(Mui_box&)` | Footer buttons. |
| `on_cancel()`, `on_apply()` | Escape / Apply. |
| `preferred_size(w, h)` | Size in reference pixels (h = 0 fits the content). |
| `adjust_theme(Mui_theme&)` | Tweak a private copy of the theme (the cheat window uses its red accent). |
| `default_help()` | Text for the help line when nothing is hovered or focused. |

The window owns a tree of `Mui_widget`s. Building and layout happen in reference pixels, scaled by `Mui_theme::ui_scale(display_w, display_h, percent) = clamp(min(h / 960, w / 1440), 1, 4) × percent / 100`, where percent is `config/gameplay/menu_scale` (Menu size on the UI page, 50–200, default 100). The shorter side sets the size, so the 1120×660 Options window takes about 69% of the height from 960 px up and the same size on an ultrawide as on a 16:9 display of that height; the game area does not change it. The width only limits narrow displays. A changed percent rebuilds open windows on their next frame. Rebuilds are deferred to a safe point; callbacks that rebuild, close overlays, open nested modals or delete widgets go through `post(fn)`.

### The UiLayerMenus Layer and the Scrim
Themed windows return false from `uses_render_layer()` and paint into their own 8-bit layer instead of the game buffer:
- The new layer kind `UiLayerMenus` (imagewin/imagewin.h) is protected, unscaled (`NoScaler`, `Fill`, point) and uses the day palette (`UiPaletteDay`), so text is drawn 1:1 with display pixels and no palette cycling or night tint reaches the menus.
- The window creates a full-display layer named "mui" and a 1×1 black "scrim" layer under it, stretched to the display with `layer_set_alpha(backdrop_alpha)` to dim the game.
- `Image_window::screenshot_display(dst, w, h)` reads the renderer back without the 4-px guard-band crop of `Image_window::screenshot`; the self-test driver uses it for full-size PNGs.

### Input Mapping
Two new `Gump` virtuals, `wants_display_coords()` (false by default) and `display_to_local(sx, sy, lx, ly)`, let `Gump_manager::handle_modal_gump_event` hand mouse, finger and wheel coordinates to a themed window in layer pixels instead of game pixels. Every other gump keeps exactly the old path. Hover is polled in `Mui_window::run()`. Themed windows set `no_dragging`.

### Z Hints and Nested Classic Gumps
`Gump_manager::render_gumps_to_layer` calls the new `Gump::set_layer_z_hint(z)` for gumps that paint themselves, with `gump_layer_z_base + tier + index` (base 1<<18, text +1<<16, modal +1<<17, mouse 1<<20). A themed window places its layers from that hint, so a classic modal gump opened from it (Mixer_gump, the MIDI AdvancedOptions_gump, a text-mode cheat menu) stacks above it. Dropdown lists, confirmations and text prompts of the themed screens are overlays inside the window, not new modal loops.

### Themed Questions
While any themed window is open, `Yesno_gump::themed_ask` and `Gump_manager::themed_number_hook` are set, so `Yesno_gump::ask`, `Countdown_gump::ask` (the Video "Settings applied. Keep?" countdown and others) and `Gump_manager::prompt_for_number` show a `Mui_dialog_window` in the current style instead of the classic gump: a small themed modal window (title, text or number field, No/Yes or Cancel/OK, no help line) run by `do_modal_gump` above the window that asked. Answers and timing are the classic ones: Yes, Enter or Y answers yes; No, Escape, N, the close button or a right-click outside answers no; the countdown shows the whole seconds left and answers no when the time runs out, so Video settings roll back as before. Ids: `dialog.text`, `dialog.yes`, `dialog.no`, `dialog.number`, `dialog.ok`, `dialog.cancel`.

### Router
`gumps/Mui_router.h` (namespace `Mui`) is the only switch between classic and themed screens:

| Function | Called from |
|---|---|
| `menu_style()`, `themed()` | Everywhere below. |
| `open_game_menu()` | `ActionMenuGump` (keyactions.cc). |
| `open_journey_log(bool* restored)` | `ActionFileGump`, the themed game menu. |
| `open_quest_journal()` | `ActionQuestJournal` (the key only; there is no Game menu entry). False in Classic or without a quest file. |
| `open_options(tab)` | The themed game menu. |
| `open_cheats()` | `Cheat::cheat_screen()` (cheat.cc), the themed game menu. |
| `open_doctor(section)` | `ActionGameDoctor` (any style; see [game_doctor.md](game_doctor.md)). |
| `cycle_menu_style()` | `ActionMenuStyle`. |

Each returns false in classic style and the caller then runs its old code unchanged.

---
## Toolkit
### Widgets
All in gumps/Mui_widgets.h. Widgets hold theme roles, never colours.

| Widget | Notes |
|---|---|
| `Mui_box` | Vertical or horizontal container: gap, padding, optional panel, centring; `add<T>(...)`, `insert_widget`. |
| `Mui_label`, `Mui_section_header`, `Mui_help_line`, `Mui_spacer` | Text and spacing. |
| `Mui_badge` | "Applies now", "Needs restart", "Changed from default". |
| `Mui_button` | primary, secondary, destructive, flat; optional icon. |
| `Mui_toggle` | On/off switch. |
| `Mui_segmented` | Two or more exclusive choices; parts `<id>.<key>`. |
| `Mui_dropdown` | Popup overlay list with type-ahead. |
| `Mui_slider` | Value slider with a format function. |
| `Mui_number_field` | Integer field with range and arrow keys. |
| `Mui_text_field` | Text entry (optional search icon, `on_change`, `on_submit`). |
| `Mui_list` | Selectable rows. |
| `Mui_grid` | Card grid with a `paint_card` callback; parts `<id>.<n>`. |
| `Mui_tabs` | Tab strip (top) or sidebar (left). |
| `Mui_scroll_view` | Vertical scrolling with the wheel and keyboard. |
| `Mui_tree` | A +/- tree: nodes with children expand and collapse; parts `<tree>.<node>` and `<tree>.<node>.box`; `Mui_tree_state` saves and restores the open nodes and the selection (`open ids > selected`). |

`Mui_painter` (gumps/Mui_painter.h) draws for them: fills, frames, rounded rectangles, bevels, the parchment and stone textures, dividers, icons, focus rings, shapes (`blit_shape`), scaled pixels (thumbnails) and text.

### Keyboard Model
- Tab / Shift+Tab move focus through the focusable widgets in reading order; arrow keys move within lists, grids, sliders, segmented controls and tabs, and between controls in a column.
- Enter or Space activates the focused widget; Escape closes an open overlay, then the window (the same as the X, see [UI Standard](#ui-standard)).
- In a tree, Right or `+` expands, Left or `-` collapses, `*` expands everything under the node, Up and Down move.
- Typing goes to a focused text field; dropdowns jump by type-ahead.
- Screens add their own keys (Save / Load: Delete, F2 rename, `/` search, Enter load).

### Text Input
SDL text input (the IME field editor on macOS, the on-screen keyboard on touch screens) has one owner at a time, kept by `TextInput` in touchui.h. `TextInput::start(owner, ...)` never calls `SDL_StartTextInput` twice without a stop; a dialog on the same SDL window takes input over without SDL calls; `TextInput::stop(owner)` does nothing unless the caller holds input. A `Mui_window` stops input at once when focus leaves a text field, in `finish()`, `run_hidden()` and its destructor, and starts it only at the end of `run()`, so an event pump always comes between a start and the next stop (on macOS a stop releases SDL's field editor; releasing one AppKit had not yet taken in is the suspected cause of a crash in `-[NSApplication nextEventMatchingMask:...]`). The window on top switches input off when its focus is not a text field. The classic cheat screen, notebook, save/load gump and the new-game name entry use the same calls. `EXULT_TEXTINPUT_TRACE=1` logs `TEXTINPUT START|STOP|HANDOVER|SKIP` lines and the rule breaks `TAKEOVER`, `STRAY`, `LOST` and `UNPUMPED` to stderr; `tools/mui/tests/textinput-run.sh` runs `textinput*.mui` with it and fails on an unmatched start or a rule break.
### Window Services
`rebuild([focus_id])`, `relayout()`, `post(fn)`, `finish()`, `switch_theme(name)`, `show_confirm(msg, destructive, cb)`, `show_prompt(msg, initial, cb)`, `open_popup()`/`close_overlay()`, `find(id)`, `widget_rect(id-or-part, rect)`, `set_focus()`/`get_focus()`, `force_paint()` and `run_hidden(fn)` (hides the layers while a screen with its own event loop runs, such as the shape browser). Standard footer: `add_standard_buttons(footer, Footer_kind::settings|yes_no|ok_cancel|action, destructive)`. Override points: `build`, `build_footer`, `build_title`, `build_sidebar` (a tree in a scrolling `mui.sidebar` instead of tabs), `has_changes`, `on_reset_page`, `on_apply`, `on_cancel`, `apply_failed`, `title_font`, `screen_kind` (`standard`, `dialog`, `book`), `remember_position`, `request_cancel`, `check_standard`, `get_opacity`. Chrome ids: `mui.close`, `mui.tabs` (parts `mui.tabs.<key>`), `mui.sidebar`, `mui.body`, `mui.footer`, `mui.help`, footer buttons `mui.btn.reset|cancel|apply|ok|no|yes|close`, dialog field `mui.dialog.field`.

---
## Themes
### File Format
A theme is XML in exult.cfg syntax, read with `Configuration::read_config_string`. Comments must not contain `<`. Missing keys keep the built-in Modern values. Metrics are in pixels at a 720-px display height.

| Key | Values |
|---|---|
| `meta/name` | Theme name (matches the file name). |
| `meta/label` | Label text, or `0xNNN` for an exultmsg.txt string. |
| `layout/tabs` | `top` or `left`. |
| `layout/sidebar_width` | Sidebar width when tabs are on the left. |
| `metrics/unit`, `gap`, `control_h`, `row_h`, `tab_h`, `radius`, `border`, `title_h`, `footer_h`, `indent` | Sizes. `indent` (24 in both built-in themes) is the tree indent. |
| `layout/opacity` | Optional, 60-100 (default 100). The user's `menu_opacity` wins. |
| `colours/<role>` | `#RRGGBB` for each role: `backdrop`, `window`, `panel`, `panel_alt`, `frame`, `frame_light`, `frame_dark`, `text`, `text_dim`, `text_on_accent`, `text_on_danger`, `title_text`, `accent`, `accent_hover`, `focus`, `danger`, `warning`, `success`, `badge_now`, `badge_restart`, `badge_changed`, `cheat_accent`, and for the themed paperdoll `plate`, `plate_glow`, `well`, `bracket`, `rim`, `glyph` (a theme without these takes them from its other roles). |
| `colours/backdrop_alpha` | Scrim opacity, 0–255. |
| `fonts/<role>/face`, `fonts/<role>/px` | Roles `title`, `heading`, `body`, `small`, `mono`; faces `sans`, `sans_bold`, `serif`, `serif_bold`; px 8–96 at the reference height. |
| `frame/style` | `stone`, `gump` (Exult's original menu gumps: black outline, bevelled body from gumps.vga, scaled by a whole number; the X is the only close control, there is no checkmark tab) or `flat`. |
| `panel/texture` | `parchment` or `none`. |

Colours resolve to the nearest **day palette** entry (indices 0–223, so no cycling colours) through `Palette::find_color`. The palette has few blue-greys, so Modern's greys and blue come out slightly different from their hex values; with `EXULT_MUI_TEST` set, `Mui_theme` logs each role's mapping once.

### Adding a Theme from a Mod
Put `<name>.thm` into `mui_themes/` in the mod's patch folder (`<PATCH>/mui_themes/<name>.thm`) or in the data folder (`<DATA>/mui_themes/<name>.thm`) and set `config/gameplay/menu_style` to `<name>`. Lookup order is `<PATCH>`, `<DATA>`, then the built-ins in exult.flx, so a file named `ultima.thm` or `modern.thm` overrides a built-in theme. `Mui_theme::list()` returns the built-in and the found names.

---
## Fonts
The themed menus use anti-aliased bitmap fonts rendered offline. With `config/video/ttf/enabled` on they use run-time TrueType faces at any pixel size instead (see [runtime_ttf.md](runtime_ttf.md)); the bitmap fonts stay as the fallback.

- `tools/mui/gen_mui_fonts.py` (Python 3 with Pillow) renders DejaVu Sans, Sans Bold, Serif and Serif Bold at 13, 16, 20, 24, 30, 36 and 48 px into Exult font shapes; font index = face × 7 + size index. Each pixel holds a coverage level 1–4.
- The 28 fonts are one Flex, `data/mui_fonts.vga`, committed with the generator and `data/fonts/DejaVu-LICENSE.txt` (Bitstream Vera licence), and embedded in exult.flx as `EXULT_FLX_MUI_FONTS_VGA`.
- Byte codes follow data/fonts/font_map.txt: ASCII, the builtin special-character frames, and ISO-8859-1 160–255, so translated exultmsg strings work.
- `Mui_fonts::get().pick(face, px)` returns the size nearest to the theme size × UI scale; `Mui_text_font::draw` remaps levels 1–4 to a ramp from the background to the text colour.
- Regenerate: `gen_mui_fonts.py --ttf DIR -o data/mui_fonts.vga`; check: `gen_mui_fonts.py --verify data/mui_fonts.vga`.

Why not FreeType now: Exult itself links neither FreeType nor SDL_ttf (FreeType is only an optional Exult Studio dependency), and a runtime dependency would add work for the iOS, Android and MSVC builds while the TrueType discussion (RFC #561) is open. The glyph source sits behind `Mui_font`, so a FreeType backend could fill the same cache later.

---
## Screens
| Screen | Class | Notes |
|---|---|---|
| Game menu | `Mui_game_menu` | Return, Save / Load, Options, Cheats (when enabled), Quit (classic Yesno). |
| Options | `Mui_options_window` | A +/- tree in a left sidebar: Picture & Window, Lighting & Shadows, Sound, Controls, Gameplay, Screen & Text, Startup, Menus & Conversations, Advanced (the exult.cfg editor, one child per section). Selecting a group shows its rows under headers; the open groups and the last group are kept in `options_tree`. Search results show the tree path (Section > Group > Row) and open the tree to the row. `open options <group>` also takes the old tab names (video audio engine display input ui advanced). Footer: Reset page, Cancel, Apply, OK. Help line; badges. The Audio tab has a Sound effects row (Original or the mod's sounds, key `config/audio/effects/mod_sounds`) when a mod ships sound effects or a `sound_map.txt`. |
| Key bindings | `Mui_keys_editor`, `Mui_keys_model` (Options > Controls > Key bindings) | Every bindable action with its keys, grouped by purpose (Movement, Combat, Inventory, Menus, Cheats, Camera, Map editor, Other) as children of Key bindings in the tree; rebind by pressing a key, conflict questions, From mod and Overridden by mod badges, Unbind, Reset, Reset all keys, filter. See Key Bindings below. |
| Advanced | `Mui_config_editor` (inside Options) | exult.cfg tree with counts, filter, full paths, typed controls, Applies now / Needs restart, Changed from default, Reset to default, Not set rows, "Other" for unknown keys. |
| Save / Load | `Mui_journey_window` | Title "Save / Load" ("Save Game" or "Load Game" when opened only to save or to load, which leaves out the other verb). Footer Delete, Rename, Save here, Load; the search clear is a text button. Cards or list, thumbnails, search, sort, details panel (saved at, in-game time, play time, party, game, mod, running build), New save, Save here, Load, Rename, Delete. |
| Quest Journal | `Mui_quest_window` | A +/- tree of Main quest and Side quests (quest key `kind: main`, default side) beside the list; quests from `quests.txt` with state, region and sort filters, search, a list with state glyph and word, and a details pane (portrait, tale, current step, steps so far). Key action `quest_journal` only, see [Quest Journal](#quest-journal). |
| Cheats | `Mui_cheat_window` | Red accent on the banner only, standing warning, a +/- tree (`cheats.tree`) of Party (Player, NPCs, Teleport), World (World & time, Map editor), Scripts (Global flags, Usecode) and Troubleshooting (the game doctor sections); opens the text-mode menus for the deep tools. Footer: Classic cheat screen (left link, `cheats.classic`) and Close. |
| Book and scroll | `Mui_book_window` | The themed reading window for books and scrolls (`Screen_kind::book`), opt-in with `config/gameplay/books/style`; see [readable_books.md](readable_books.md). |
| Dialogs | `Mui_dialog_window` | Yes/No, number prompt, "Keep these settings?" countdown and Discard changes?, on the standard footer (`mui.btn.no/yes/cancel/ok`). |
| Conversation panel, container list view, party inventory | `Mui_dialogue`, `Gump_skin`, `Inventory_gump` | Not `Mui_window`s; they take the theme, the opacity layer split and the X from the shared code. See [UI Standard](#ui-standard). |

### UI Standard
Every themed screen takes the shell, buttons, type, colour and controls below from the shared toolkit (`Mui_window`, `Mui_widgets`, `Mui_theme`) and states no pixel size, colour or font of its own. Classic is the stock Exult gumps and is not touched. Self-test: `expect-standard` checks the open window against this section (one X, footer order and ids, colour roles in the day palette, fonts that load).

**Style names.** The three styles are Classic, Enhanced and Modern everywhere: menus, conversations, the container view, the inventory, docs and Options rows. The stored values stay `classic`, `ultima` (Enhanced) and `modern`, and the container view keeps `picture`, `list` and `modern`, so old configs load the same style.

**One window frame.** `Mui_window::frame_layout()` is the one definition of the title bar of every themed window, the Quest Journal's: a 48 px bar (title role, the title text inset by two gaps), one 32 px X inset by a gap at the top right, and, where the window has search, a 320 px search box left of the X. `Mui_window` uses it, and so do the skinned gumps: the party inventory, the container list view and the paperdoll. Self-test: `expect-frame-metrics [TARGET] [search|nosearch]` (the window's bar is where `frame_layout` puts it), `frame-metrics-store NAME [TARGET]` and `frame-metrics-same NAME [TARGET]` (the same bar height and top, X size and place, title inset, search box size and place, and filter row place as the stored window; `TARGET` is `inventory`, `npc:N` for a paperdoll or `bag:LABEL` for a list view), run over every window at 960x600, 1146x480 and 1280x800 by `tools/mui/tests/sizes.mui`.

**Shell.** Title, an optional search field and the X at the top right; body; one help line above the footer; footer. Windows open centred, never larger than the display minus the margin. Main windows (Options, Save / Load, Cheats, Doctor, Quest Journal, party inventory) are the Journal's 900 x 660 times Menu size (`Mui_window::main_w_ref`, `main_h_ref`); dialogs and the game menu are 560 wide (`dialog_w_ref`). `expect-window-size-near NAME PCT [TARGET]` checks a window against a stored one.

**Proportions.** Main windows are proportioned the same way, not sized the same: the rule is what they share, and each scales to its content and the display (brief-container-view-r3, C).
- **Aspect ratio.** Every main window (Quest Journal, Options, Save / Load, Cheats, Doctor, the party inventory, the container list view) has the Journal's 900 : 660 (`Mui_window::main_size()`), clamped to the display less the 16 px margin, the Journal included. A window that needs room beside it shrinks keeping that ratio: the container list view leaves room for its picture (down to 55% of the main size).
- **Columns.** Where a window has a tree, it takes `Mui_window::tree_pct` (22%) of the body; the list and the detail share what is left after the gaps, `list_pct` (46%) to the list. With no tree (Quest Journal, Save / Load) the list and detail share the whole body 46 : 54. `Mui_window::columns()` is the one place this is worked out. The party inventory's tree grows with its longest label instead (it has no detail column).
- **List and details variant (Save / Load, 30 Nov).** Same rule, a list-heavy ratio: the saves list takes `Mui_journey_window`'s 62% of the list + details width (`columns(..., list_share)`; the default stays `list_pct`, 46%), the details panel 38%. List rows are 60 reference pixels (`list_row_ref`, at least a control): a thumbnail clipped to its row, then two lines. Line 1 is the name with the save date and play time right-aligned; line 2 is the in-game day and time with the file name (dim) right-aligned. Text is cut with an ellipsis only when the column still cannot hold it; a thumbnail that does not fit at a whole scale is scaled down to fit. Cards use the same thumbnail clip. The details panel has a 96-reference-pixel screenshot, tighter label/value rows (Game and Mod are rows now) and the party in two columns when every member fits in half the width. Self-test: `expect-journey-columns MIN MAX`, `expect-rows-clean` (rows and cards: thumbnail and text inside the row, none over another), `tools/mui/tests/saveload-layout.mui`, and both in `proportions.mui`.
- **Title bar, margins, rows.** The title bar is `frame_layout()`'s (above); the body is inset by the frame pad plus 4 reference pixels, as a `Mui_window` body; list rows are the theme's `row_h` (`Mui_list`) or, in the skinned gumps, the control height, never a height of the window's own (Save / Load's list rows were 68 px and are now the theme's).
- **Side panels** (the conversation window): the main window's height and `Mui_window::panel_w_ref` (360 : 900) of its width (`Mui_window::panel_size()`), the same margins and title bar.
- Self-test: `expect-aspect-near NAME PCT [TARGET]` (width : height within PCT% of the stored window's), `expect-panel-rule`, `inv-gump cv-expect bag:LABEL proportions`; `tools/mui/tests/proportions.mui` runs them with `frame-metrics-same` and `expect-window-size-near` over Journal, Options, Save / Load, Cheats, Doctor, the inventory and the container view at 960x600, 1146x480 and 1280x800 in Enhanced and Modern.

**Filter row.** Filters and dropdowns sit below the title bar on the left, in order of importance; tree on the left, detail or list on the right. The party inventory's Group by and Sort sit where the Journal has Region and Sort (`filter_row_id()`; compared by `frame-metrics-same`).

**Dragging.** Every `Mui_window` drags by its title bar, in game too. The position is clamped so the title stays on screen, remembered per window kind for the session, and reset when the style or Menu size changes. The conversation panel is docked and does not drag; dynamic gumps, the container list view and the party inventory drag as before.

**Buttons.**
- One X and no Close button in any window: the X and Esc close (Esc first closes an open list or dialog).
- Options applies as you change it (`Footer_kind::live`): `[Reset page] ... [Revert changes]`. A change is in effect and in exult.cfg at once; Revert changes puts every row back to its value when the window opened (a display mode without asking); Reset page does that for the page. A display-mode change asks "Keep these settings? Reverting in 15 s": No, Esc or no answer goes back, Yes keeps. The key bindings and the Advanced page say "Applies when you close this window." and apply on the X or Esc; a value Advanced cannot take keeps the window open on it. Self-test: `tools/mui/tests/options-live.mui`.
- Choice windows: `[No] [Yes]` or `[Cancel] [OK]`: safe answer left, confirming answer right. Enter answers the primary button; Esc and X answer the safe one.
- Action windows (Save / Load, Cheats, Quest Journal): only their actions; Delete is destructive and asks first. The game menu is a list of buttons with Return to Game first and Quit last.
- Command buttons are at least 160 px wide (`Mui_window::standard_buttons`, body and footer).
- Labels are short, from the shared strings (OK, Cancel, Yes, No, Reset page, Revert changes).

**Type and colour.** Four font roles (`title`, `heading`, `body`, `small`, plus `mono` for config keys), each at its theme size times the menu scale and no other size; the title role is for titles. Spacing only from the theme metrics, colours only as roles. `cheat_accent` is for the cheat banner only. The list view draws in the role sizes too (`Gump_skin::role_fonts`); dynamic gumps keep sizes matched to the classic fonts their art is laid out for. Self-test: `expect-fonts-roles [TARGET]` and `font-audit-row NAME FILE [TARGET]` (`Mui_painter::font_audit` records each text's role and size), over every window in `tools/mui/tests/fonts.mui`.

**Controls.** Off/On pairs are `Mui_toggle`; two other choices `Mui_segmented`; three or four short choices segmented if they fit, else a dropdown; five or more, or long names, `Mui_dropdown`; a range `Mui_slider` (`Mui_number_field` for exact numbers); a verb or "Open" `Mui_button`. Rows with three to eighteen choices that read like toggles (Status bars, ShortcutBar, outline, Text background, Smooth scrolling) stay dropdowns or sliders because they are not Off/On.

**Keyboard and small screens.** Every window works with the keyboard alone (the ground for controller support): `expect-focus-walk` checks that Tab reaches every control and comes round, and every control is at least the minimum hit target, 32 px times the menu scale and never below 24 display pixels (`expect-min-hit-size`), at 960x600, 1146x480 and 1280x800 (Steam Deck), Menu size 100 and 150 (`tools/mui/tests/focus.mui`). The party inventory's Tab order is search, Group by, Sort, tree, list, X; Enter or Down opens a list, Up/Down choose, Enter picks, Esc closes the list, then the window. Tab and Shift+Tab move focus; arrows move inside lists, trees, grids, tabs, segments and sliders; Enter or Space activates; Esc closes an open dropdown, then the dialog, then the window; `/` or Ctrl+F focuses the search; Right/`+` and Left/`-` expand and collapse a tree node; PgUp, PgDn, Home and End scroll. Screens add keys only in their help line.

**Scroll bars, help and tooltips.** One `Mui_scroll_view` look: a thin track on the right, wheel three rows a notch, PgUp/PgDn, thumb drag. The help line is the main help; controls with no row text (icon buttons, the X) show a tooltip after 600 ms of hover with the same text.

**Window opacity.** `config/gameplay/menu_opacity` (Options > Menus & Conversations > Window opacity) is 60 to 100 in steps of 5; missing means 100. Frames and panel fills sit on a background layer drawn with that alpha; text, icons, controls, focus rings, badges and the art the screen shows stay on the opaque layer above. At 100 the layers merge, so the default draws as it always did. It applies to every `Mui_window`, the conversation panel (`mui dlg bg` layer; the panel stays docked), the skin of themed dynamic gumps, the container list view and the party inventory (`gump skin bg` layer). Self-test: `expect-opacity`, `expect-layer`, `expect-conv-opacity`, `expect-conv-layer`, `inv-gump expect-skin-layer`.

**Book-like screens.** `Mui_window::screen_kind()` returns `standard`, `dialog` (`Mui_dialog_window`) or `book`. `book` is used by the reading window for books and scrolls (`Mui_book_window`, [readable_books.md](readable_books.md)).

**Tree behaviour.** A node with children shows a box with `+` (closed) or `-` (open): five eighths of a row (20 px at the control height), framed in the text colour, with thick bars, the same in every tree (`expect-tree-box`, `inv-gump expect-tree-box`); clicking the box toggles it, clicking the name selects it and opens it. Selecting a group shows its rows. A tree keeps its open nodes and selection while the window is open and across rebuilds (search does not touch it). The Options tree is saved to `config/gameplay/options_tree` when the window closes. The cheat, Quest Journal and party inventory trees keep their state for the session only (the inventory per Group by).

**Config keys added.**

| Key | Values | Default |
|---|---|---|
| `config/gameplay/options_tree` | Open group ids separated by spaces, then `>` and the selected group | all closed, first group |
| `config/gameplay/menu_opacity` | 60-100, step 5 | `100` |
| `config/gameplay/inventory_group_by` | `companion`, `item`, `container` | `companion` |

**Ticks.** A classic gump keeps its checkmark: in Classic everything is the stock gump; in Enhanced and Modern a themed classic gump (one with dynamic elements in gump_info.txt, such as the shop) draws its close control as a tick. Only the windows of this standard have the X: the list view and the paperdoll get the standard title bar, the strip their picture's checkmark sat on is cleared (`Gump_skin::find_band`, then any piece of the strip's colours in its rows that the picture's outline cut off from the flood) and the list view's picture hangs beside the window. The X closes the gump as the tick did: the same `Checkmark_button::activate` (the close sound, then `close()`). The paperdoll's X hands the click to its hidden checkmark, so `Dragging_info::drop` also asks the gump's `on_button` on release; the list view's X counts as part of the gump (`has_point`) where it sits above the art. Esc and the pad's B (`close_or_menu`) close every gump in every style. Self-test `inv-gump expect-no-strip` checks every container gump picture of the game for strip pixels left. Self-test: `inv-gump expect-tick SPEC yes|no`, `inv-gump expect-picture-centred bag:LABEL`, `inv-gump expect-list-title bag:LABEL TEXT`; Classic dumps (`dump-gump PATH [SPEC]`, `tools/mui/tests/classic.mui`) are compared with the base build by `tools/mui/tests/classic-compare.py`. Self-test: `inv-gump click-close-classic SPEC` (a real click on the X, or on the tick when there is none), `inv-gump open-stats npc:N`; `tools/mui/tests/close-x.mui`, and `tools/mui/tests/controller_paperdoll.mui` with `run-pad.sh` for B.
**New self-test commands (round 2).** `expect-frame-metrics`, `frame-metrics-store`, `frame-metrics-same`, `expect-window-size-near`, `expect-fonts-roles`, `font-audit-row`, `expect-control-metrics`, `expect-tree-box`, `expect-focus-walk`, `expect-min-hit-size`, `expect-title TEXT`, `select-other ID`, `note-widget ID`, `expect-widget-noted|-not-noted ID`, `expect-widget-starts ID TEXT`, `dump-gump PATH [SPEC]`, `pause-world on|off`, `open journey save|load`; `inv-gump click sort|sort-entry N|group-entry N`, `inv-gump expect-list open|closed`, `inv-gump expect-sort KEY asc|desc`, `inv-gump expect-focus NAME`, `inv-gump expect-focus-walk`, `inv-gump expect-min-hit-size`, `inv-gump key NAME`, `inv-gump open-shape bag:LABEL SHAPE`, `inv-gump expect-tick`, `inv-gump expect-picture-centred`, `inv-gump expect-list-title`, `inv-new ... world`. A script may say `# mod: uicq` (it needs the quest file) or `# timeout: SECONDS` to `run.sh`.

**New self-test commands.** Tree: `open tree-demo|shell-demo`, `tree-expand|tree-collapse|tree-select|tree-reveal|tree-expand-all TREE NODE`, `tree-state TREE STATE`, `expect-tree TREE NODE open|closed|selected|visible|hidden`, `expect-tree-visible TREE N`, `expect-tree-leaves TREE KEY...`. Shell: `expect-standard`, `drag-title DX DY`, `expect-frame-moved DX DY`, `expect-frame-on-screen`, `tip-hover ID`, `expect-tooltip TEXT|none`, `set-config KEY VALUE|none`. Options: `expect-options-coverage [ROWS]`, `expect-has ID`, `options-roundtrip`, `expect-keys-categories`. Opacity: `expect-opacity N`, `expect-layer fg|bg WIDGET|frame opaque|clear`, `expect-conv-opacity N`, `expect-conv-layer fg|bg opaque|clear`, `inv-gump container-view picture|list|modern`, `inv-gump expect-skin SPEC|inventory N`, `inv-gump expect-skin-layer SPEC|inventory fg|bg opaque|clear`. Party inventory tree: `inv-gump group-by companion|item|container`, `inv-gump expect-group`, `inv-gump tree-select|tree-click|tree-toggle SPEC`, `inv-gump expect-node SPEC|none`, `inv-gump expect-tree SPEC open|closed|shown|missing|count N`, `inv-gump expect-tree-top N`, `inv-gump expect-group-once`, `inv-gump expect-label-fits`, `inv-gump click group|group-entry N`. The test key `shift+8` sends `*`.

**Test matrix.** `tools/mui/tests/run.sh` runs every script in `tools/mui/tests/` and then `matrix/matrix.mui` for ultima and modern at Menu size 100 and 150 (`--matrix` runs only that). Each screen (game menu, Options first and deep group, search, Save / Load, cheats, quest journal, Yes/No, keep-settings, number, container list, party inventory, conversation) is checked with `expect-standard` where it is a `Mui_window`, and shot to `$SHOTS/after/<style>-<size>-<screen>.png`. The "before" shots in `.agents/tasks/ui-consistency/shots` cover the game menu, Options pages, Save / Load, cheats, Yes/No and number in both styles; there is no before shot of the keep-settings countdown, the conversation panel, the container list view, the party inventory, the quest journal or a book view. The inventory scripts in `.agents/tasks/inventory/tests` run as `INV_STYLE=<style> tools/mui/tests/run.sh <files>`.

**Options tree table.** `Mui_options_model` owns the tree (`Group{id,label,parent,rows}`, `tree()`, `group_of(tab, id)`, `rows_under()`, `check_tree()`): every row sits in exactly one group, and `expect-options-coverage` fails when a row has none. Duplicated labels are renamed so no two rows read alike. Menu opacity and Group by are rows of Menus & Conversations. The Options window has one X (a clear-search text button replaces the second one).

**Options models.** `Mui_options_model` builds each classic option gump (VideoOptions_gump … UIOptions_gump) without showing it (each header gains only `friend class Mui_options_model;`), reads its buttons (`Gump_ToggleTextButton::get_selections()`, `getselection()`), changes values with the gump's own `toggle_*` methods into a scratch render target, and applies with the gump's own `save_settings()`. Keys and side effects are therefore those of the classic gumps. No/Yes, Off/On and Disabled/Enabled become toggles, ordered numeric choices sliders, other two-choice sets segmented controls, the rest dropdowns. Game Area is always a dropdown and offers every size the classic gump knows on any platform (Auto, 320×200, 400×250, 480×300 and a custom size from exult.cfg), ordered by size. The UI page also has two rows with no classic button (`Row::native_key`): Menu style and Menu size, written to exult.cfg on Apply.

**Cheat screen bridge.** `CheatScreen::run_menu_screen(Which, Actor*, unsigned flag)` runs one text-mode submenu (Root, NPC, Usecode, Teleport, GlobalFlag) with `show_screen()`'s setup and teardown, now split into `begin_screen()`/`end_screen()`. `CheatScreen::toggle_paperdolls()` is shared by both screens.

---
## Themed Dynamic Gumps
When a themed menu style (Enhanced, Modern or a theme file) is chosen, the data-driven gumps of the dynamic gump system ([dynamic_gumps.md](dynamic_gumps.md)) are drawn with the same theme as the menus, at display resolution. In classic style nothing changes: those gumps draw exactly as before, pixel for pixel.

### What Is Themed
- **Dynamic container gumps** (`Dynamic_container_gump`) with dynamic widgets: their panel, `Dynamic_text_widget`s, `Dynamic_button` plates, `Dynamic_slider`s (sliders and spinners), `Dynamic_list_widget`s and the close checkmark. The shop kit ([shop_kit.md](shop_kit.md)) is such a gump, so its buy and sell screens follow the theme.
- **The container list view** (`Container_list_gump`, Containers: List; see [dynamic_lists.md](dynamic_lists.md#container-list-view-list_layout)): a themed panel the size of the widened background, title and panel texts in theme fonts, the list, and the ◀ ▶ buttons as themed arrow plates.
- **Art stays art**: contained objects, `Dynamic_shape_widget`s (including the enlarged preview), list row icons, the art of dynamic buttons, the list view's container picture with its own checkmark, and the debug grid and snap-zone overlays are painted from the game's shapes as before and laid on top of the themed panel.

Ordinary container gumps, paperdolls, books, scrolls, the HUD and every gump without dynamic widgets keep their classic look.

### The Skin Layer
A themed gump keeps its normal game-resolution layer and gets a second one, its *skin* (`Gump_skin`, gumps/Gump_skin.h):
1. `Gump_manager::render_gump_part_to_layer` asks `Gump::themable()` and `Gump_theme::current()`. If both say yes (only for part 0 of a non-HUD gump), it sets `Gump::skin_pass` and calls `paint_shifted()` as usual; in a skin pass the gump paints only its art into the game buffer.
2. After the game layer's destination is set, the gump's `Gump_skin` sizes a `UiLayerMenus` layer to the destination rectangle (`round(dw) × round(dh)` display pixels) at the same position and z, copies in its cached base (tab, frame, panel, well), calls the gump's `paint_skin(Gump_skin&)` for the texts, plates, lists, sliders and close control, then composites the art from the game buffer on top (index 255 is transparent).
3. The game buffer is then cleared to 255. The game layer stays visible but transparent, so `map_game_to_gump`, hit-testing, dragging, drops and the checkmark tab work exactly as before. A gump being dragged goes through the same function, so it stays themed.
4. In classic style, for a gump that opts out, for HUD gumps and for part 1 the skin, if there is one, is destroyed and the code path is the old one.

**Geometry.** A skin pixel is (game-local point − layer origin) × `dw / layer width`, so every gump_info position, widget rectangle, list row and slider part is the gump_info layout scaled. The panel is the bounding box of the gump art's opaque pixels (`Gump_skin::art_bounds`, worked out once per shape and frame); the frame is drawn outside that box, inside the 4-px `gump_layer_margin`, so nothing near the edges is covered. The painter's scale is the vertical scale divided by 3.6, because theme metrics are given at a 720-px reference height (3.6 display pixels per game pixel at 200 game lines).

**Repainting.** The skin is repainted whenever the gump is (every frame the gump layer is drawn). The frame, panel, tab and well are cached per theme, layer size and panel rectangle, so only the texts, controls and art are painted each time.

### Fonts and Colours
- The face comes from the theme's role for the classic font: taller than font 2 → `heading`, shorter → `small`, otherwise `body`. A widget can ask for a role (the list view's title uses `heading`).
- The size is the largest of the seven Mui sizes (13–48 px) whose line height is no taller than the classic font's height × the vertical scale, or the smallest if none fits, so each line fits the space the layout was made for. Themed text is therefore usually a little smaller than the scaled bitmap text it replaces.
- Text uses `text` on `panel` (the anti-alias background), `text_dim` for disabled rows, the count line and "Empty", and `text_on_accent` on the selected row. Text is elided to the panel (or the widget's bounds).
- `Gump_theme::current()` caches the loaded theme per style name, as `Mui_theme::load()` parses the theme file on each call. It returns null in classic style, when there is no game window, in the Exult launcher menu, and when the theme does not load.

### Controls
| Element | Enhanced (`frame/style` stone) | Modern (flat) |
|---|---|---|
| Panel | Stone ring with a bevel and a gold rule round a parchment page | Rounded `window` ring with a `frame` border, page in `panel` |
| Container area (width and height > 0) | Inset well in `panel_alt` with a dark/light bevel | The same |
| `Dynamic_text_widget` | Theme text at the same anchor (halign 0 left / 1 right / 2 centre at `pos_x`; valign 0 top / 1 bottom / 2 centre at `pos_y`) | The same |
| `Dynamic_button` | Bevelled `frame`/`frame_light` plate 1 game px round the art; pushed or toggled: `accent_hover`. The button's art is drawn on it (buttons have no label data) | Rounded `panel_alt` plate with a `frame` border |
| `Dynamic_slider` | Decrement/increment as small plates with arrow icons (left/right when horizontal, up/down when vertical); with a thumb, a rounded `panel_alt` groove with a `frame_dark` edge and an `accent` knob | The same in Modern's colours |
| `Dynamic_list_widget` | Rows in `panel`/`panel_alt` alternately, selected row `accent` with `text_on_accent`, disabled rows `text_dim`; icons are art; scroll controls as the slider; count line and "Empty" in `small`/`text_dim` | The same |
| Close checkmark | A stone tab (the checkmark's own tab if `checkmark_pos` sets one, else 30×35 game px centred on the tick) under the panel, with a gold check in a bevelled square on the tick, as the original windows' tick on a tab | A round `panel_alt` button with a close icon on the tick, no tab |

The checkmark's position and hit rectangle do not change, nor do any other hit rectangles.

### Opting Out: `gump_theme`
The `gump_theme` section of `gump_info.txt` decides per gump shape (see [dynamic_gumps.md](dynamic_gumps.md#gump_theme)):

```
%%section gump_theme
:49/0
%%endsection
```

Mode `0` keeps the gump classic in every style, mode `1` themes it whenever a themed style is chosen. With no entry (the default) a dynamic container gump is themed when it has at least one dynamic button, text, shape, slider or list and **no snap zones** (ritual containers keep their art, which is what the player works with), and the list view is themed unless the shown container's gump shape has mode 0. Exult's shipped `gump_info.txt` files have no entries, only the section's description in their header.

### Limits
- Art in a themed gump (objects, shapes, icons, button art) uses the day palette of the `UiLayerMenus` layer: no colour cycling and no night tint inside the gump.
- Dynamic buttons have no label data, so a themed button shows its own art on a plate; a gump whose buttons are words painted into the gump background shows those words only in classic style.
- The skin is repainted with the gump (every frame it is drawn); only the frame, panel, tab and well are cached.
- The audio/sound test screen hides UI layers other than text gumps; the skin is a `UiLayerMenus` layer, so it would still show there (a debug screen only).
---
## Key Bindings
The Controls group of the themed Options window (Enhanced and Modern styles) has a Key bindings node, with one child per purpose. The Classic style is unchanged: Options there is the original gump set, and its Input options gump has no key editor.

**How Exult reads keys** (keys.cc, gamewin.cc). A keys file has one binding per line: `[Ctrl-][Alt-][Shift-]KEY  ACTION  [up to 4 numbers]  [# help text]`. KEY is one printable character (not `% { | } ~`) or a name such as `ESC`, `SPACE`, `ENTER`, `UP`, `KP7`, `KP+`, `F1`..`F15`; `#-` hides a line from the help screen. One key has one action; an action can have many keys; a later line for the same key replaces the earlier one. The same action with other numbers is another command (`walk_west` runs, `walk_west 1` walks). At game start `KeyBinder::LoadConfigured()` reads `config/disk/game/<game>/keys`: `(default)` loads the built-in set (`config/defaultkeys` in exult.flx, from data/bg|si/defaultkeys.txt), any other value loads that file instead of the defaults (the defaults are not loaded too). Then `<PATCH>/patchkeys.txt` (a mod's keys) loads on top, so a mod's key always wins.

**Where the editor writes.** Its own file `<SAVEGAME>/keys-<game>.txt` (for example `keys-silverseed.txt` in the save folder), with the first line `# exult-keys-editor v1`, and it sets `config/disk/game/<game>/keys` to that absolute path. No new exult.cfg key. Because a keys file replaces the defaults, the file is a complete list of the user's keys (defaults plus edits), never a list of changes; a mod's keys are never written into it. It writes `<file>.tmp`, checks that the text reads back as exactly the pending keys, then renames it into place. It never writes the built-in defaults, a mod's patchkeys.txt or any keys file it did not write: if the setting names another file, Apply asks "save to the editor's file and use that instead? (the other file is not changed)"; if the editor's own path holds a file without the first line, it refuses and says so. When every key is back to the built-in set, Apply sets the key to `(default)` and leaves any old file of the editor unused.

**Applying.** Changes are held until the window's Apply, like every Options page ("Applies now" and "Changed" badges on edited rows; Reset page and Cancel drop them). Apply reloads the bindings at once with the same `LoadConfigured()` as game start: no restart. To make that safe `KeyBinder::DoAction` takes the action by value (the window can be opened from a key action whose binding the reload frees) and the Avatar is stopped after a reload (a held walk key's release would no longer match).

**Editing.** Click a key (or Add key) and press the new key; the capture sees the key as SDL delivered it (`Gump::raw_key_event`, before the keypad is mapped by NumLock), with Shift, Ctrl and Alt (Cmd counts as Alt on macOS), exactly as the bindings match. Escape cancels the capture, so Escape cannot be bound here; Alt-X and Ctrl-Alt-S are taken by the window manager loop before the window sees them. Modifier keys on their own are ignored. A key another action has asks "X is already used by Y. Use it for Z instead?"; Yes moves it (Y may be left Not set). A key the row already has, a key with no keys-file name, and a mod's key are refused with a message. Unbind clears a row; Reset puts a row back to its built-in keys (asking if one of them now belongs to another action); Reset all keys puts the whole set back. Rows with keys from `<PATCH>/patchkeys.txt` show "From mod" and those keys are read-only; a user key hidden by a mod's key shows "Overridden by mod". Actions that do nothing without numbers (useitem, call_usecode, move_selected, cycle_frames_next/prev, play_music) are listed only for the commands a keys file binds. The list comes from the action table (`KeyBinder::ListActions()`), so actions added on other branches (for example the Troubleshooting action `game_doctor`, which appears in the Cheat keys group on builds with `feature/game-doctor`) appear without editor changes; cheat and map editor keys are collapsed until opened, found or filtered.

**Search.** The window search lists the section ("key", "binding", "shortcut", "rebind", ...) and each matching action (by label, action name or key) under Input; Enter or a click jumps to the Input tab and highlights the row. Strings: data/exultmsg.txt 0xDD0–0xDF8.

---
## Configuration Keys
| Key | Values | Default |
|---|---|---|
| `config/gameplay/menu_style` | `classic`, `ultima` (alias `classic_enhanced`), `modern`, or a theme name | `classic` |
| `config/gameplay/menu_scale` | 50–200 (percent; the UI page offers 75, 90, 100, 110, 125, 150) | `100` |
| `config/gameplay/conversation_scale` | 50–400 (percent; the UI page offers 75, 90, 100, 110, 125) | `100` |
| `config/gameplay/quest_journal_show_all` | `yes`, `no` | `no` |
| `config/gameplay/menu_journey_view` | `grid`, `list` | `grid` |
| `config/gameplay/menu_journey_sort` | `newest`, `oldest`, `name`, `day` | `newest` |
| `config/gameplay/dialogue_style` | `follow`, `classic`, `ultima` (alias `classic_enhanced`), `modern`, or a theme name | `follow` |
| `config/gameplay/dialogue_text_size` | `small`, `normal`, `large` | `normal` |
| `config/gameplay/dialogue_auto_advance` | `off`, `slow`, `normal`, `fast` | `off` |
| `config/gameplay/options_tree` | Open group ids, `>`, selected group | closed |
| `config/gameplay/menu_opacity` | 60–100, step 5 | `100` |
| `config/gameplay/inventory_group_by` | `companion`, `item`, `container` | `companion` |

---
## Config Metadata Table
`data/mui_config_keys.txt` (embedded as `EXULT_FLX_MUI_CONFIG_KEYS_TXT`) describes every exult.cfg key for the Advanced tab. One row per key:

```
path|type|default|range-or-choices|apply|description
```

- `path`: full key path; `*` stands for one dynamic segment or the end of one (`config/disk/game/*/path`, `config/audio/midi/volume_*`). An exact path beats a pattern; the longer pattern wins.
- `type`: `bool` (yes/no), `enum`, `int`, `float`, `path`, `string`.
- `default`: the value the code uses when the key is missing (empty when it depends on the platform or another key).
- `range-or-choices`: `enum` comma-separated choices; `int`/`float` `min..max`.
- `apply`: `now` (the Advanced tab applies it at once) or `restart`.
- `description`: one line; "Old …" marks a legacy key converted at startup, listed only when present.

Workflow with `tools/mui/scan_config_keys.py` (Python 3, standard library only):

```
python3 tools/mui/scan_config_keys.py --list                         # keys found in the code, with origins
python3 tools/mui/scan_config_keys.py --update data/mui_config_keys.txt   # add new keys with TODO descriptions
python3 tools/mui/scan_config_keys.py --check                        # fail on missing or TODO rows
python3 -m unittest discover -s tools/mui -p 'test_*.py'
```

The scanner reads `config->value/set/key_exists/remove` calls in `*.cc`, `*.h`, `*.cpp` and `*.mm` (except mapedit/, tools/, msvcstuff/ and two config tools): literal keys, concatenations (as `*` patterns), ternaries and simple local variables. Descriptions are written by hand. Keys the code builds at run time (for example the per-layer `config/video/ui/*` keys) are hand-written rows.

The editor keeps edits pending until Apply, validates them all, then calls `config->set` for each changed key and one `write_back`, so untouched keys are left as they were.

---
## Save Format: Play Time and Rename
`SaveGame_Details` (gumps/Newfile_gump.h) now reads `char reserved0; uint32 play_seconds; char reserved1[44];` (still 64 bytes). `play_seconds` is written at file offset 16 of GSAVEINFO; old saves read 0 and show a dash, older Exults ignore the field. `Game_window::get_play_seconds()` counts from the value restored with the game, including time spent in menus.

`Game_window::rename_savegame(num, name)` (gamedat.cc) rewrites the 80-byte save title (the Flex header title, or the title written before a zip archive) and, for zip saves, the archive's global comment at the end of the file. It writes `<file>.rename` and renames it over the original, so a failure leaves the save untouched.

---
## Quest Journal
The Quest Journal lists the quests of a game and how each one stands. It shows data only: the quests, their conditions and their text come from `<PATCH>/quests.txt`, and `Quest_log` (questlog.h) keeps the state. The data format, the state rules and the save file are in [quest_journal.md](quest_journal.md).

**Opening it.** Key action `quest_journal` ("Show quest journal", no default key, so Serpent Isle's J stays Show Jawbone unless a mod binds it in `patchkeys.txt`; the mod binds J), and nothing else: the Game menu has no entry for it, and its settings are in Options (Gameplay and Menus). `Mui::open_quest_journal()` returns false in the Classic style or when `Quest_log::available()` is false. The key does nothing without a quest file, and in Classic with a quest file it shows one line: "The Quest Journal needs the Enhanced or Modern menus." The quests are evaluated as the window opens.

**Window.** A tree on the left with Main quest and Side quests (a quest is main when its block in `quests.txt` has `kind: main`, see [quest_journal.md](quest_journal.md); otherwise it is a side quest). Title and search field (matches title, giver, region and the text the Avatar can read for the quest's state), state filter with counts (All, Not started, Started, Completed, Failed), region and sort (Recently changed, Title, NPC, Region, State) dropdowns, the list, and a details pane. Rows and details show a glyph, the state word and its colour together, so the state never depends on colour alone. The portrait is the giver's face shape, or a disc with an initial when there is none. Details show the text for the current state only, the current step (Started), the final line (Completed or Failed) and the steps before the current one. Footer: Reset filters and Close. J, Esc and the close button close it. Up, Down, Home, End, Page Up and Page Down choose a quest from any control that does not use them itself, `/` or Ctrl+F focuses the search, Tab moves between controls. State, region, sort and the selection are remembered until Exult closes; the search text is not.

**Spoilers.** Only quests the Avatar has heard of are listed. `config/gameplay/quest_journal_show_all` (Options, UI page, "Show all quests (spoilers)") lists every quest in the file; the unheard ones show as Not started.

**Shell features.** The window uses only `Mui_window` override points and the shared widgets, with no drag, close, opacity or scroll code of its own, so it drags, fades and closes with the X like every window ([UI Standard](#ui-standard)). Footer: Reset filters link and `mui.btn.close`.

**Test.** `quests/mui/run.sh` runs `quests/mui/quest_journal.mui` against a throwaway mod holding `quests/mui/quests.txt` and a `patchkeys.txt` that binds J. It walks the key, list, search, state changes by flag, the close routes, no Game menu entry, the Options toggle and Classic, and takes screenshots in both styles (`QJ_SHOT_DIR`).

---
## Self-Test Driver
`Mui_selftest` (gumps/Mui_selftest.h) is inert unless `EXULT_MUI_TEST=<script>` is set (`EXULT_MUI_TEST_TIMEOUT` = watchdog seconds). It is polled from `Handle_events` in exult.cc, from `Mui_window::run`, and for classic modal gumps through `Gump_manager::modal_frame_hook`. It prints `MUI-TEST PASS|FAIL|info ...` lines and `MUI-TEST DONE n pass m fail`. `${VAR}` in a script expands from the environment.

| Command | Purpose |
|---|---|
| `wait MS` | Let the game run. |
| `style NAME\|none`, `display W H` | Change the style key or the display size. |
| `open menu\|journey\|options [tab]\|cheats\|classic-menu\|classic-file\|classic-cheats\|classic-display` | Open a screen. |
| `open doctor [SECTION]` | The cheat window on a game doctor section (default `doctor_checkup`), in any style. |
| `click ID-or-part`, `rclick X Y`, `key [shift+\|ctrl+\|alt+]NAME`, `type TEXT`, `select ID INDEX`, `tab KEY` | Input. |
| `shot PATH` | Full-display PNG. |
| `key-action NAME` | Run a key action by name (e.g. `GAME_DOCTOR`), also one no key is bound to. |
| `close`, `quit`, `escape-classic` | Close the window, quit, queue Escape for the next text-mode cheat menu. |
| `expect-config KEY VALUE\|<absent>`, `expect-widget ID VALUE`, `expect-widget-atleast ID N`, `expect-focus ID`, `expect-open CLASS`, `expect-window none\|open` | Checks. |
| `expect-cheat NAME on\|off`, `expect-time D H M`, `expect-flag N on\|off` | Cheat checks. |
| `expect-npc NUM alive\|dead`, `expect-npc-near-avatar NUM TILES`, `expect-gflag NAME on\|off`, `expect-undo N`, `expect-file PATH[*]` | Game doctor checks ([game_doctor.md](game_doctor.md)): NPC state, an NPC on the Avatar's map within TILES, a named global flag, the undo depth, a file (a trailing `*` matches a name prefix). |
| `focus ID`, `expect-text-input on\|off`, `expect-text-input-balanced`, `expect-text-input-starts N` | Focus a widget; check that the window on top holds text input and SDL has it on (or that nobody holds it and SDL has it off); check that every start has a stop and no text input rule was broken; at least N starts so far. |
| `expect-style NAME`, `expect-scale N` (UI scale × 100), `expect-frame [W H]` (window size; logs it), `expect-no-widget ID`, `expect-game-area W H` | Window and display checks. |
| `ask TEXT`, `expect-answer yes\|no`, `prompt-number MIN MAX STEP DEFAULT`, `expect-number N [escaped]` | Ask a Yes/No or a number from the window on top (themed dialogs). |
| `expect-binding KEY COMMAND\|none` | The live binding of a key (spec as for `key`), e.g. `expect-binding ctrl+s quicksave`, `expect-binding ctrl+u create_item 952 -1 100`. |
| `expect-keysfile has\|lacks TEXT`, `expect-keysfile absent` | Text in the keys file `config/disk/game/<game>/keys` names. |
| `expect-keys-roundtrip` | The key editor's file text for the live keys reads back as the same keys. |
| `gclick X Y [right]`, `expect-gump CLASS\|none` | Click a point of the classic modal gump on top (relative to its origin, through its layer); check which classic gump is on top. |
| `save-game NUM NAME`, `save-compression N`, `play-time SECS`, `restore-game NUM`, `expect-saves N`, `expect-visible N`, `expect-card-name I NAME`, `select-card NAME`, `expect-save-name NUM NAME`, `expect-save-play-time NUM none\|MIN`, `expect-restored yes\|no` | Save / Load checks. |
| `inv-expect-category SHAPE FRAME TAB`, `inv-expect-subgroup SHAPE FRAME TAB KEY [QUALITY]`, `inv-check-all-classes`, `inv-set-patch FILE\|none\|default`, `inv-expect-rows shipped\|patch MIN`, `inv-list FILE` | Party inventory categories ([item_categories.txt](#party-inventory-categories)): a tab for an item, every weapon, armour and ammo shape in its tab, a test patch table, row counts, a tab-separated list of every shape and frame with its name, weight, tab, table or engine, ready spot, shape class and subgroup. |
| `inv-party NPC...`, `inv-gather NPC...`, `inv-clear NPC`, `inv-new LABEL SHAPE FRAME QTY npc:N\|bag:LABEL`, `inv-set-quality LABEL Q`, `inv-info` | Set up a party and items for the model tests. |
| `inv-do ready\|give\|put\|use\|drop LABEL [TARGET] [QTY]`, `inv-expect-result ok\|REASON`, `inv-expect-where LABEL TEXT`, `inv-expect-count TAB N [npc:N] [bag:LABEL] [search TEXT]`, `inv-expect-first SORT [desc] LABEL`, `inv-expect-quantity LABEL N` | Run a party inventory action through the engine's own paths and check where things ended up. |
| `inv-pickup LABEL npc:N`, `inv-purse-file PATH\|off\|default`, `inv-expect-total LABEL N`, `inv-party-count SHAPE N`, `inv-party-remove QTY SHAPE ok\|fail`, `inv-give-usecode QTY SHAPE` | The valuables purse (docs/valuables_purse.md): drop an item on a member, set the purse data file, check the purse row's total, and run the party gold count, the shop's removal and usecode gold. |

| `inv-gump open\|toggle\|close\|expect-open yes\|no`, `inv-gump tab KEY\|member NPC\|all\|sort KEY [desc]\|search TEXT\|none\|select LABEL\|none\|act ACTION [TARGET] [QTY]`, `inv-gump click close\|search\|member\|sort\|tab KEY\|action NAME\|popup N\|portrait NPC\|row LABEL`, `inv-gump drag LABEL to-portrait NPC\|to-row LABEL\|to-gump npc:N\|bag:LABEL\|to-title\|to-world X Y`, `inv-gump drag-title DX DY`, `inv-gump note-pos`, `inv-gump expect-delta DX DY [TOL]`, `inv-gump expect-rows\|expect-tab\|expect-current-tab\|expect-first\|expect-selected\|expect-member\|expect-status\|expect-popup ...`, `inv-gump pause-mode on\|off`, `inv-gump expect-paused yes\|no`, `inv-gump menu-scale PCT`, `inv-gump remember-size`, `inv-gump expect-size-ratio MIN MAX`, `inv-gump expect-on-screen`, `inv-gump open-classic\|close-classic\|move-classic SPEC [X Y]`, `inv-gump expect-classic SPEC yes\|no`, `inv-gump expect-filter SPEC\|none`, `inv-gump move X Y`, `inv-gump free-avatar` | The party inventory screen (Inventory_gump): open it, real clicks and drags through the event queue, and checks. `free-avatar` clears the Avatar's dont_move flag a fresh game may start with, which otherwise makes the engine ignore the mouse. |
| `open quests` | The Quest Journal. |
| `set-npc-flag NPC FLAG on\|off` | Set an object flag of an NPC (4 = dead), a test helper. |
| `set-day N` | Move the game clock to day N (a test helper, for saves made on a later day). |
| `set-flag N on\|off`, `quest-eval` | Set a global flag; evaluate the quests now instead of waiting for the clock. |
| `expect-quest-day ID N`, `quest-dump` | The day a quest last changed (-1 = blank); evaluate and print every quest of the file as `MUI-TEST info quest ID STATE day N`. |
| `expect-quest ID unknown\|known\|started\|completed\|failed`, `expect-quest-count N`, `expect-quest-selected ID`, `select-quest TITLE` | Quest Journal checks: a quest's saved state; the quests listed by the open window (with none open, the quests the Avatar knows); the selected quest id; select a listed quest by title. |

Run it headless only: `SDL_VIDEO_DRIVER=dummy SDL_AUDIO_DRIVER=dummy EXULT_MUI_TEST=script.mui exult -c test.cfg --game ... --nomenu`. Use game area 320×200 with fill mode Fit in the test configuration; under the dummy driver an Auto game area renders a tiled world.

---
## Container View
`config/gameplay/container_view` is `picture` (Classic, the default and the value for anything unknown), `list` (Enhanced) or `modern`. With `modern`, opening a plain bag, backpack or chest that a party member carries opens the party inventory screen filtered to that bag and its nested bags (tab All); opening the same bag again closes the screen. Actor gumps, spellbooks, locked or usecode-driven containers and containers off the party stay the Classic picture. Options (themed and classic) show the three choices as Classic, Enhanced and Modern; in the themed Options it is in Menus & Conversations. The themed list view has the standard title bar: the container's name, after its carrier's for a party member ("Iolo: Backpack"), and the standard X; the strip its picture's checkmark sat on is cleared.

**Container list view (Enhanced and Modern).** A main window of the UI Standard (the proportion rule above): the title bar, then three columns.
- **Tree** (left): the container the view was opened for and every container inside it (a bag in a backpack, a pouch in a bag), nested, each with its item count, in the standard `Mui_tree` with +/- boxes. Every node is open when the view opens; the box opens and closes a node; clicking a name shows that container's items. Tab moves the keys between the tree and the list (Up, Down, Left, Right, +, -, Home, End and Enter work the tree). It replaces the ◀ ▶ arrows and the "1-8 of 16" line, which the themed view does not show or answer.
- **List** (middle): the shown container's items, one row per item, rows the control height; it scrolls (wheel, the scroll controls, the keys) rather than paging.
- **Detail** (right): the selected item's name, the item enlarged, its quantity and weight and the two hints.
- **Picture**: the container's picture, without the checkmark's strip, hangs outside the window on its left, clear of it by 2 game pixels, its middle level with the window's middle (within a pixel: the window's height is rounded to the picture's parity); if there is no room on the left it goes on the right. Its objects can still be dragged and dropped there.
- Classic (`picture`, or `list` with the Classic menu style) is unchanged: the parchment, the arrows and the paging line, byte-identical to the base (`classic.mui`).
- Self-test: `inv-gump expect-picture-centred|expect-picture-side bag:LABEL`, `inv-gump cv-tree-click|cv-tree-toggle LIST NODE`, `inv-gump cv-expect LIST nodes N|open NODE yes|no|selected NODE|shows NODE|rows N|no-arrows|no-paging|scrolls yes|no|has-box NODE yes|no|proportions`; `tools/mui/tests/container-view-r3.mui`.

**Hidden things.** The usecode container (the engine's own container for the scripts' bookkeeping items, found as `Container_game_object::add_quantity` finds it: the ready type `ucont` of its shape) and any item flagged invisible are left out, with what they hold, of the party inventory (every Group by, Everything, Carried, search, counts), Nearby, the container list view's rows and its tree counts (`Inv_model::is_hidden`). Self-test: `tools/mui/tests/inventory-hidden.mui`. In Enhanced and Modern the paperdoll has the same title bar with the character's name above the doll, in place of its checkmark and strip; the bar drags it.
---
## Party Inventory
The party inventory screen (`Inventory_gump`, gumps/Inventory_gump.{h,cc}) lists every item that every party member carries, bags included, in one window. It is an ordinary non-modal gump, not a Mui window: the game keeps running (unless `gumps_dont_pause_game` says otherwise), the title bar drags it, a click raises it, and its rows are the real objects, so dragging a row drops it onto a portrait, a paperdoll, an open container gump or the world with the usual checks and sounds. It is drawn with the current theme (Enhanced or Modern); with the Classic style it uses the Modern theme. It scales with Menu size.
**Opening.** Shift-I (action `inventory_screen`, rebindable in the key editor; plain `I` stays the classic inventory) and, with `container_view` set to Modern, by opening a bag. The Game menu has no entry for it. Pressing Shift-I again, Esc or the X closes it. With `container_view` set to `modern` (see [Container View](#container-view)) opening a party member's bag opens the screen filtered to that bag.
**Layout.** The standard title bar (title, search box, X) of the UI Standard, at the main window size; below it the filter row with Group by and Sort dropdowns where the Journal has Region and Sort; a +/- tree on the left (it grows with the longest label) and the list on the right. Group by is Companion (Everything, then a node per party member with their bags nested), Item (one node per category with its count: Weapons, Armour, Ammo, Food, Reagents, Keys, Valuables, Tools, Documents, Quest items, Other) or Container (Carried and each bag). An open Group by, Sort or action list takes every press: an entry is chosen, anything else only closes it. Sort lists Name, Weight, Member and Quantity; the same key again reverses it. Each item appears once. Group by starts from `inventory_group_by` on every open; a change in the window is not written (Options > Menus & Conversations sets it). Up/Down move in the list, Left/Right the previous/next tree row; rows of the control height in the body face; an action strip under the selected row only (Ready, Give, Put in, Use, Drop, Show); and a party strip with portraits and a weight bar per member (green under 70% of the limit, amber under 90%, red above). Arrows, PgUp/PgDn, Enter and Esc work, and typing searches.
**Actions** go through the engine's own paths, so a heavy item, a second two-handed item or a bag that is too full is refused as in the classic gumps. Stacks ask for a number first. Bags are never re-sorted.
**Quest items.** The Quest items tab is filled from `item_categories.txt` (next section). The SIR mod ships its own table in its patch folder (`data/item_categories.txt` in the mod) for its own quest items; other mods can do the same, and a game without such a file uses the shipped table only.
**Self-test.** `inv-gump ...` and `inv-expect-category`, listed in the table under [Self-Test Driver](#self-test-driver). `inv-gump free-avatar` must come first in any input test.
---
## Party Inventory Categories
`item_categories.txt` (data/si, data/bg, resource `files/item_categories`; then `<PATCH>/item_categories.txt`) decides the tab of an item in the party inventory: `weapons`, `armour`, `ammo`, `food`, `reagents`, `keys`, `valuables`, `tools`, `books` (shown as Documents: books, scrolls, spell scrolls, letters, maps), `quest`, `other`. Tools are things you use rather than fight with, wear, eat or read: lights (torches, candles, lanterns, lamps), fishing rods, instruments, digging, farm and smithing tools, lockpicks, the sextant, the abacus, the pocket watch and the spellbook (a table row: the engine's own fallback files spellbooks as books); weapons are only real weapons. It has the layout of gump_info.txt: `#` comments, `%%section items` ... `%%endsection`, and rows `:shape/frame/category` (frame a number or `*`; shape decimal or `0x` hex). A row for one frame wins over a `*` row of the same shape, and a patch row wins over a shipped row. The category `none` in a patch removes a shipped row. Items without a row use the engine's data: `ammo_info` (ammo), `weapon_info` (weapons), `armor_info` or a worn slot (armour), other light sources (tools), spellbooks (books), else other. **Subgroups.** With Group by Item a category node can have child nodes, one per subgroup (Weapons > Swords, Daggers, Axes, Hammers & clubs, Staves & wands, Spears & halberds, Bows & ranged; Armour > Helmets, Body armour, Gloves, Leggings, Boots, Shields, Cloaks, Belts, Rings, Amulets; Reagents > one per reagent; Tools > Light, Instruments, Navigation, Digging & farming; Valuables > Coins, Gems, Ingots; Documents > Books, Scrolls, Spell scrolls, Deeds & licences, Letters & notes, Maps), then Other for what no row places. They come from the same file: `%%section subgroups` with rows `:tab/key/Label` (file order is display order; keys are lower case and unique over all tabs; `other` is reserved) and `%%section subitems` with rows `:shape/frame/key`. Two more sections place items without a row per shape. `%%section subspots` has rows `:spot/key`, where spot is a ready spot name (`head`, `torso`, `legs`, `feet`, `gloves`, `lrgloves`, `lhand`, `back_shield`, `cloak`, `belt`, `lfinger`, `rfinger`, `amulet`, `neck`, `earrings`): an item no `subitems` row covers goes to the subgroup of its shape's ready spot, so armour is sorted by where it is worn from the game's own data. `%%section subquality` has rows `:shape/quality/key` for items told apart only by quality (a scroll's text); such a row wins over the other two. The SIR mod files its Crime Certificate (scroll 797, quality 187) under Deeds & licences this way. Older builds ignore both sections. A tab with no `subgroups` rows has no children. A mod's `<PATCH>/item_categories.txt` adds, relabels and removes in the same sections: a row for an existing key replaces it, the label `none` removes a subgroup, the key `none` removes an item, spot or quality row. An item whose subgroup row names a subgroup of another tab (the mod moved it) is under Other. Node ids are `t<tab>.<key>`; a category node shows all its items, a subgroup node only its own.

**Nearby containers.** In Group by Container the tree ends with a Nearby group: the containers on the ground within `config/gameplay/inventory_nearby_radius` tiles (default 6; 0 removes the group) of a party member that the Avatar's reach rule allows (`Fast_pathfinder_client::is_grabable`, the line of sight used for picking things up), each as "name (N tiles)" with the bags inside nested. Only containers the game opens as a gump are listed; people, invisible and locked containers are left out, so a lock keeps its contents hidden. The contents are read only: no action but Show is enabled, nothing is dragged out of or onto them, and Show opens the container through its own activation (usecode: ownership, stealing, traps). They never appear in Everything or in the Companion, Item and Container party views. The container list is refreshed whenever the screen refreshes.

Code: gumps/Inv_categories.{h,cc}; the model of the party's items and its actions is gumps/Inv_model.{h,cc}.
---
## Files
| File | Role |
|---|---|
| gumps/Mui_theme.{h,cc} | Theme loading, colour roles, palette mapping, UI scale. |
| gumps/Mui_font.{h,cc} | Font loading, measuring, eliding, wrapping, drawing. |
| gumps/Mui_painter.{h,cc} | Drawing primitives. |
| gumps/Mui_widgets.{h,cc} | Widget toolkit. |
| gumps/Mui_window.{h,cc} | Window shell, layers, input, focus, overlays. |
| gumps/Mui_router.{h,cc} | Classic or themed. |
| gumps/Mui_game_menu.{h,cc} | Game menu. |
| gumps/Mui_options_model.{h,cc}, gumps/Mui_options.{h,cc} | Options window. |
| gumps/Mui_config_meta.{h,cc}, gumps/Mui_config_editor.{h,cc} | Advanced tab. |
| gumps/Mui_keys_model.{h,cc}, gumps/Mui_keys_editor.{h,cc} | Key bindings on the Input tab (model and widgets). |
| gumps/Mui_journey_log.{h,cc} | Save / Load (the Journey Log window). |
| gumps/Mui_quest_journal.{h,cc} | Quest Journal window. |
| quests/mui/ | Self-test script, fixture and runner for the Quest Journal. |
| gumps/Mui_cheats.{h,cc} | Cheat window. |
| gumps/Mui_cheats_doctor.cc | Game doctor sections of the cheat window. |
| gumps/Mui_selftest.{h,cc} | Headless test driver. |
| tools/mui/tests/ | `run.sh`, the per-feature `.mui` scripts and `matrix/matrix.mui`. |
| gumps/Inv_categories.{h,cc}, gumps/Inv_model.{h,cc}, gumps/Inv_test.{h,cc} | Party inventory: item tabs, the model and its actions, test commands. |
| gumps/Gump_skin.{h,cc} | Themed dynamic gumps: `Gump_theme::current()`/`wants()`, the skin layer and its drawing helpers. |
| data/mui_fonts.vga, data/mui_ultima.thm, data/mui_modern.thm, data/mui_config_keys.txt, data/fonts/DejaVu-LICENSE.txt | Data. |
| tools/mui/gen_mui_fonts.py, tools/mui/scan_config_keys.py, tools/mui/test_scan_config_keys.py | Maintainer tools. |

User-visible strings are in data/exultmsg.txt, block 0xC00–0xDFF.

---
## Known Limits
- Classic sub-screens opened from a themed screen (the mixer, MIDI settings, text-mode cheat menus) keep their classic look; their Yes/No questions are themed.
- In the classic mixer a slider under the mouse takes every key, Escape too (classic behaviour): move the mouse off the sliders, or use Cancel.
- Colours are the nearest day-palette entries, so Modern is an approximation of its hex values.
- Play time includes time spent in menus and while paused.
- Saves do not record the Exult build that wrote them; the details panel shows the running build, labelled as such.
- Comments in exult.cfg follow `Configuration::write_back` behaviour.
- The Exult launcher menu stays classic.
- Window opacity below about 70% can hurt contrast over a busy scene: text colours are chosen against the panel, not the game behind it, so the lowest setting is 60.
- Paperdolls and the item art in the party inventory stay opaque and are not themed further yet.
- The destructive (danger colour) confirming button is not drawn for classic questions such as Quit, because the classic Yes/No call carries no destructive flag.
- `Mui_window::Screen_kind::book` has no screen yet.
- Themed dynamic gumps draw their art (objects, shapes, icons, button art) in the day palette, without colour cycling or night tint.
- Themed dynamic buttons show their art on a plate; there is no label text for buttons.
- A themed gump's skin is repainted with the gump each time it is drawn; only its frame, panel, tab and well are cached.
---
- The key editor cannot bind Escape, Alt-X or Ctrl-Alt-S, does not edit a mod's patchkeys.txt, and does not add new rows for actions that need numbers (they can only be rekeyed where a keys file binds them).
- The HUD (party health display and shortcut bar) can be painted at the screen's resolution with Hi-res overlays (docs/hires_overlays.md); Classic is not changed.
