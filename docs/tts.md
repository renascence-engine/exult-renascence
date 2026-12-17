# Read Aloud (Text to Speech)

Exult can read the story text of conversations aloud with a voice from your system or from a voice program you choose. It is off unless you turn it on. With it off the game behaves exactly as without the feature: no voice engine is created, no library is loaded and no thread is started.

This first part reads **conversations** in the Enhanced and Modern conversation styles (the themed conversation panel, see [modern_dialogue.md](modern_dialogue.md)). Books, scrolls, signs and the Classic conversation style follow later (see [Known limits](#known-limits)).

## Credit

The idea and the approach come from zirize's read-aloud patch for Exult (exult discussion #1074, repository `zirize/exult-tts`): speak each conversation page when it is shown, say the speaker's name only on the first page after the speaker changes, strip the game's markup, stop on the next page or when the window closes, and hand the text to an external voice program such as Piper. The code here is written fresh (the patch is GPL-2.0, like Exult, and was read only to learn from it). It differs in using the platform's own voices through a backend interface, and in handing the rendered audio to Exult's mixer.

## Turning it on

Options, Audio page: **Read aloud** (Off or On), **Narrator voice**, **A voice for each character**, **Speaking pace** and **Creatures speak**. The voice list is filled from the system once Read aloud is On and applied; reopen Options to see it. The list shows each voice's language and quality, best first. Changes apply from the next conversation.

| Key (`exult.cfg`, `config/audio/tts/`) | Values | Default | Meaning |
|---|---|---|---|
| `enabled` | `off`, `on` (`yes` and `no` are read too) | `off` | Read conversations aloud. |
| `backend` | `auto`, `system`, `speechd`, `command`, `fake` | `auto` | `auto`: the command if one is set, then the platform voice (macOS, Windows), then speech-dispatcher (Linux). `fake` is a test tone. |
| `voice` | voice identifier, or empty / `auto` | empty | The narrator voice. Empty: the best voice installed (see below). |
| `command` | a command line | empty | A voice program: text on its standard input, WAV or raw PCM on its standard output. |
| `command_rate` | 8000 to 96000 | `22050` | Sample rate of raw PCM from the command (a WAV states its own). |
| `rate` | 50 to 200 | `100` | Pace in per cent. 100 is the game's natural pace, 90% of the voice's own; the pauses at punctuation scale with it. |
| `volume` | 0 to 100 | `100` | Per cent, on top of the speech volume. |
| `avatar_voice` | a voice id, or empty | empty (auto) | The voice for the answer the player picks. Auto: the best other voice of the Avatar's gender (the narrator's voice is avoided); with one voice installed, the same voice at a lower or higher pitch. |
| `speaker_names` | `yes`, `no` | `no` | Name the speaker on the first line after the speaker changes. Off by default: only what the NPC says is read. |
| `pacing` | `smooth`, `off` | `smooth` | Render a line a sentence at a time and set its pauses (see Pacing). `off`: as the voice makes it. |
| `pause_sentence` | 0 to 2000 | `280` | Milliseconds between two sentences (pacing `smooth`). |
| `pause_clause` | 0 to 1000 | `110` | Milliseconds a pause at a comma, colon or semicolon is cut to (pacing `smooth`). |
| `voice_per_character` | `yes`, `no` | `yes` | A voice for each character (see below). `no`: everyone is read by the narrator voice. |
| `creatures` | `yes`, `no` | `no` | Also read creatures (monster-class shapes: animals, ghosts, goblins). |
| `ssml` | `yes`, `no` | `yes` | Use SSML (pauses, phonemes) on engines that read it (macOS 13 and later). |

## Choosing the voice

With no voice set, Exult takes the best voice installed for the game's language (`en`, `fr`, `de` or `es`, from the game's language setting). Quality comes first: Premium, then Enhanced, then Standard. Among voices of equal quality, English prefers en-GB, then en-AU, then en-US; other languages prefer their own country (fr-FR, de-DE, es-ES). Novelty voices (Bells, Zarvox and similar) are never picked by themselves. A voice installed later is used from the next conversation with no setting changed.

Standard (compact) voices sound robotic. On macOS, when only Standard voices are installed, the Options help line says how to add a better one: System Settings > Accessibility > Read & Speak, then click the small (i) button beside System voice (macOS 26; on older macOS: Accessibility > Spoken Content > System voice, then the (i) button or Manage Voices), then download a Premium voice, for example English (UK) or (Australia). Picking a Premium name in the pop-up does not download it. Siri voices cannot be used by apps.
## A voice for each character
With `voice_per_character` on, every speaker gets a voice of its own, and keeps it:
- **By sex.** The engine's data marks women (the sex flag, the NPC's paperdoll entry). Otherwise a word in the shape's name decides (woman, wench, priestess, female; man, king, male). A numbered NPC with no sign of a woman is read as a man. A speaker known by name only is split by the hash. The data is incomplete (some women are unmarked), so the cast file below can set `sex=f` or `sex=m`.
- **By a stable hash of the NPC number** the voice is picked from the installed voices of that sex. The pool takes the best qualities installed, accents in the order en-GB, en-AU, en-US, then others, and is widened to at least three voices where it can. The same NPC gets the same voice on every run and machine with the same voices installed.
- **A small fixed pitch (up to 8%) and rate (up to 6%) offset** from the same hash makes two NPCs on one voice sound different.
- **Creatures** (monster-class shapes) are not read unless `creatures` is on or the cast file names them. **The Avatar's own words in a conversation** have the narrator's voice unless the cast file names one; the answer the player picks is said once, in the Avatar's voice (`avatar_voice`, see What is spoken).
- **A voice that is missing** (named in the cast file, or the narrator voice removed) falls back to the pool, then to the narrator voice, then to the engine's default voice; nothing is lost and nothing fails.
`<PATCH>/tts_names.txt` casts speakers (used when there is no `voice_cast.tsv`):
```
# speaker = voice [pitch=1.05] [rate=0.95] [sex=f]
3   = Jamie  pitch=1.00 rate=0.97     # Iolo: an NPC number
Batlin = Lee pitch=0.84               # or a name as shown (any case, * is a wildcard)
74  = auto sex=f                      # keep the pool's voice, say the sex
280 = none                            # not read
```
The voice is a name or an identifier, `auto` or `none`. Pitch and rate are factors from 0.5 to 2. Lines that are not understood are skipped and counted in the log. Missing file: everyone is cast by sex and hash.
### The shared cast file, `voice_cast.tsv`
`<PATCH>/voice_cast.tsv` is the cast file the mod keeps at `mod/npcs/voice_cast.tsv`, one row per character. When it is there and has at least one usable row, it is read **instead of** `tts_names.txt`. Without it, `tts_names.txt` is read as before; with neither, nothing changes. It is tab-separated UTF-8 with a header line and `#` comment lines. The engine uses these columns and ignores the rest (the voice generator of the clip pack uses them):

| Column | Used as |
|---|---|
| `id` | A row whose id starts `generic-m` or `generic-f` is the fallback of that sex. |
| `npc`, `face` | The key. A speaker is found by NPC number, then face number, then the generic row of its sex. A name is never a key. |
| `sex` | `m`, `f` or `n`: the sex for the voice pool. Beats the game's data. |
| `tts_voice` | `auto` or empty (the pool), `auto-male`, `auto-female` (the pool, with that sex), `none` (not read), or a system voice name or id. A voice that is not installed falls back to the pool. |
| `tts_pitch`, `tts_rate` | Factors from 0.5 to 2. Empty keeps the engine's own small offset for that NPC (it is what makes two NPCs on one voice sound different); a number is used exactly. |

Columns are found by their header names, in any order. A header with no `id`, or with neither `npc` nor `face`, makes the file unusable. A row with a bad number is skipped and counted in the log. A row that names no voice does not override **A voice for each character: No** or a narrator voice chosen in Options (every character has a row, so a row alone is not a casting). Characters with no row use the pool by sex as before.

## SSML pacing and voices
- Text is joined into whole sentences and paragraphs: word-wrap line breaks become spaces, so a voice does not stop at the end of each screen line.
- Where the voice engine reads SSML (`AVSpeechUtterance` `ssmlRepresentation`, macOS 13 and later) and `ssml` is on, a line said **whole** (the platform plays it, or `pacing` is `off`, or the engine is slow to restart) is sent as one SSML document with breaks: short at commas, longer at full stops, ellipses and dashes, longest at paragraph breaks, scaled with the pace.
- A line said **a sentence at a time** (`pacing` `smooth`, the default on macOS) takes its pauses from the Pacing section above. Each of its sentences that has a phoneme is sent as SSML too, with the voice's pitch and rate in a `<prosody>` element.
- In both, pitch and rate go in `<prosody>`: macOS ignores the utterance's own once it is made from SSML. If the system rejects the markup the line is read as plain text. With `ssml` off no SSML is made, so phonemes are not used either.
- A line from a new speaker has 350 ms of silence in front of it, put into the audio itself so every backend has it.
- The default pace is 90% of the voice's own, with an Options slider (70% to 130%).
## A neural voice: Piper and other programs

For a natural voice that does not depend on the system, set `config/audio/tts/command` to a voice program. Exult writes the text of each line to a temporary file and runs the command with that file as its standard input. Whatever the command writes to standard output is read as a WAV file (16-bit PCM) or, if it is not a WAV, as raw 16-bit mono little-endian PCM at `command_rate`. The audio is then played through Exult's mixer, so it follows Exult's speech volume and pause. The text never becomes part of the command line. Nothing is bundled with Exult; install the program and a voice yourself.

[Piper](https://github.com/rhasspy/piper) (an offline neural voice) with a downloaded voice model:

```xml
<tts>
  <enabled>on</enabled>
  <command>piper --model /path/to/en_GB-alan-medium.onnx --output-raw</command>
  <command_rate>22050</command_rate>
</tts>
```

`--output-raw` writes raw PCM at the model's sample rate (see the model's `.onnx.json`, `audio.sample_rate`); set `command_rate` to match. A program that writes a WAV to standard output needs no `command_rate`, since the rate is read from the file. espeak-ng, for example: `espeak-ng --stdout -v en-gb` (WAV). On Windows the command runs through `cmd`, so use a full path in double quotes if it has spaces.

A new line or a stop drops the result of a command that is still running; the program itself is not stopped (one line is short). The first line can be slow while the program loads its model.

## What is spoken

- Each page of an NPC's text, once, when it is shown, in that NPC's voice (the narrator voice when `voice_per_character` is off). No speaker name is read (`speaker_names` can turn it back on).
- The answer the player picks, once, in the Avatar's own voice, before the NPC replies. The NPC's next page is rendered at once and starts after the answer has been said.
- Barks over people's heads, when Speak barks is on (see Barks below).
- Never: the speaker's name (by default), the list of answers while it is on screen, menus, help lines, the history.

The text is cleaned first (`Speech_text::clean`):

- The click marker `*` and carriage returns are dropped. `^x` is a capital. `@` is a quote. Runs of white space collapse.
- A line break or `~` page break after unfinished text, and an ellipsis (`...` or `…`), become a sentence pause (a full stop), so the voice breathes where the writer did. Old forms (thee, thou, 'tis) are left as written and the pronunciation list (below) says how they sound.
- Control characters are dropped. Bytes of the game fonts are mapped to UTF-8 with the font map.
- Serpentine runes, and anything set in a rune font, are dropped, so unread script is never spoken.
- The placeholder `<Avatar>` is replaced with the Avatar's name.
- A page with nothing speakable is silent and stops the line before it.

## Barks
Barks are the short lines that float over a person's head: schedule barks, companions' remarks, quest barks. With Read aloud and **Speak barks** on, a bark is spoken through the same voice, queue, cleaning, pronunciation list and volume as a conversation. 
**Switch.** Options > Audio > Speak barks (indented under Read aloud), in every style. Config `config/audio/tts/barks`: `auto` (default), `on`, `off`. `auto` is on in Enhanced and Modern and off in Classic, so Classic is unchanged. It only has an effect while Read aloud is on. The row shows the resolved value and writes an explicit `on` or `off` when changed; the change applies at once. The row is not greyed out while Read aloud is off; its help says it needs Read aloud.
**What is spoken.** A bark from a numbered NPC (party members and companions included) who is on screen and 16 tiles or less from the Avatar. Never spoken: an animal. A speaker whose shape is in `data/tts_bark_silent.txt` (bundled in `exult.flx`; the animals named as such in each game's shape names: cat, dog, cow and ox, pig, sheep, chicken, horse, deer, fox, wolf, bear, bat, rat, mouse, rabbit, snake and birds; the file lists the shape numbers per game, and why it is a list: the game's shape classes cannot tell animals from people) or in `<PATCH>/tts_bark_silent.txt` (adds to it) makes a sound, not speech. Its bubble still shows, and a `sound_map.txt` rule for `event=item_say` on its shape still plays ([sound_map.md](sound_map.md#item_say), `gap=` rate-limits it); with no rule it is silent. Format: one line per game, `si 495 496`, `bg 0x1A4` or `all 12`. This is about barks only; a talking animal keeps its conversations. Never spoken: item and object labels, numbers (hit points, "(12) Name" cheat text), debug text, the Avatar's own text, and anything from a speaker who is off screen or further away. The hook is two calls, after the bubble is added: `Usecode_internal::item_say` (the usecode `item_say`, and `say` in scripts: schedule barks, banter) and `Game_object::say` (C++ barks such as shutters and meals). `Effects_manager::add_text` is not hooked, because it also carries names and numbers.
**Order and limits** (constants in `audio/Bark_filter.h`):
- One bark at a time. A bark never cuts a bark or a conversation line that is being said.
- Waiting barks (at most 3; a fourth drops the farthest) are said nearest first. A bark that has waited 3 s is dropped.
- The same speaker saying the same words within 10 s is dropped, so a looping schedule bark does not repeat.
- A conversation or Avatar line stops a bark that is being said and drops the barks that wait. A bark that arrives while a conversation line is being said waits behind it.
- A bark with nothing speakable (runes only) is silent.
**Voice.** The voice of the person who speaks, chosen as for their conversations (the cast file, then the pool by sex); the narrator voice when `voice_per_character` is off. A bark never says the speaker's name.
**Cost.** With Read aloud off, `Tts::bark` is one boolean test after its first call (the first call reads the config once). With it on, no per-frame work: a one-shot Time_queue event runs about every 200 ms only while a bark waits or is being said, then stops.
**Diagnostics.** `EXULT_TTS_LOG=1` adds `bark queued`, and `bark drop reason=not-a-person|non-speaking|off-screen|far|repeat|stale|nothing-to-say` lines; a spoken bark is a `say ... kind=6` line.
**Tests.** `audio/Bark_filter_test.cc` (`make check`: person, Avatar, on screen, 15/16/17 tiles, stale at 2999/3000/3001 ms, nearest first, the cap of three, repeats). The headless scenario `tests/sir/tts_barks_test.sh` (usecode `tests/sir/tts_barks.uc`, functions 0x2000-0x2009) runs with the fake voice: a near NPC is spoken; the Avatar, an item and an NPC 20 tiles away are not; repeats are said once; barks are said one at a time, nearest first; Classic at the default says none; with Read aloud off there is no TTS line at all; a conversation line cuts a bark; a dog and a cat (0x2007-0x2009) are dropped as non-speaking while a person next to them is spoken. The queued-behind-a-conversation and the 3 s drop are covered by the unit tests only: a usecode conversation cannot wait between its lines.
## Spoken forms of names and old words
Voices get names and old English wrong ("dost" for "dust", "Iolo" for "eye-OH-low"). Before a line is spoken, each word is looked up in a pronunciation list:
- **The Edition's list**, `data/tts_pronounce.txt` (bundled in `exult.flx`, 440 or so entries): the Serpent Isle and Ultima names (the companions, the NPCs, places, peoples and things), the spell words (Por, Kal, Vas ...), archaic forms (thee, thou, thy, dost, doth, hast, canst, mayest, knowest, 'tis, o'er, ne'er ...), dialect spellings (somethin, goin, cap'n) and sounds (hmmm, hrmph).
- **A mod's or player's list**, `<PATCH>/tts_pronounce.txt`, read after the bundled one. A line for a word replaces the bundled line, so a mod can correct or add words.
One entry per line, `#` starts a comment:
```
# word = respelling
dost = dust
# word = ipa:phonemes | respelling
iolo = ipa:aɪˈoʊloʊ | eyeoloh
# an abbreviation takes its full stop
dr. = Doctor
```
The macOS voice takes IPA through SSML (`<phoneme alphabet="ipa">`, measured: the voice honours it and the audio changes with the phonemes). Other voices (Windows, speech-dispatcher, a command) say the respelling, so every entry has one. Matching is on whole words, any case. A word is letters, digits and inner apostrophes (`thou'rt`); a leading apostrophe belongs to the word when the entry has one (`'tis`); a possessive `'s` after a word with an entry is kept (`Iolo's`). The speaker's name goes through the list too. Both files are read when a conversation starts. An IPA entry may be written between slashes (`ipa:/aɪˈoʊloʊ/`) and `ipa:` is read in any case.
To hear the list: `tools/tts/speak-test.sh` (macOS) speaks the words in `tools/tts/test-words.txt`, or the words you give it, or `--guess` (entries marked `(guess)` in the list: worked out from the spelling, not heard), `--all`, `--compare` (the voice's own reading first). `--no-play DIR` only renders WAV files.
## Pacing
A voice pauses as long at a comma as at a full stop. Measured with the macOS Premium en-GB voice (Jamie): 390 ms at a comma, colon or semicolon, 260 ms at a stop. A long NPC line has many commas, so it comes out in short pieces, which sounds like a stutter. With `pacing` = `smooth` (the default) the line is paced like this:
- A backend that restarts cheaply (macOS, the test voice) renders the line **a sentence at a time**. The sentence ends are found in the text; a title ("Mr.") or a number ("3.5") does not end one.
- The silence at the start and end of each sentence is dropped; a silence inside a sentence (at a comma) of 160 ms or more is cut to `pause_clause` (110 ms); the sentences are joined with `pause_sentence` (280 ms) of silence. The result is one buffer, so the mixer plays it with no gap of its own.
- Rendering costs about 55 ms a sentence once the voice is loaded. The first line of a voice takes about 450 ms more, so the voice is loaded (`warm_up`, nothing audible) when read-aloud is switched on.
- `pacing` = `off` leaves the line as the voice makes it (the earlier behaviour). Backends that play on their own (speech-dispatcher) or that start a program for each piece (a command) are not split.
- The Avatar's answer and the NPC's reply: the reply is rendered while the answer is playing and starts as soon as the answer ends, after a short pause, instead of waiting for the answer to finish before it is rendered.
## Stopping

Speech stops at once when the page is advanced (click, key), an answer is chosen, Escape is pressed, or the conversation window closes. A new page replaces the line being spoken. It never blocks the game loop. A backend works on its own thread (or the platform's), and hands the rendered audio over. The game loop plays it on the main thread while the conversation waits for input. Every line has a generation number, so audio for a line that was stopped is dropped.

## Audio path

| Platform | Voice | Audio |
|---|---|---|
| macOS | `AVSpeechSynthesizer` (`audio/speech_mac.mm`, the same source serves iOS) | Rendered with `writeUtterance:toBufferCallback:` into PCM, wrapped as WAV and played through Exult's mixer at the speech volume, so it follows Exult's volume and pause. |
| Windows | SAPI 5 `ISpVoice` (`audio/speech_win.cc`) | Rendered into a memory stream (22 kHz, 16 bit, mono), then the mixer, as on macOS. Written from the SAPI documentation; not run on the machine that wrote it (see below). SAPI does not offer the newer "natural" Narrator voices of Windows 11. |
| Linux and other POSIX | speech-dispatcher (`audio/speech_speechd.cc`), `libspeechd` opened with `dlopen` at run time | The server plays the audio itself, so the mixer does not carry it: stop is `spd_cancel`, volume is sent with `spd_set_volume`. A machine without speech-dispatcher reports the backend unavailable. |
| Any | A voice program (`audio/speech_cmd.cc`) | Its WAV or raw PCM through the mixer. |

If Exult's audio is off, the platform voice plays the line on its own output and the system volume applies.

The macOS voice needs the main run loop to turn to deliver its audio. The conversation wait loop calls `Tts::pump()` for that, and to start the rendered line in the mixer.

## For testers

Diagnostics, for tests and bug reports only: `EXULT_TTS_LOG=1` prints one line per event (`configure`, `voice auto`, `pronounce`, `say`, `sentence`, `start`, `stop`, `drop`), each ending in `t=<ms>` so the gaps can be measured. `EXULT_TTS_TRACE=1` (macOS) prints one line per buffer the system voice delivers. `EXULT_TTS_DUMP=<folder>` keeps each rendered line as a WAV file there. The Windows backend and the speech-dispatcher backend are only compiled in CI. They need a person on that system: turn read-aloud on, talk to an NPC, and check three things: the voice speaks, it stops when the page is advanced, and it follows the speech volume (Windows) or the system volume (Linux).

## Files

`audio/Speech.{h,cc}` (text clean-up, spoken forms, voice choice, cast file, SSML, queue, WAV reading and writing, backend interface; no engine includes), `audio/Tts.{h,cc}` (the one call the engine makes, config, mixer), `audio/Bark_filter.{h,cc}` (which barks are spoken; no engine includes), `audio/Bark_filter_test.cc`, `audio/speech_mac.mm`, `audio/speech_win.cc`, `audio/speech_speechd.cc`, `audio/speech_cmd.cc`, `audio/speech_fake.cc`, `audio/Speech_test.cc` (unit tests, `make check`), hooks in `gumps/Mui_dialogue.cc`, `usecode/ucinternal.cc` and `objs/objs.cc` (barks), the rows in `gumps/Mui_options_model.cc`.

## Known limits

- The Classic conversation style (the original face-and-text view) is not read yet; the hook is the same `Tts::say` call in `Conversation::show_npc_message`.
- Books, scrolls and signs wait for readable-books (page callback) and `Sign_gump`.
- No separate keys yet to stop or repeat a line (`TTS_STOP`, `TTS_REPEAT` are reserved in the registry).
- The music is not lowered while a line is spoken.
- The "auto advance" option of the conversation panel counts reading time from the text length, not from the speech.
- The engine's data knows women only, and not all of them: unmarked women are read in a man's voice until the cast file says `sex=f`. Shapes of the monster class that are really people (Batlin, Lord British in the dream world) are creatures by default and need a cast entry.
- The phonemes in the seed pronunciation list are guesses to be corrected by ear.
- Inside one page of the themed view, a line break of the usecode text is already a space (the panel flattens it before paging), so only breaks between pages and ellipses become pauses there.
- Barks in a language other than the game's are read with the game language's voice. In Classic, conversations are not read yet, but barks are, if the player turns Speak barks on.
