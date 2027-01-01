/*
Copyright (C) 2026 The Exult Team
This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.
This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.
You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/
#ifndef HIRES_BODY_H
#define HIRES_BODY_H

/*
 *  Full-body portraits (docs/full_body_portraits.md). With
 *  config/video/hires_overlays/full_body_conversation set, a speaker's portrait card in the themed
 *  conversation (Enhanced and Modern) shows the character's full body, from the patch folder's
 *  hires_bodies.flx, in its own native layer at the screen's resolution, instead of the face. Off (the
 *  default), or with no file or no body for the character, nothing here creates a layer, reads a file or
 *  allocates, and the face is drawn as before.
 */
namespace Hires_body {
	// Is a full-body row on? A cached bool; no config lookup per call.
	bool wanted();
	// Is the conversation row on?
	bool conversation_wanted();
	// Is there a body for the face (shape, frame)? Reads hires_bodies.flx on the first call with a row on.
	bool available(int shape, int frame);
	// The largest box (display pixels) a body gets for a display of (dw x dh) pixels whose text panel inside
	// is `panel_w` wide: 40% of the height, 2:3, at most half the panel's width. Zero when it does not fit.
	void card_size(int dh, int panel_w, int& w, int& h);
	// Show the body of face (shape, frame) in slot (0..1), fitted inside the display rectangle (x, y, w, h),
	// in front of layer order z. True: a native layer shows it and the caller must not draw the face.
	bool show(int slot, int shape, int frame, int x, int y, int w, int h, int z);
	void hide(int slot);
	void hide_all();
	// Destroy every layer (the conversation ended or the game changed).
	void release_all();
	// Read the options again (the Options rows); hides the bodies when they went off.
	void refresh_config();

	// Test hook: what the last calls did.
	struct Report {
		int shows    = 0;    // show() calls that made or kept a native body
		int declined = 0;    // show() calls that returned false with the option on
		int built    = 0;    // images composed (the rest were kept)
		int scale    = 0;    // art scale of the last built image
		int x        = 0;    // display rectangle of the last built image
		int y        = 0;
		int w        = 0;
		int h        = 0;
		int loads    = 0;    // times the file was read
	};

	const Report& report();
	void          clear_report();
	int           visible_layers();
	bool          slot_rect(int slot, int& x, int& y, int& w, int& h);
	bool          slot_visible(int slot);
}    // namespace Hires_body
#endif
