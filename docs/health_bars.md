# Enemy health bars

An option that draws a small health bar over hurt creatures and people. It is off by default. With it off,
the game draws exactly what stock Exult draws.

## Credits

The feature is XCAST3D's. It comes from his branch `standalone/health-bars` (commit `a778ecc7f`) of
https://github.com/xcast3d/exult-co-op-mode, taken from Quest of the Companions (`QotC-Source: def0ae835`).
His commit is kept with his authorship. The code is GPL-2.0 or later, like Exult. The Edition added a pure
geometry function, a unit test, the exultmsg label and the themed Options row. AUTHORS names him.

Source: https://github.com/xcast3d/exult-co-op-mode, branch `standalone/health-bars`, commit `a778ecc7f`.
Author: XCAST3D (GitHub `xcast3d`, <5777946+xcast3d@users.noreply.github.com>; his commit also carries <xavier@xcast3d.com>).
Licence: GPL-2.0 or later. His commit adds no files of his own, so there is no separate copyright header to keep. `health_bars_core.*` and its test carry a "Portions adapted from XCAST3D" line.
Authorship: the Code Defender hook only accepts commits by lucky-git-repo, so his commit was re-committed as `f1ad1f285` (same tree). His credit is the `Co-authored-by` trailer, the commit-body source line, AUTHORS and this section. His `STANDALONE.md` is not carried.

## How it works

- `Game_window::paint` calls `paint_health_bars()` after the sprites, only when `Combat::health_bars` is true.
  With the option off the cost is one bool test per paint.
- The pass takes the nearby NPCs (`get_nearby_npcs`) and skips the party, the dead, the invisible, actors on
  another map, and anyone at full health or with no maximum. The maximum is the strength stat, the current
  value is the health stat.
- Each remaining actor gets a 16 pixel bar 4 pixels above its sprite: a black edge, red for health lost and
  green for health left. It sits inside the 5 pixels Exult already repaints around an actor, so the option
  asks for no extra repaint.
- The rectangles come from `Health_bar_place` in `health_bars_core.{h,cc}`. It has no game state and no SDL
  calls, so it can be tested alone (`health_bars_test`, part of `make check`) and moved to another thread
  later.

## What it looks like
![Left: option off. Right: option on, a foe at 10 of 20 health.](images/health_bars_off_on.png)

Figure: the same spot with the option off (left) and on (right), cropped from a 960x600 headless capture and
enlarged 3x. The foe (NPC 30) has strength 20 and health 10, so the bar is half green and half red. The two
shots differ only in the bar's pixels. They come from `tools/mui/tests/healthbars.mui` (wiring branch,
`feature/wiring-health-bars` 38dd77b9d, build-tree binary, SDL dummy video driver, scratch config in /tmp).
The script ended "MUI-TEST DONE 9 pass 0 fail".
## Why it is built this way

Exult has party bars (`Face_stats`) and floating damage numbers (`Combat::show_hits`), but nothing that shows
a foe's standing health. Britannia Relit has a name and health label, but only inside its whole Tactical mode,
so using it would mean adopting that mode. XCAST3D's pass is about 40 lines on stock Exult and already an
option, so the Edition adopted it. It needs no data file: it is a rule for all actors, and no shape, NPC or
quest number is in the code.

## Option and config key

| Where | What |
|---|---|
| Game Display options (Classic gump) and Options, Display (Enhanced and Modern) | "Enemy health bars", yes or no |
| `config/gameplay/combat/health_bars` | `yes` or `no`, default `no`. XCAST3D's key, kept so Quest of the Companions configs carry over |
| exultmsg | `0x1360` label, `0x1361` help (registry block 29) |

The key is in `data/mui_config_keys.txt`. The themed row applies at once.

It works in Classic, Enhanced and Modern. In Classic the bars appear only when the option is switched on.

## Stock unchanged

- Key absent or `no`: nothing is drawn. Screenshots with the option off, and after switching it on and off
  again, are byte-identical (`healthbars.mui`).
- The one visible difference from stock is in the Classic Game Display gump: it has one more row (14 rows
  instead of 13), whether the option is on or off. The row can move to the Game Engine options (beside
  Show hits) if upstream prefers.

## Tests

- `health_bars_test` (`make check`): who gets a bar, the rectangles, clamping, narrow sprites.
- `tools/mui/tests/healthbars.mui` (wiring branch): option off draws nothing; on draws a bar whose left part is
  the green pixel; health follows the stat; full health, the dead and the invisible show none; off again.
  It uses the test commands `npc-to-avatar` and `expect-health-bar`, which paint with the bars as set and
  forced off and compare the pixels of the bar's place.

## Timings against the budgets
The pass adds no UI window, no repaint request and no per-frame polling beyond the paint itself. Cost in code:
one `get_nearby_npcs` per painted frame and at most about 30 small `fill8` calls (`Game_window::paint_health_bars`,
`gamerend.cc`).
- World pass, batch 22 (`.agents/tasks/integration/batch22/batch-results.md`), head, 960x600, default threads,
  20 s each, option off against on:

  | scene | p50 ms off -> on | p95 ms off -> on | budget (+5% p50, +10% p95) |
  |---|---|---|---|
  | fight | 6.46 -> 6.64 (+3%) | 16.0 -> 16.7 (+4%) | within |
  | day-street | 7.58 -> 7.44 (-2%) | 21.0 -> 21.9 (+4%) | within |

  The other scenes and sizes were not run for this feature. Nothing was measured after batch 22.
- UI budget (window open and held, nothing changing: zero repaints): not measured on its own. The option asks for
  no repaint, so it is unchanged by construction.
- Leaks (`leaks --atExit`, scenario `healthbars`): 285 leaks, 49,472 B in batches 22 to 25, 51,840 B in batches 26
  to 28 (Game_object is 32 bytes larger). Batch 22 classes them as the stock world-teardown leaks that
  `seasons` shows at base. Batches 24 to 28 report no new leaks.
- Relit (batch 26, PC, shim build of 569182d7c, hidden window, Vulkan): `healthbars-relit-on` and
  `healthbars-relit-off` each passed ("health bar over npc 30 yes", 1 pass 0 fail, no fallback logged).

## Limits

- A hurt actor that stands still repaints its bar only when something repaints its rectangle. A health change
  from a hit is followed by the hit flash or an animation frame, but a silent change of the health stat
  (a cheat or usecode) shows after the next repaint of that area.
- The bar does not scale with the shape. It is 16 pixels wide for every actor.
- The bar needs the strength stat to be the maximum health, as it is in the original games.

## Next

- Name and number labels, if wanted, as a separate feature (Britannia Relit's Tactical label is the model; it
  would be credited then).
- Frame-time measurement on more scenes and sizes if the pass grows (labels would add text drawing).
- An upstream pull request to exult/exult, with XCAST3D's authorship kept, once James approves.
