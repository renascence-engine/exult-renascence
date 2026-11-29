# Controller (gamepad) support, part 1: world play and the map

Play the world with a gamepad: walk, use, look, drag items, fight, open the map, open the game menu. Part 1 covers the world and the windows that open on top of it by their key actions. Moving around inside the themed windows with the pad (focus, tabs, lists) is part 2, after the window navigation of UI round 2 (R11).

Exult already opened every SDL3 gamepad and read the left stick. Nothing of that changed. This adds the buttons, the triggers and the right stick on the same events, and turns them into key actions.

## How it works
- Every pad button is a key with a private key code. In a keys file or the key bindings editor it is written like any key: `PAD_A`, `PAD_LB`, `Shift-PAD_LB`. A button is rebound the way a key is.
- The left trigger (LT) is the modifier of the pad, like Shift. `LT` held with LB is `Shift-PAD_LB`.
- The default map is `data/controller_map.txt` (bundled in `exult.flx`). A mod can ship its own `<PATCH>/controller_map.txt`, or `config/input/controller/map` names a file. The lines of the `world` context become key bindings (hidden from the F1 help). A keys file with no pad key at all gets them added; a keys file with any pad key is the player's own set.
- The pad standard of SDL3 applies, so Xbox, PlayStation, Switch Pro, 8BitDo and Steam Deck pads map the same way.
- With no pad, or `config/input/controller/enabled = no`, none of this runs: no key binding is added and the pad events are ignored. The left stick keeps walking either way.

## Default map (Xbox names)
| Button | Does |
|---|---|
| Left stick | Walk; a small push walks slowly, a full push runs (unchanged) |
| Right stick | Moves the cursor |
| A | Double-click at the cursor: use, talk, open, pick up |
| X | Click at the cursor: look at it. Hold and move the cursor to drag an item |
| B | Close windows; with none open, the game menu |
| Y | Combat on or off |
| Menu | Game menu |
| View | Inventory |
| LB, RB | Previous or next party member's inventory |
| RT (hold) | Snap: flick the right stick to jump the cursor to the next object in that direction |
| L3 (hold) | Radial menu: point the right stick at Inventory (up), Spellbook (right), Journal (down) or Combat (left), let go to use it |
| D-pad Up | The map |
| D-pad Left | Spellbook |
| D-pad Right | Journal |
| D-pad Down | Eat |
| LT + LB | Next combat target, nearest first. The cursor jumps to it; in combat the party attacks it |
| LT + RB | Auto-target on or off: in combat, with no live target, the nearest hostile one is chosen |
| LT + Y | Pause combat |
| LT + A | Target mode |
| LT + X | Stats |
| LT + B | Quick-save |
| LT + Menu | Save and restore |
| LT + Down | Use healing items |
| LT + View | Face stats |

In a wait for a click (the map, target mode, "use on...") A and X click where the cursor is and B cancels, as Esc does. The right stick still moves the cursor.

The names follow the pad in use. A PlayStation pad shows Cross, Circle, Square and Triangle and L1/R1/R2; a Switch pad its own letters; the Steam Deck's names are the Xbox ones with L1/R1/R2. `config/input/controller/glyphs` (`auto`, `xbox`, `playstation`, `nintendo`, `deck`) forces one. With no pad, Xbox names.

When a pad is plugged in during play, a line tells the player what A, X and B do.

## Combat targets
LT + LB lists the hostile, living actors on screen around the Avatar, nearest first (a tie goes to the lower id so the order never flickers), and picks the one after the current target, wrapping at the end. Hostile means evil or chaotic alignment, in a fight, or after a party member. The cursor jumps onto it. In combat the Avatar attacks it the way a double-click does.

## Settings
| Key | Default | Meaning |
|---|---|---|
| `config/input/controller/enabled` | yes | Buttons, triggers, right stick. Also on the Input page of Options (themed menus): Gamepad buttons |
| `config/input/controller/deadzone` | 25 | Right stick dead zone in percent |
| `config/input/controller/cursor_speed` | 100 | Cursor speed in percent |
| `config/input/controller/glyphs` | auto | Button names in hints |
| `config/input/controller/map` | (none) | A map file to use instead of the bundled one |

## The map file
```
# context [LT+]BUTTON = ACTION [numbers]
world A     = PAD_DOUBLE_CLICK
world LT+LB = PAD_TARGET_NEXT
world UP    = USEITEM 178 0
```
Contexts: `world` (used now), `window`, `conversation`, `radial` (read, used by part 2). Buttons: A B X Y VIEW MENU L3 R3 LB RB UP DOWN LEFT RIGHT SHARE RT. Actions are the key actions of the key bindings. A bad line is skipped and reported on the console; the rest loads.

New key actions: `PAD_CLICK`, `PAD_DOUBLE_CLICK`, `PAD_CURSOR_SNAP`, `PAD_RADIAL`, `PAD_PARTY_NEXT`, `PAD_PARTY_PREV`, `PAD_TARGET_NEXT`, `PAD_AUTO_TARGET`. Their texts are exultmsg 0xFC0-0xFC7; the whole block is 0xFC0-0xFFF.

## Code
| File | Role |
|---|---|
| controller/Controller_map.{h,cc} | The map parser. No SDL. |
| controller/Pad_logic.{h,cc} | Stick shaping, cursor step, target order, snap, radial and trigger edges. No SDL, no game state |
| controller/Controller.{h,cc} | SDL events to key events, cursor, targets, hints, test hooks |
| controller/Controller_map_test.cc | Unit test (`make -C controller check`) |
| exult.cc | `Controller::observe` on every event, `Controller::tick` once a pass, `Controller::click_event` in `Get_click` |
| keys.cc | The pad key names, the key actions, the pad defaults in `LoadDefaults` |
| tools/mui/tests/controller.mui | Headless scenario with SDL's virtual Xbox gamepad |

## Tests
```sh
make -C controller check                                   # parser and arithmetic
.agents/tasks/controller/run-pad.sh -e <exult> -s tools/mui/tests/controller.mui    # headless, new game
```
The scenario creates an SDL virtual gamepad of the Xbox type and plays through the opening scene (about 45 s), then: checks the pad keys in the key bindings, moves the cursor with the right stick, opens a chest with A, closes it with B, picks up and drops a torch with X, opens and closes the map, cycles three monsters, turns auto-target on, walks with the left stick, opens the game menu, and checks that nothing happens with the pad turned off.

Three more scripts run the same way: `controller_off.mui` (with `-c "<controller><enabled>no</enabled></controller>"`: no pad key is bound and the buttons do nothing), `controller_badmap.mui` (with `-c "<controller><map>/tmp/bad-map.txt</map></controller>"` and a map of broken lines: they are reported and skipped, the good ones load), and `controller_stock.mui` (no pad at all, used for the leak comparison with the base build).

`controller_perf.mui` measures what the pad costs per main-loop pass (`pad bench N` times `Controller::tick`): with no pad `tick` returns on its first test (about 3 ns), with a pad in use and the sticks centred it takes about 0.2 to 0.3 microseconds. Nothing runs between passes and no thread is used, so the worker thread count does not matter.
## Limits of part 1
- Classic windows and the themed windows take no pad input yet (part 2). B, and the world buttons, work while they are open but do not move inside them.
- No on-screen keyboard: text fields keep the keyboard. Save names get a default.
- The radial menu has four fixed entries and shows the name of the chosen entry as text. The tools bar's slots replace them when it lands.
- Touch screen, back buttons and trackpads of the Steam Deck are Steam Input's job.
- Pad glyphs appear in the connect line and the radial text. Other screen text that names keys is not changed.
