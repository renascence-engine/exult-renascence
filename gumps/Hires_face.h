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
#ifndef HIRES_FACE_H
#define HIRES_FACE_H
class ShapeID;

/*
 *  Hi-res conversation faces (docs/hires_conversation_portraits.md). With
 *  config/video/hires_overlays/conversation_faces set, the conversation's
 *  face (the classic 320x200 layer, and the Enhanced and Modern portrait
 *  card) is drawn into its own layer at the screen's resolution, from a
 *  hi-res face in the patch folder's hires_overlays.flx, else from the
 *  game's face scaled with Scale2x/3x. Off (the default), nothing here
 *  creates a layer or reads a file and the stock drawing runs.
 */
namespace Hires_face {
	// Is the option on? A cached bool; no config lookup per call.
	bool wanted();
	// Show face `id` in slot (0..3) so that its bounding box fills the display rectangle (x, y, w, h), in
	// front of layer order z. True: a native layer shows it and the caller must not paint the face itself.
	// False: the option is off, or nothing could be drawn; the caller paints as usual.
	bool show(int slot, const ShapeID& id, int x, int y, int w, int h, int z);
	void hide(int slot);
	void hide_all();
	// Destroy every layer (the conversation ended or the game changed).
	void release_all();
	// Read the option again (the Options row); hides the faces when it went off.
	void refresh_config();

	// Test hook: what the last calls did.
	struct Report {
		int  shows     = 0;    // show() calls that made or kept a native face
		int  from_set  = 0;    // ... from the hi-res set
		int  from_game = 0;    // ... from the game's art, scaled
		int  declined  = 0;    // show() calls that returned false with the option on
		int  built     = 0;    // images composed (the rest were kept)
		int  scale     = 0;    // scale of the last built image
		int  x         = 0;    // display rectangle of the last built image
		int  y         = 0;
		int  w         = 0;
		int  h         = 0;
		bool last_set  = false;
	};

	const Report& report();
	void          clear_report();
	// Test hook: native face layers visible now; the placement of slot's layer (false when none).
	int  visible_layers();
	bool slot_rect(int slot, int& x, int& y, int& w, int& h);    // Where its layer is placed and its size
	bool slot_visible(int slot);
}    // namespace Hires_face
#endif
