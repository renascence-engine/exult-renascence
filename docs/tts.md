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
| `speak_choices` | `on_show`, `never` | `on_show` | Read the answers when they are shown. |
| `speaker_names` | `auto`, `yes`, `no` | `auto` | Name the speaker on the first line after the speaker changes. `auto`: only when voices are not per character (a voice of its own tells who speaks). |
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
- **Creatures** (monster-class shapes) are not read unless `creatures` is on or the cast file names them. **The Avatar's own words are never read.**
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

## Pacing
- Text is joined into whole sentences and paragraphs: word-wrap line breaks become spaces, so a voice does not stop at the end of each screen line.
- Where the voice engine reads SSML (`AVSpeechUtterance` `ssmlRepresentation`, macOS 13 and later), the line is sent as SSML with breaks: short at commas, longer at full stops, ellipses and dashes, longest at paragraph breaks, scaled with the pace. Pitch and rate go in a `<prosody>` element (macOS ignores the utterance's own once it is made from SSML). If the system rejects the markup the line is read as plain text.
- Without SSML the pauses come from sentence stops and a silence of 350 ms in front of a line from a new speaker.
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

- Each page of an NPC's text, once, when it is shown. The speaker's name goes in front of the first page after the speaker changes ("Iolo. Well met, friend."), not before every page.
- The answers, when the answer list is shown (`speak_choices`).
- Never: menus, help lines, the history, the Avatar's chosen answer.

The text is cleaned first (`Speech_text::clean`):

- The click marker `*` and carriage returns are dropped. `^x` is a capital. `@` is a quote. Runs of white space collapse.
- A line break or `~` page break after unfinished text, and an ellipsis (`...` or `…`), become a sentence pause (a full stop), so the voice breathes where the writer did. Old forms (thee, thou, 'tis) are left alone.
- Control characters are dropped. Bytes of the game fonts are mapped to UTF-8 with the font map.
- Serpentine runes, and anything set in a rune font, are dropped, so unread script is never spoken.
- The placeholder `<Avatar>` is replaced with the Avatar's name.
- A page with nothing speakable is silent and stops the line before it.

## Spoken forms of names

Voices often get names wrong. A mod (or a player) can put `tts_pronounce.txt` in the patch folder (`<PATCH>`), with one word and its spoken form per line:

```
# Spoken forms for read-aloud. Whole words, any case.
Iolo = Eye-oh-low
Shamino = Sha-mee-no
Dupre = Doo-pray
```

Each entry is one word; `Iolo's` becomes `Eye-oh-low's`. The speaker's name is replaced too. Missing file: no change. The file is read when a conversation starts.
An entry can carry IPA phonemes for SSML engines, with the respelling as the fallback for the others: `Iolo = ipa:/aɪˈoʊloʊ/ | Eye-oh-low`. Old forms with apostrophes ('tis, o'er) are entries too. The Exult markup (`*`, `~`, `^x`, `@`) is stripped before speaking.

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

Diagnostics, for tests and bug reports only: `EXULT_TTS_LOG=1` prints one line per event (`configure`, `voice auto`, `pronounce`, `say`, `start`, `stop`, `drop`). `EXULT_TTS_DUMP=<folder>` keeps each rendered line as a WAV file there. The Windows backend and the speech-dispatcher backend are only compiled in CI. They need a person on that system: turn read-aloud on, talk to an NPC, and check three things: the voice speaks, it stops when the page is advanced, and it follows the speech volume (Windows) or the system volume (Linux).

## Files

`audio/Speech.{h,cc}` (text clean-up, spoken forms, voice choice, cast file, SSML, queue, WAV reading and writing, backend interface; no engine includes), `audio/Tts.{h,cc}` (the one call the engine makes, config, mixer), `audio/speech_mac.mm`, `audio/speech_win.cc`, `audio/speech_speechd.cc`, `audio/speech_cmd.cc`, `audio/speech_fake.cc`, `audio/Speech_test.cc` (unit tests, `make check`), hooks in `gumps/Mui_dialogue.cc`, the rows in `gumps/Mui_options_model.cc`.

## Known limits

- The Classic conversation style (the original face-and-text view) is not read yet; the hook is the same `Tts::say` call in `Conversation::show_npc_message`.
- Books, scrolls and signs wait for readable-books (page callback) and `Sign_gump`.
- No separate keys yet to stop or repeat a line (`TTS_STOP`, `TTS_REPEAT` are reserved in the registry).
- The music is not lowered while a line is spoken.
- The "auto advance" option of the conversation panel counts reading time from the text length, not from the speech.
- The engine's data knows women only, and not all of them: unmarked women are read in a man's voice until the cast file says `sex=f`. Shapes of the monster class that are really people (Batlin, Lord British in the dream world) are creatures by default and need a cast entry.
- The phonemes in the seed pronunciation list are guesses to be corrected by ear.
- Inside one page of the themed view, a line break of the usecode text is already a space (the panel flattens it before paging), so only breaks between pages and ellipses become pauses there.
