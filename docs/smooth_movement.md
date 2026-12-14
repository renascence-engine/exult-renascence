# Smooth walking and smooth zoom

Two opt-in play-feel options on one branch (`feature/smooth-movement`). Both are off by default; off is
the stock step, scroll and game area.

## Smooth walking

People and creatures glide from tile to tile instead of jumping a tile (8 game pixels) a step, and the
view glides with the Avatar, so the Avatar stays put on screen while the world moves.

Adapted from XCAST3D's `standalone/smooth-walking` branch (commit `2e43a500f`, Quest of the Companions,
github.com/xcast3d/exult-co-op-mode, GPL-2.0 or later, the same licence as Exult). The change is re-applied
as our commit with a `Co-authored-by` trailer naming him; the code comments that carry his logic say so.

### How it works

- `Actor::movef` notes where the actor is drawn before a step. After the step it starts a glide: the
  offset from the new tile back to the old drawn place, shrinking to nothing over the step's time. The
  time is the time since the last step (or the walking speed), plus a quarter, at least 30 ms. A glide
  still running when the next step comes carries on from where the actor is drawn, so walking has no
  stops between steps. Jumps (more than 2 tiles, or 5 lifts) and map changes do not glide.
- `Game_window::get_shape_location` and `get_shape_rect` add the glide offset, so painting, clicks and
  dirty areas use where the actor is drawn. Pathfinding, collision, schedules, combat and usecode only see
  the tile; a walk gives the same tile sequence on and off.
- `Game_window::update_gliders` runs once per main-loop pass and dirties the old and new area of each
  gliding actor. The list is empty when nothing glides, so a still scene repaints nothing.
- `Game_window::paint_camera_glide` follows the view's whole-tile scrolls and paints the view offset by
  what is left of the camera actor's glide, using the same sub-tile offsets (`scrolltx_lo`) as smooth
  scrolling. It takes the place of smooth scrolling while walking; smooth scrolling still drives ships and
  carts.
- NPCs walk left, right, left without the standing frame between steps (they looked as if they stopped
  every other tile). This uses the existing frame sequences (`avatar_frames`), no shape numbers.
- The party's leader takes 1.41 times as long over a diagonal step, which goes 1.41 times as far
  (diagonals were faster than straight steps), and followers glide in time with the leader.
- Mouse walking aims from the Avatar's tile, not its drawn place, or on diagonals the direction swung
  between two on alternate steps.
- Carried lights (shaded light) are placed with `get_shape_location`, so they move with the drawn actor.

Each of the changes above is behind `is_smooth_walk()`; off, every code path is the stock one.

### What we changed from his branch

- Default **off** (`config/gameplay/smooth_walking` = `no`); his branch defaults to on.
- The label and help are in `exultmsg.txt` (0x1250, 0x1251), and the option is a row in the themed
  Options window (Screen > Look) as well as the Classic Game Display gump. It shows in Classic, Enhanced
  and Modern (it is a play-feel option, not a theme).
- The log variable is `EXULT_GLIDE_LOG=<file>` (was `QOTC_GLIDE_LOG`).
- The diagonal timing and the mouse aim from the tile apply only with the option on.

## Smooth zoom

Where the mod's `<PATCH>/zoom_regions.txt` puts the Avatar in an `in` region (a town), the view eases
closer; in an `out` region (the wilderness) it eases further out. Elsewhere it is the game area of the
video settings.

### Rule 13: what Exult already has

- The game area and scale of the Video options (`config/video/game/width`, `height`, `scale`,
  `fill_mode`) and the map editor's zoom keys (`increase_scaleval`, which calls `Game_window::resized`)
  are Exult's way to change how much of the world shows. The zoom uses the same mechanism: it changes the
  game area through `Image_window::resized`, keeping the scale, scaler and fill mode, and the fill scaler
  stretches it over the window as usual.
- A change of level is eased with a crop of the presented picture (`Image_window::set_view_crop`), drawn by
  the renderer in `UpdateRect`. Upstream PR #1066 (GPU scalers) changes how the picture is scaled, not this
  last draw, so the crop carries over; with #1066 the crop is one source rectangle of its final texture.
- No new options page: the row sits in Screen > Look beside smooth scrolling and smooth walking.
- Why a new data file: no existing file says where on the map the view should be closer. The regions are
  map rectangles, so they sit with the mod's data in its patch folder, like `void_fill.txt`.

### Data format: `zoom_regions.txt`

One entry per line; `#` starts a comment.

| Line | Meaning |
|---|---|
| `ease_ms N` | Time of a change of level, 0 to 5000 ms (default 400). |
| `zoom_in F` | Factor of the `in` level, 1 to 3 (default 1.5: two thirds of the area each way). |
| `zoom_out F` | Factor of the `out` level, 0.5 to 1 (default 0.75: a third more each way). |
| `region MAP X0 Y0 X1 Y1 LEVEL` | Tiles X0..X1, Y0..Y1 of map MAP, ends included; LEVEL is `in`, `normal` or `out`. The first region holding the tile wins; no region is `normal`. |

A bad line turns the zoom off with a message (`smooth zoom: zoom_regions.txt line N: ...`).

### How it works

- `Smooth_zoom::tick` runs once per main-loop pass. Off, or no data, it returns at once. On, it looks
  up the Avatar's tile every 250 ms (no per-frame look-up of the data).
- Combat, a conversation (faces on screen), an open gump and the map editor hold the current level.
- A step in keeps the larger area, eases a crop from the whole picture to the part the smaller area will
  show, then sets the smaller area (centred on the Avatar, as a resize does) and drops the crop. A step out
  sets the larger area at once, starts the crop at the part that was on screen, and eases it open. The
  crop's end matches the new area to the tile, so there is no jump.
- The factor eases by ratio (smoothstep in time, geometric in size), so a step in and a step out look the
  same speed.
- The window stays where it is on a zoom (`Image_window::set_keep_window_place`); a stock resize still
  centres it.
- If the game area changes elsewhere (the Video options), that area is the new normal.
- Only the Fill, Fit and Aspect Correct Fit fill modes zoom; the centred modes keep their pixel size, so
  the zoom leaves them alone.
- The pure parts (parsing, levels, easing, areas) are in `smoothzoom_core.{h,cc}` with no SDL or game
  state, tested by `smoothzoom_test` in `make check`.

### Config keys and ids

| Key | Values | Default |
|---|---|---|
| `config/gameplay/smooth_walking` | `yes`, `no` | `no` |
| `config/video/smooth_zoom` | `yes`, `no` | `no` |

exultmsg ids: 0x1250-0x125F smooth walking (0x1250 label, 0x1251 help), 0x1260-0x126F smooth zoom (0x1260
label, 0x1261 help). No key actions, intrinsics or save files.

## Tests

- `make check`: `smoothzoom_test` (data file, levels, easing, areas).
- `tools/mui/tests/smooth-run.sh` (headless, SDL dummy video): `smooth-walk.mui` walks the Avatar with the
  option off (no glide) and on, with `EXULT_GLIDE_LOG`; `smooth-check.py` then checks the log: glided steps,
  sensible glide times, and the Avatar moving at most 2 pixels a frame on screen while the view glides.
  `smooth-zoom.mui` checks off (stock area everywhere), the Options rows, on (in, out, normal areas),
  combat holding the level, and off again restoring the area.
- Both scripts also run in the default `tools/mui/tests/run.sh` set.

## Timings

See "Timings" in the feature card (`.agents/tasks/pm/cards/smooth-movement.md`) for the numbers measured
on the branch. The render budget is measured at integration for the batch.

## Known problems and limits

- Glide steps are whole game pixels per frame (1 to 2 px), so a very low frame rate shows some roughness.
- While walking with smooth walking on, the view repaints the whole game area each frame, as smooth
  scrolling does; with shaded light on, a moving view relights each frame (the same as smooth scrolling).
- During the 400 ms of a zoom change the mouse maps to the uncropped picture, so a click in that time lands
  slightly off. After the change the mapping is exact again.
- A zoom change rebuilds the game surfaces once (one slower frame at the edge of a region).
- The zoom has no bundled data: the mod ships `zoom_regions.txt`.

## What's next

- The mod's `zoom_regions.txt` for the towns and the wilderness (mod stream).
- Ship-and-cart gliding stays on smooth scrolling; a glide for barges could follow.
- With #1066, the crop can use its GPU path directly; the zoom could then ease without a surface rebuild.

## Credits
Smooth walking is adapted from XCAST3D.
Source: https://github.com/xcast3d/exult-co-op-mode (Quest of the Companions), branch `standalone/smooth-walking`, commit `2e43a500f`.
Author: XCAST3D (GitHub `xcast3d`, <5777946+xcast3d@users.noreply.github.com>; his commits also carry <xavier@xcast3d.com>).
Licence: GPL-2.0 or later, the same as Exult. His commits add no files of their own, so no separate copyright header exists to keep; the Exult headers are unchanged and each adapted file carries a "Portions adapted from XCAST3D" line.
What is his: actors gliding between tiles and the view gliding with the Avatar (`actors.cc`, `actors.h`, `gamewin.cc`). What is ours: the option and its default (off), the diagonal timing and mouse aim only with the option on, `EXULT_GLIDE_LOG`, the tests, and the smooth zoom section of this document, which is original. The `Co-authored-by` trailer is on the feature commit; AUTHORS lists him.
