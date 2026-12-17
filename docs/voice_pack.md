# Voice clip packs
Exult can play pre-made voice clips for conversation pages and for the text over people's heads (barks). It is off unless you turn it on. With it off, or with no pack, the game behaves exactly as without the feature: no file is opened and no memory is held. A line with no clip is read by live read-aloud (see [tts.md](tts.md)) when that is on.
Edition T (shared technology). The format is fixed by the contract `.agents/tasks/voice/pack-format.md` (version 1). The tool that makes packs is separate; no clip and no index is ever committed (`/voice/` and `*.ogg` are in `.gitignore`).
## Credit
The idea comes from Britannia Relit's voice-over player (`usecode/voiceover.cc`, GPL-2.0-or-later), read as prior art. Nothing is copied. It differs in keying a clip by the text and the speaker rather than by usecode position, so a pack survives a recompile of the mod, and in falling back to live read-aloud rather than going silent.
## Turning it on
| Key (`exult.cfg`, `config/audio/voice/`) | Values | Default | Meaning |
|---|---|---|---|
| `enabled` | `yes`, `no` | `no` | Master switch. `no`: nothing is read and no file is opened. |
| `path` | a folder, or empty | empty | A folder holding `index.tsv`. Empty: the search below. |
| `barks` | `yes`, `no` | `yes` | Play clips for barks. Needs `enabled`. |
Options, Audio page: **Voice clips** and **Voice clips for barks**. Changes apply from the next conversation. The keys are not under `config/audio/tts/`, so Read aloud can be off while a pack plays. With both on, a page that has a clip plays the clip and live read-aloud skips that page.
Search order, the first folder holding an `index.tsv` wins and packs are never merged: `config/audio/voice/path`, then `<PATCH>/voice/<game>/`, then `<DATA>/voice/<game>/` (`<game>` is `bg` or `si`).
## How a line is found
The shown text is converted to UTF-8, then normalised: the player's name becomes `{avatar}` (whole word, case sensitive), each `*` becomes a space, runs of whitespace (U+0009 to U+000D, U+0020, U+0085, U+00A0) become one space, the ends are trimmed. Nothing else changes. The key is the FNV-1a 64 bit hash of those bytes, 16 lower-case hex digits, with the speaker: `n<NPC number>`, then `f<face number>`, then `-` (any). The first row found whose file exists wins. A bark tries a bark row before a page row for each speaker. No hit means live read-aloud speaks it.
A word for the Avatar's name counts a letter, a digit or an apostrophe as part of a word, and so does any byte of a multi-byte character. The Avatar's own lines are not looked up.
## Pack on disk
```
voice/<game>/index.tsv
voice/<game>/clips/<hh>/<hash>.<speaker>.ogg     (the speaker "-" is written "any")
```
`index.tsv` starts with `# sir-voice-pack 1 game=si lang=en hash=fnv1a64 norm=1 audio=ogg-mono-22050`, then a column line, then one row per clip: `hash`, `speaker`, `kind` (`page` or `bark`), `ms`, `cast`, `file`. A header that does not match is ignored with one log line. A row whose file name is absolute, holds `..`, a backslash or a drive is skipped. A clip is Ogg Vorbis, mono, 22050 Hz, at most 60 seconds; the player refuses others. The index holds hashes, never text.
## Barks
A clip bark plays when the speaker is a numbered NPC (not the Avatar) within 16 tiles of the Avatar, and fewer than 3 clip barks are playing. Gain is 1 up to 4 tiles and `4/d` out to 16 tiles (it halves as the distance doubles), times the speech volume. Pan is `p = clamp(dx / 16, -1, 1)` with equal power (`cos` and `sin` of `(p + 1) * pi / 4`), so the centre is 0.707 on each side. A conversation line cuts the clip barks. A bark with no clip is spoken live as before. The gain and pan are baked into a stereo copy, so the mixer needs no change.
## Stopping
A page clip stops at once when the page is advanced, an answer is chosen, Escape is pressed, the window closes, or the next page has no clip (the previous clip is cut, then live read-aloud speaks). It never blocks the game loop and uses no thread: the Ogg is decoded when the line is shown.
## For testers
`EXULT_VOICE_LOG=1` prints one line per event (`configure`, `pack`, `hit`, `miss`, `missing`, `start`, `stop`, `reject`, `drop`), each ending `t=<ms>`. The unit test is `audio/Voice_pack_test.cc` (`make check`). The headless scenario is `tests/sir/clip_pack_test.sh`, with a pack of generated tones made at run time by `tests/sir/make_tone_pack.py` in a folder of the run's own.
## Files
`audio/Voice_pack.{h,cc}` (pure: normalise, hash, index, lookup, folder search, gain and pan), `audio/Voice_player.{h,cc}` (config, the Ogg decode, the mixer), hooks in `audio/Tts.cc` (`say`, `stop`, `end_session`, `configure`), the conversation hook in `gumps/Mui_dialogue.cc`, the bark hooks in `objs/objs.cc` and `usecode/ucinternal.cc`, and the two Options rows in `gumps/Mui_options_model.cc`.
## Known limits
- Wall muffle is not done: the contract leaves it out of version 1, and there is no cheap line-of-sight test that does not walk the map for every bark.
- Barks use their own gate (a numbered NPC, 16 tiles, 3 at once). `Bark_filter` from `feature/tts-barks` also checks that the speaker is on screen and drops stale and repeated barks; when the two meet, a bark passes `Bark_filter` first.
- Only the themed conversation styles (Enhanced, Modern) are hooked, as read-aloud is. Classic follows when read-aloud's Classic hook exists.
- The player's answer choices, books and signs are not voiced.
- No pack ships with the engine or the mod. Whether a generated pack may ship is James's open rights question; until then a pack is made on the player's machine from the player's own game. AI voices, where used, are labelled as such in the credits.
