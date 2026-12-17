#!/usr/bin/env python3
"""Builds the tiny test pack of the voice clip scenario from generated sine tones. Not speech.

    make_tone_pack.py PACK_DIR TONE_PACK_BINARY [--bad-header]

The texts are the scenario's own lines (tests/sir/clip_pack.uc), written here for the hashes; the index holds
only hashes (contract section 3). Hash: FNV-1a 64 over the normalised text (contract section 1). The folder is
made by the run and removed by the run, by its exact path. Nothing it writes is committed.
"""
import subprocess
import sys
from pathlib import Path

HEADER = "# sir-voice-pack 1 game=si lang=en hash=fnv1a64 norm=1 audio=ogg-mono-22050"
BAD_HEADER = "# sir-voice-pack 1 game=si lang=en hash=fnv1a32 norm=1 audio=ogg-mono-22050"

# (text, speaker, kind, tone Hz, write the file?)
CLIPS = [
    ("Clip page for the speaker.", "n2", "page", 330, True),
    ("Clip page by face.", "f2", "page", 392, True),
    ("Clip page for anyone.", "-", "page", 440, True),
    ("Clip row with a missing file.", "n2", "page", 494, False),
    ("Hail, friend. Mind the road ahead.", "n63", "bark", 523, True),
    ("Marsten has a bark clip.", "-", "bark", 587, True),
    ("Far away bark clip.", "n67", "bark", 659, True),
]


def fnv1a64(text: str) -> str:
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x100000001B3) % (1 << 64)
    return f"{h:016x}"


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    bad = "--bad-header" in sys.argv
    pack, tone = Path(args[0]), args[1]
    rows = []
    for text, speaker, kind, hz, write in CLIPS:
        h = fnv1a64(text)
        name = f"clips/{h[:2]}/{h}.{'any' if speaker == '-' else speaker}.ogg"
        if write:
            (pack / name).parent.mkdir(parents=True, exist_ok=True)
            subprocess.run([tone, str(pack / name), str(hz), "1200"], check=True)
        rows.append((h, speaker, kind, "1200", "tone", name))
    rows.sort(key=lambda r: (r[0], r[1]))
    pack.mkdir(parents=True, exist_ok=True)
    with open(pack / "index.tsv", "w", encoding="utf-8", newline="\n") as f:
        f.write((BAD_HEADER if bad else HEADER) + "\n")
        f.write("hash\tspeaker\tkind\tms\tcast\tfile\n")
        for r in rows:
            f.write("\t".join(r) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
