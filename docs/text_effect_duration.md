# Floating text duration (edition T)

Stock Exult removes every floating text (`Text_effect`) after exactly 10 ticks, whatever its length (si-restored #15).

Config key `config/gameplay/text_effect_duration` (percent, default 100, clamped 100-400):

- 100 (default, or key absent): 10 ticks, identical to stock.
- Above 100: the base time is 10 ticks plus one per 4 characters beyond 20 (base capped at 40), multiplied by the percentage, capped at 120 ticks. Text never lasts less than stock.

The key is read once when a text is created. Nothing runs per frame. The maths is in `text_effect_ticks.h` and is covered by `text_effect_ticks_test` in `make check`.

Not done here: an Options row, the `mui_config_keys.txt` entry and the registry block (this branch is cut from upstream, which has none of them; they go in the wiring commit at integration), and the viewport clamp from the proposal.
