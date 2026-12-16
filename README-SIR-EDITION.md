# Renascence (an enhanced fork of Exult)

A fork of [Exult](https://github.com/exult/exult), the Ultima VII engine, with a modern interface and other improvements. It plays Ultima VII: The Black Gate (with Forge of Virtue) and Ultima VII Part Two: Serpent Isle (with The Silver Seed) like stock Exult, and the [Serpent Isle Restored](https://github.com/si-restoration) mod.

This is stock Exult plus the changes below. Each one is optional and off until you switch it on, and several are also offered to the Exult project as pull requests. It is not an official Exult release. Source: [renascence-engine/exult-renascence](https://github.com/renascence-engine/exult-renascence).

## What it adds

- **Three window styles**, Classic (exactly as before), Enhanced and Modern, for menus, Options, Save and Load, the Journey Log, the cheat window and conversations. Options has a search box and eight regrouped sections.
- **A readable conversation window**, **readable books and scrolls**, runtime fonts, and **read aloud** (conversations and spoken barks).
- **Quest journal** with main and side quests, hints that wait until you ask, a Bestiary, a Library and a journey record.
- **World map** with fog of war, points of interest, quest markers and pins.
- **Party inventory tree**, containers as lists, modern paperdolls with ring slots, a customisable shortcut bar with quick slots, rich tooltips, and windows that stay open while the world runs.
- **Shaded light**: light and shadow from torches, lamps, spells, the sun, clouds, fog, rain, snow and lightning; softer street lamps, sun tint, seasons, colour looks, moons (Black Gate) and cheaper cloud shadows.
- **Sound**: volume by type, a sound map, sound with direction and distance, music crossfades.
- **Controller support** in every window, GPU scalers, smooth walking, scrolling and camera zoom, party formations, enemy health bars, sleep with time passing.
- **For modders**: the NPC creator and NPC records for old saves, a shop kit, mod palettes, a key bindings editor.
- **Troubleshooting** (needs cheats on): find a lost item, browse NPCs and flags, a resurrect cheat, and check a game for stuck quest states.

## Getting started

You need your own copy of the games (the GOG "Ultima 7 Complete" works). No game files are included.

### Windows (64-bit)

1. Download `ExultSIR-Windows-x64.zip` from the [releases page](https://github.com/renascence-engine/exult-renascence/releases) and unzip it somewhere you can write to, such as Documents (not Program Files).
2. Copy your Black Gate files into the `blackgate` folder inside it, and your Serpent Isle files into `serpentisle`.
3. Run `Exult.exe`.

This build is portable: its settings (`exult.cfg`) and saves stay in its own folder, so a stock Exult on the same PC is not affected. Windows SmartScreen may warn that the app is unrecognised: choose "More info", then "Run anyway".

### macOS (Apple Silicon)

1. Download `ExultSIR-macOS-AppleSilicon.zip` from the [releases page](https://github.com/renascence-engine/exult-renascence/releases), unzip it, and drag **Exult SIR Edition** to Applications.
2. Copy your games to the shared Exult folder (note: the top-level `/Library`, not the one in your home folder):
   - Black Gate: `/Library/Application Support/Exult/blackgate`
   - Serpent Isle: `/Library/Application Support/Exult/serpentisle`
3. Open the app. The first time, macOS says it cannot check the app for malicious software (it is not notarised by Apple). Open **System Settings → Privacy & Security**, scroll down and click **Open Anyway**, then confirm.

The app shares its settings (`~/Library/Preferences/exult.cfg`) and saves with any stock Exult on the same Mac. Stock Exult ignores the edition's extra settings. Intel Macs are not built yet.

### Linux, Steam Deck, iPad

Not built yet. The Serpent Isle Restored mod works on stock Exult 1.12.1.

### Sound and music

- **Sound effects** work out of the box: the download includes Exult's MIDI sound effects (`midisfx.flx`).
- **Better sound effects and the digital soundtrack** (recordings of the original music) come from Exult's audio packs on the [Exult download page](https://exult.sourceforge.io/download.html). Put the `.flx` sound files and the `music` folder in the `data` folder beside `Exult.exe` (Windows) or in `/Library/Application Support/Exult/data` (Mac), then turn on Sound effects and Digital music in Audio options.
- For MIDI music, MT-32 emulation is the most faithful (Ultima VII was written for the Roland MT-32) but needs MT-32 ROM files you supply yourself; FluidSynth with a good General MIDI soundfont is the next best.

### In the game

- Press **Esc** for the game menu. The line **Menu style: Classic** cycles to Enhanced and Modern; conversations follow the menu style.
- The new features are in **Options** (Enhanced or Modern style), in eight sections. Each is off until you switch it on.

### Mods

Mods go in a `mods` folder inside the game's folder, for example `serpentisle/mods` (Windows, beside Exult.exe) or `/Library/Application Support/Exult/serpentisle/mods` (macOS).

## Source and licence

GPL version 2 or later, like Exult. Each release names the commit it was built from. Exult is by the Exult team; see AUTHORS.
