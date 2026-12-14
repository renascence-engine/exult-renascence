# Party formation

Two opt-in options that make the party walk and take orders as it does in the original games. Both are off
by default; off is stock Exult.

Adapted from XCAST3D's `standalone/formation` branch (commit `552e30f98`, Quest of the Companions,
github.com/xcast3d/exult-co-op-mode, GPL-2.0 or later, the same licence as Exult). His change is re-applied
as our commit with a `Co-authored-by` trailer naming him, the file headers of `party.cc`, `party.h` and
`party_formation_core.*` carry a credit line, and he is listed in `AUTHORS`. Thank you, XCAST3D.

## The options

| Config key | Default | What it turns on |
|---|---|---|
| `config/gameplay/party_formation/walk` | `no` | The original game's formations by party size, single file at doors, two columns through passages and along swamps, doors that open when the party walks into them and close behind the last member, and a sideways step when the leader turns right round. |
| `config/gameplay/party_formation/commands` | `no` | Shift+O (put the party in order) and Y (hold and follow). |

`walk` also needs Exult's own `config/gameplay/formation` (default `yes`), which decides whether the party
walks as a formation at all. If that is `no`, `walk` does nothing. Change the options in Options > Engine
(Classic game engine page, and the themed Options window); a change applies at once.

With `walk` off, `Party_manager::get_followers` calls the stock walk, which is kept as
`get_followers_stock`, `move_followers_stock` and `step_stock` with the stock tables, swamp avoidance is
off, and every other hook (doors, turning, `Actor::follow`) returns at once. With `commands` off, the two
key actions return at once and nothing is held.

## Formations (walk)

A formation is a set of spots, in tiles from the leader with the party facing north: x to its right, y
behind it. There is one shape for each number of followers (1 to 8), as in the original game:

```
1: (2,2)
2: (-2,2) (2,2)
3: (-2,2) (2,2) (0,4)
4: (-2,2) (2,2) (-1,4) (1,4)
5: (-2,2) (2,2) (-2,4) (2,4) (0,6)
6: (-2,2) (2,2) (-1,4) (1,4) (-2,6) (2,6)
7: (-2,2) (2,2) (-3,4) (0,4) (3,4) (-2,6) (2,6)
8: (-2,2) (2,2) (-3,4) (0,4) (3,4) (-3,6) (0,6) (3,6)
```

The original had seven followers. The party cap here is eight, so the eighth row is ours (a third row of
three under the row of three). The first follower in the party order has the first spot, so Shift+O decides
who stands where. The table and its tests are in `party_formation_core.cc` (pure geometry, no game state).

The formation faces one of four ways, and turns after two straight steps the new way (a key tapped on the
way into a diagonal does not swing the party round). On a turn it is used as it is or mirrored (left and
right exchanged), whichever is nearer where everyone stands, so nobody crosses the whole party. Each
follower steps toward its own spot, front row first; one three tiles or more away walks there half as fast
again as the leader.

Near a door, along swamp ground, or between walls on both sides, the party goes in single file (doors) or in
two columns along the leader's trail (swamps, passages), for a few steps after. Followers keep out of
swamps and out of houses the leader is not in. Walking into a closed door opens it (a locked one says
"Locked"); the door stays open until the last party member is through, then closes. A follower shut in
behind a door for 2.5 seconds gets it opened. One that has come no nearer for 2.5 seconds and is more than
12 tiles from the leader anywhere else walks to the leader by path, or with no way there is put beside them.
A member who is asleep, paralysed or knocked out (no health left) is not walked with the party: it stays
where it is, as in stock Exult's `Actor::follow`.

## Party order (Shift+O) and hold (Y)

- **Shift+O** rings the first face on the faces bar. Arrow keys move along the faces, Space picks the face
  up and puts it down (the others shift over), Escape puts it back or finishes. It takes the faces bar: if
  it is hidden, the game says so and does nothing. It needs two followers.
- **Y** calls "Hold here!": members who walk with the party stop (after a few steps the way they were
  going) and now and then look about, step a tile, or say an idle line. **Y** again calls "Journey Onward!"
  and they follow. A change of map also ends the hold. A save writes held members as following.

Existing players have their own `keys.txt`, which is not rewritten: add `Shift-O party_order` and
`Y party_hold` in the key bindings window or the file. New installs get them from `defaultkeys.txt`.

## The mod's ox, caves, boats and the make-room rule

- Only members on `follow_avatar` or `combat` are held. A member usecode has parked on `wait` (the mod's ox,
  NPC 392, outside stairs, caves and boats; a companion told to wait at home) or `loiter` is left alone, so
  Y then Y never sends it after the Avatar. The formation leaves out `wait` and `loiter` members, so the
  others close up; when usecode sets the ox back to `follow_avatar` it takes its place on the next step.
- Release only touches members the hold took and that are still in the party.
- A member taken out of the party (make room, dismissal, death) goes through `Party_member_left`: it is
  dropped from the hold lists and an order in progress ends. A member who joins mid-walk takes its place on
  the next step and is not held.
- No NPC, shape or quest number is in the C++.

## Ids and files

- exultmsg ids 0x1340-0x135F (registry block 28): 0x1340-0x1343 the two options' labels and help,
  0x1344 and 0x1345 the key texts, 0x1346-0x1351 speech and hints.
- Key actions `PARTY_ORDER` (0x1344) and `PARTY_HOLD` (0x1345), normal keys, defaults Shift-O and Y.
- Environment: `EXULT_PARTY_LOG=<file>` (why the party walks as it does, step by step) and
  `EXULT_HOLD_LOG=<file>` (idle actions). Both were `QOTC_*` in his branch.
- No data file, save file or usecode intrinsic. The party order is the stock saved party array.

## Timings

The two frame hooks (`Party_doors_frame`, `Party_hold_frame`) return at once when there is nothing to do
(no door waiting and `walk` off; nothing held) and otherwise run at most ten times a second. The ring on the
faces bar repaints only when it changes. Frame-time figures: measured at integration, as this is not a
render feature.

## Stock-unchanged proof

With both options absent the party walk and the picture match the base (sir-integration 012cb9988). Same
headless script, `tools/mui/tests/run.sh` with `EXULT_BIN` set to each binary and `SDL_VIDEO_DRIVER=dummy`:
three followers walk east, south and north-west, then eight followers walk, then the Fawn still. The Avatar's
and each member's tile is logged by `log-party` after each wait.

- Base binary: a worktree at 012cb9988 plus the scenario helper commands only (`player-walk`, `party-add`,
  `log-party`, `shot`), no party code. Feature binary: this branch with its wiring branch.
- Party tile logs: the settled lines (every line taken after a 1.5 s or longer wait with three followers) are
  byte-identical in four runs (two base, two feature), md5 ea360b37c0634aadbf06df9f73c659e3. Lines taken
  while moving, and the eight follower walk, differ between two runs of the same binary, because a walk is
  timed by the wall clock. They are not used as proof.
- Fawn still (960x600, world paused): all differences between any two of the four runs, base against base
  included, lie in one animated box (x 393..534, y 204..357). Outside the box 0 pixels differ between the
  base and the feature runs. The start-of-game still is not deterministic and is not used.
- `get_followers_stock`, `move_followers_stock` and `step_stock` are byte-equal to the base functions.
- The shared helper `Clear_to_leader` returns at once when asked from the leader's own tile. Before, its
  `while (--dist)` loop never ended there, and the game hung (seen with the party turning round in single
  file at a door). No run that did not hang changes.

## Tests
- `make check`: `party_formation_test` (the formation table and mirroring).
- Headless, on the integration wiring: `tools/mui/tests/party-formation-run.sh` (walk, eight followers,
  hold and order) and `tools/mui/tests/party-doors.mui`. The second has eight followers walk in through a
  house door and out again, then two. Every follower must be within 12 tiles of the Avatar 5 seconds after
  it stops, which means it is through the door. A knocked-out member must stay where it lay.

## Known limits

- A held member stands on `wait`, so it does not take part in a fight until the hold ends (Y again).
- The faces bar (`Face_stats`) was written for seven followers (`party[8]` holds the Avatar and seven); with
  eight followers that is Exult's limit, not this feature's, and the order ring is not drawn for a place the
  bar has no face for.
- XCAST3D tested it in Black Gate. Serpent Isle has not been played through with it yet.
- Controller: the stick walks through the same code, so it gets the formations and doors; Shift+O and Y have
  no controller buttons yet.
- Smooth walking and this feature touch the same lines of `party.cc` and `exult.cc`; they merge on the
  integration branch.

## What's next

Controller buttons for the two actions; a Serpent Isle playthrough; a thank-you note on his thread once James
agrees.

## Credits
Source: https://github.com/xcast3d/exult-co-op-mode (Quest of the Companions), branch `standalone/formation`, commit `552e30f98`.
Author: XCAST3D (GitHub `xcast3d`, <5777946+xcast3d@users.noreply.github.com>; his commits also carry <xavier@xcast3d.com>).
Licence: GPL-2.0 or later, the same as Exult. His commits add no files of their own, so no separate copyright header exists to keep; the Exult headers are unchanged and each adapted file carries a "Portions adapted from XCAST3D" line.
What is his: the formations by party size, single file at doors and two columns in passages, party doors, Shift+O party order, Y hold and follow (`party.cc`, `party.h`). What is ours: the options and their defaults, `party_formation_core.*` and its unit test, the themed Options rows, the door fixes and the tests. His `STANDALONE.md` is not carried. Every feature commit has a `Co-authored-by` trailer for him; AUTHORS lists him. Thank you, XCAST3D.
