# Map-aware selftest and the empty-move warning (edition T)
Card: `.agents/tasks/pm/cards/map-split-selftest.md`. Built for the Serpent Isle map split, useful for any multi-map mod.

## Selftest commands (`gumps/Mui_selftest.cc`)
| Command | Does |
|---|---|
| `teleport X Y [LIFT [MAP] [eggs]]` | Moves the party at once. `LIFT` defaults to 0. `MAP` is a map number and moves the party to that map, as a usecode move with a map does. `eggs` runs the eggs at the destination (a crossing egg then fires). `eggs` and `MAP` may come in either order. Without them: same map, eggs skipped, as before. |
| `expect-avatar-map N` | Passes if the Avatar and the current view are on map N. |
| `expect-pos X Y Z` | Passes if the Avatar stands on that tile. |

A crossing test is: `teleport` onto the egg's tile with `eggs`, `wait`, `expect-avatar-map` and `expect-pos` for the landing, then step back. The scenario `tools/mui/tests/mapsplit-selftest.mui` checks the commands on map 0 (stock Serpent Isle has no map 1). Run it with `tools/mui/tests/run.sh tools/mui/tests/mapsplit-selftest.mui`.

## Empty-move warning (`usecode/intrinsics.cc`)
A usecode position with three elements (`[x, y, z]`) leaves the object on the map it is on. A retail move meant for another map then lands in whatever is at those coordinates on this one.
- `config/debug/warn_empty_move` (yes or no, default no, restart). When yes, `move_object` without a map number writes one line to stderr if the destination tile has no ground on the object's current map.
- `config/debug/warn_empty_move_shapes`: ground shape numbers separated by commas that count as empty (the game's void shapes). Blank counts only tiles with no ground at all. The terrain table is read, so a chunk that is not loaded yet is judged too.
- Log only. Nothing moves differently, with the key on or off. Moves with a map number, and moves of an object that is not on the current map, are not checked.

Example line: `warn_empty_move: move_object put an object (shape 488) at (3, 3, 0) on map 0 where the ground is empty (flat shape 10); the position has no map number.`

## Tests and timings
Selftest scenario: 6 pass, 0 fail. Headless usecode run (`tools/test/run-headless.sh -u` with a two-move test, config set through `EXULT_TEST_GAMEPLAY_EXTRA`): key on with shapes `10` logs the empty-ground moves; key off logs nothing. No per-frame work, so no timing cost.

## Limits and next
- The void shape numbers are per game; set the second key from the map data.
- Only `move_object` is checked, not egg placement or `UI_update_last_created`.
- Next: the map split's crossing scenarios use the three selftest commands.
