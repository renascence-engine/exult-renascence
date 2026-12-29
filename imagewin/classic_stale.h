/*
 *  classic_stale.h - When Image_window must run the classic 8-to-32-bit blit.
 *
 *  Copyright (C) 2026  The Exult Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 *
 *  The idea (run the classic blit only when the lit picture is not drawn, and
 *  refresh the whole window when it is needed again) is from Britannia Relit
 *  v0.3.0 (update_frame / update_classic / classic_stale), GPL-2.0-or-later.
 */
#ifndef INCL_CLASSIC_STALE
#define INCL_CLASSIC_STALE 1

/*
 *  Tracks whether screen_texture_a (the classic picture) is out of date because
 *  lit frames were drawn without refreshing it.  With lighting off, lit_ready is
 *  never true, so the classic path runs every frame, as in stock Exult.
 */
struct Classic_stale {
	bool stale      = false;    // screen_texture_a is behind the game: next classic frame must redraw it all.
	bool lit_failed = false;    // The last lit frame that skipped the classic blit did not draw.

	// Skip the classic blit this frame?  lit_ready: the lighting passes were prepared.
	bool skip_classic(bool lit_ready) const {
		return lit_ready && !lit_failed;
	}

	// A frame went ahead without the classic blit.
	void classic_skipped() {
		stale = true;
	}

	// The classic blit ran for the whole window (or the area it was told to).
	void classic_done() {
		stale = false;
	}

	// Whether the lit picture was drawn, after a frame (skipped or not).
	void lit_result(bool skipped, bool drawn) {
		lit_failed = skipped && !drawn;
	}
};
#endif
