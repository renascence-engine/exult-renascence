## voice-pack block (15 Dec 2026, Text stream, edition T)
Branch `feature/clip-pack`, cut from `feature/tts-voices` 2059bc378. Card: `.agents/tasks/pm/cards/clip-pack.md`. Doc: `docs/voice_pack.md`. This file holds the block until `docs/sir/registry.md` (which lives on `sir-integration`) is merged in; integration appends it there as the next section and adds the machine-readable row below.
| Kind | Allocation | Notes |
|---|---|---|
| exultmsg ids | 0x13A0-0x13AF | 0x13A0 "Voice clips", 0x13A1 its help, 0x13A2 "Voice clips for barks", 0x13A3 its help. 0x13A4-0x13AF free. |
| Config keys | `config/audio/voice/{enabled,path,barks}` | `enabled` no, `path` empty, `barks` yes. Each in `data/mui_config_keys.txt`. Not under `config/audio/tts/`, so Read aloud can be off while a pack plays. |
| Patch-folder data files | `<PATCH>/voice/<game>/index.tsv` and `clips/` | A pack, never bundled and never committed. Read only while `enabled` is yes. |
| Environment | `EXULT_VOICE_LOG` (1) | Diagnostics, one line per event. |
| Test usecode functions | 0x2100-0x2109 | `tests/sir/clip_pack.uc`. |
| Key actions, usecode intrinsics, save files, `flx.in` entries | none | |
Machine-readable row for the table at the end of the registry:
```sir-registry
voice-pack | feature/clip-pack | 0x13A0-0x13AF | tts
```
