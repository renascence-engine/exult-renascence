# The customisable shortcut bar

Exult's own shortcut bar (the row of icons at the top of the game area, `ShortcutBar_gump`) can be customised per game. With customisation off, the default, the stock bar is created and drawn exactly as before in Classic, Enhanced and Modern.

## What the player gets

Options > **Shortcut bar** is the only place the bar is customised. Nothing is added to the bar itself or to the game menu.

- **The bar:** Customise the bar (on/off), Quick slots (on/off), Bar place (Where I put it, Docked to top, Default).
- **Menu zone**, **Game functions zone**, **Gameplay zone:** one choice per icon slot. The slots are the order of the icons; `(none)` leaves a slot out, a repeat is shown once.

Customise needs the stock option Screen > Shortcut bar turned on (No turns every bar off, as before).

The bar has four zones, left to right, with a thin divider between them:

| Zone | Icons (defaults first) |
|---|---|
| Menu | Save / Load, Options, Cheats (only with cheats on) |
| Game functions | Map, Journal (the quest journal when the game has quests, else the notebook), Inventory, Combat; also Target and Feed |
| Gameplay | Watch, Sextant, Keyring, Spellbook, Abacus (the party's gold); also the SI jawbone. Each is greyed out until a party member carries it |
| Quick slots | The selected party member's eight slots on keys 1-8, after a character button (click: the next member). Off by default |

- **Drag** the bar by the grip at its left edge. It stays inside the game area. The place is kept per game area size (`pos_<w>x<h>`), like the conversation window. Dragging sets Bar place back to "Where I put it".
- **Quick slots:** drag an item onto a slot to fill it (the item stays where it was), right-click to empty, Ctrl-click a spell in the spellbook to put it in the first free slot. A potion is drunk by the slot's character. The stock "inventory N" digits yield to the slots while they show; a key the player bound wins. With the quick slots off (the default) all three are stock: keys 1-8 keep "inventory N", Ctrl-click on a spell casts it, and a drop on the bar is an ordinary drop (`Custom_bar::capture_spell` and `capture_drop` return false; `shortcutbar.mui` checks each).
- **Keyboard and pad:** the `SHORTCUT_BAR_FOCUS` key action (unbound by default) gives the bar the focus. Left/Right (or the d-pad) move, Enter/Space (A) uses, Esc (B) leaves. While focused the bar is the gump manager's keyboard focus and `pad_gump()`, so controller part 2's window actions reach it.
- **Look:** Enhanced and Modern draw a light, rounded backing whose alpha follows the window opacity setting (`config/gameplay/menu_opacity`); Classic has no backing, the icons stand on the game as on the stock bar, with the stock outline colour.

With the quick slots off, the default bar is one row of 21-pixel cells, about 281 x 27 game pixels with cheats on, smaller than the stock bar's 320 x 25 strip. The quick slots add a second row.

## Floating, movable and dockable (v2, opt-in)
Options > Shortcut bar > **Bar movement** is Fixed by default. Fixed is the bar described above, byte for byte (`shortcutbar-floating-off.sh` proves it against the v1 build). Floating adds:
- **Dock edge** (Top, Bottom, Left, Right). Choosing one docks the bar there at once, centred along the edge. On Left and Right the bar is vertical: the zones stack top to bottom, the grip is at the top, the dividers are horizontal. When the game area is not tall enough for one column, a zone moves to a second column; the eight quick slots are another column. Reset (Bar place) goes back to the top.
- **Free placement** by the grip, clamped to the game area, kept per game area size (`pos_<w>x<h>`) as before. A bar dragged free keeps the orientation of the edge it was last docked to.
- **Snap to edges** (on by default): a bar dropped within 8 game pixels of an edge docks to the nearest one (ties: top, bottom, left, right). Off, it stays where it was dropped.
- **Move mode:** the key action `SHORTCUT_BAR_MOVE` (0xEF5, unbound) starts it; the bar takes the keyboard and the pad as `SHORTCUT_BAR_FOCUS` does. Arrows or the d-pad nudge by one cell (21 pixels), Enter or Space or A drops (and snaps), Esc or B puts the bar back (place, edge and position). The action again drops. Outside move mode the focus, Left/Right, Enter and Esc behaviour is the v1 one.
Nothing is added to the bar; customising stays in Options. Classic, Enhanced and Modern all float; Classic keeps its art (no backing). With Customise off the stock bar is built and none of this is reached. While live windows are open the bar draws in its own layer as before; this feature does not change the layer order or the gump manager, and the PM re-checks both when feature/live-windows lands.
| What | Where |
|---|---|
| Config | `config/shortcutbar/<game>/mode` (`fixed`, `floating`), `edge` (`top`, `bottom`, `left`, `right`), `snap` (yes/no). v1 keys keep their meaning |
| Ids | exultmsg 0xEF5-0xEFF (the block is now full), key action `SHORTCUT_BAR_MOVE` 0xEF5 |
| `gumps/Bar_dock.{h,cc}` | Edge names, `snap`, `dock_at`, `nudge`. No SDL, no game state (`bar_dock_test`) |
| `Bar_layout::flow_vertical` | The vertical flow: the transpose of the row flow (`shortcut_layout_test`) |
| `Custom_bar` | `dock_to`, `end_move`, `begin_move`, `nudge_move`, `drop_move`, `cancel_move`; all of it behind `floating` |
Tests: `bar_dock_test` and `shortcut_layout_test` (make check); `shortcutbar-floating.mui` (docks, vertical flow, snap, clamp, per-size place, reload, game area changes, move mode, styles, quick slots column, no repaint while held, focus and pad); `shortcutbar-options.mui` (the three rows); `shortcutbar-floating-off.mui` with `shortcutbar-floating-off.sh V1_WORKTREE` (the shortcut bar dumps equal line for line and at most 100 differing pixels per shot in the bar's rows, which is the palette-cycle shimmer of one icon, over three v1 runs). Known limits: a vertical bar on a 200-pixel-high game area needs two or three columns for 12 icons (the quick slots' character button label overlaps its neighbour there); the position is per game area size but the orientation is per game, so a position saved for a horizontal bar is clamped when the bar is vertical; no cloud or live-window interaction is tested yet. Timings against the UI budget are measured at integration.
## Data and config

| What | Where |
|---|---|
| Gameplay tools (shapes, the gold currency) | `data/bg/shortcut_items.txt`, `data/si/shortcut_items.txt` in the game's flx (`files/shortcut_items`); `<PATCH>/shortcut_items.txt` replaces it when it has rows. Format as the Tools bar's `toolbar_items.txt` (`tool`, `readout`, `currency`) |
| Menu and Game functions art and actions | the stock shortcut bar tables in `gump_info.txt`, so a mod that edited them keeps working |
| Choices | `config/shortcutbar/<game>/custom`, `quick`, `place`, `menu_1..3`, `game_1..6`, `play_1..6`, `pos_<w>x<h>` (`<game>` is `bg` or `si`). Missing keys mean the defaults |
| Quick slots | `<GAMEDAT>/shortcutbar.dat`, written only when customisation is on and a slot is set |

No shape, quest or NPC number is in C++. Ids: exultmsg 0xEC0-0xEF4 and key actions `QUICK_SLOT` 0xEE0, `SHORTCUT_BAR_FOCUS` 0xEE1, from the registry block 0xEC0-0xEFF (renamed from tools-bar).

## Code

| File | Role |
|---|---|
| `gumps/Shortcut_layout.{h,cc}` | Zones, catalogue, slot resolution, clamping, places, the row flow. No SDL, no game state (`shortcut_layout_test`) |
| `gumps/Tools_model.{h,cc}`, `gumps/Quick_slots.{h,cc}` | From feature/tools-bar: what the party carries, the quick slot model (`tools_model_test`, `quick_slots_test`) |
| `gumps/Custom_bar.{h,cc}` | The bar: a `ShortcutBar_gump` subclass that takes `g_shortcutBar`'s place while customisation is on |
| `gumps/ShortcutBar_gump.h` | `handle_event` and `check_for_updates` made virtual; `handle_motion`, `needs_layer_render`, `layer_rendered` hooks whose stock versions do what the stock bar did |

The bar draws on change only: a pack change, a party or camera change, a slot assigned, a drag, a resize, a style or a setting applied. The layer renderer skips it otherwise (`needs_layer_render`). The backing and line colours are entries of the layer's index table, so the opacity costs nothing per frame.

## Tests

- `make -C gumps check`
- `tools/mui/tests/shortcutbar.mui`: zones, choose and reorder, per game, carried or greyed, quick slots, drag and clamp, place per game area, dock and default, wrap, focus, no repaint while held, styles, writing and reading `shortcutbar.dat`.
- `tools/mui/tests/shortcutbar-options.mui`: the Options section.
- `tools/mui/tests/shortcutbar-off.mui` and `shortcutbar-stock.sh BASE_WORKTREE`: stock unchanged. The off script uses only base-build commands; the shell script runs it with the base build twice and this build once and compares the top 80 rows of every shot. A pixel both base runs agree on must be the same here.

## Known limits

- The backing takes three entries of the translucency table in the bar's own layer, so a translucent pixel of an icon that uses one of those entries shows the backing colour.
- Timings against the UI budget are measured at integration (tier c).
- Classic text (counts, slot numbers) sits on a faint plate and is small at 320 x 200.
- With Options > Display > Hi-res overlays on (Enhanced and Modern), the bar is painted at the screen's resolution instead; see docs/hires_overlays.md.
