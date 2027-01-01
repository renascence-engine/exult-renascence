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
#ifndef HIRES_FACE_PASS_H
#define HIRES_FACE_PASS_H
#include "Hires_assets.h"

#include <cstdint>
#include <vector>

/*
 *  The pure part of the hi-res conversation faces (docs/hires_conversation_portraits.md): no SDL, no game
 *  state. Given a face's game frame size, the display box it goes in, an optional hi-res set and the face's
 *  own 8-bit pixels, build the image to show: from the set at the nearest scale, else the game pixels run
 *  through Scale2x/3x, resampled to fit the box with the proportions kept.
 */
namespace Hires {
	// The largest box side accepted, display pixels.
	constexpr int max_face_box = 4096;
	// Fit a (sw x sh) picture inside a (bw x bh) box, centred, keeping its proportions. The result may be
	// smaller than the box in one direction. False for a non-positive or over-large size.
	bool fit_box(int sw, int sh, int bw, int bh, int& x, int& y, int& w, int& h);
	// A sprite resampled (nearest) to exactly w x h; empty for a bad size. The origin is not kept.
	Sprite resize_nearest(const Sprite& s, int w, int h);

	// A face's own pixels from the game files, as palette indices (255 transparent) with that palette.
	struct Game_face {
		Sprite   px;
		uint32_t pal[256] = {};
	};

	struct Face_image {
		int                  x = 0;    // Offset inside the box
		int                  y = 0;
		int                  w = 0;
		int                  h = 0;
		std::vector<uint8_t> px;    // w*h indices; 255 transparent
		uint32_t             pal[256] = {};
		bool                 from_set = false;    // The set's art (else the game's, scaled)
		int                  scale    = 0;        // The set's scale, or the Scale2x/3x factor (1: none)
	};

	// Build the image for face (shape, frame), whose game frame is fw x fh pixels, to fill a box of bw x bh
	// display pixels. `set` may be null; `game` may be null (then only the set can serve). False when
	// neither can: the caller keeps the stock drawing.
	bool compose_face(
			const Assets* set, int shape, int frame, int fw, int fh, const Game_face* game, int bw, int bh, Face_image& out);
	// A full-body figure (docs/full_body_portraits.md) is packed on a canvas of body_w x body_h game pixels
	// (52 x 78, 2:3); a record at scale k is 52k x 78k art pixels.
	constexpr int body_w = 52;
	constexpr int body_h = 78;
	// Build the full body of face (shape, frame) from the `bodies` rows of `set` to fit a box of bw x bh
	// display pixels: the scale nearest to the display ratio (on a tie the larger), fitted inside the box with
	// its proportions kept. False when `set` is null or empty, has no such body, or the record is damaged.
	bool compose_body(const Assets* set, int shape, int frame, int bw, int bh, Face_image& out);
	// Is there a body for (shape, frame) at any scale?
	bool has_body(const Assets* set, int shape, int frame);
}    // namespace Hires
#endif
