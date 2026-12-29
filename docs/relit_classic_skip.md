# Relit: skipping the classic blit
While Relit draws the lit picture, `Image_window::show()` does not run the classic display pipeline. Before this change it converted the 8-bit picture into the 32-bit `screen_texture` (`SDL_LockTextureToSurface`, scale, blit), uploaded it (`SDL_UnlockTexture`) and copied it into `screen_texture_a`, every frame, although the lit renderer reads none of it. That cost 3.7 ms of CPU at 1080p and 6.4 ms at 1440p.
## How it works
- `show()` clips, then calls `prepare_lit()` first and keeps the result for the `UpdateRect()` that follows.
- If the lit frame is ready and the last lit draw worked (`Classic_stale::skip_classic`), `show()` marks the classic picture stale and calls `UpdateRect()` with `already_updated` set. The classic blit, the unlock and the texture copy are all skipped.
- When the classic path is needed again (lighting off, Relit failed to prepare, or the last lit draw did not draw), `show()` widens the damage rectangle to the whole buffer so `screen_texture_a` is brought up to date, then runs as before.
- If a lit draw fails, `UpdateRect()` shows the old classic picture for that one frame and the next frame runs the classic path.
- With lighting off, `prepare_lit()` is false on every frame, so the classic path runs exactly as in stock Exult.
- The GPU scaler path (`show_scaled_gpu`) is only reached on classic frames.
`imagewin/classic_stale.h` holds the decision logic as plain data, so `classic_stale_test` can check it without SDL.
## Credit
The idea is Britannia Relit's: v0.3.0 `update_frame()`, `update_classic()` and `classic_stale` (commit f664085, GPL-2.0-or-later, https://github.com/britannia-relit/britannia-relit). Our version is smaller: no function split.
## Timings
PC, 30 Dec 2026, presented-frame interval (rule 9b), 2 runs per cell, mean ms, batch 30 against this fix: cave 1080p 13.62 to 10.54, cave 1440p 24.55 to 17.16, day-street 1440p 32.63 to 26.42, night-still 1080p 17.71 to 16.98, night-walk 1080p 18.35 to 17.60, fight-night 1080p 17.56 to 16.85. No frame over 500 ms; peak working set 665 MB against 705 MB. Full table: the T-10 task folder (bench.md).
## Known limits
A screenshot taken in the same frame as a failed lit draw can show the old classic picture. Tracked problem unrelated to this change: the top-level `Makefile.am` resets `check_PROGRAMS` and `TESTS` several times, so tests listed before line 513 do not run under `make check`; `classic_stale_test` is appended after the last reset.
