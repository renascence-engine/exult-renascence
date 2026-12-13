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
#ifndef HIRES_SINK_H
#define HIRES_SINK_H
#include <cstdint>
class ShapeID;

/*
 *  Where the HUD gumps' paint code sends its drawing while a native-resolution
 *  overlay pass is running (see Hires_overlay.h). Outside such a pass the
 *  pointer is null and every caller takes its stock game-resolution path, so
 *  the only cost in stock code is one pointer test. All coordinates are game
 *  pixels in the pass's 0-based layer space, as the stock paint code uses.
 */
class Hires_sink {
public:
	virtual ~Hires_sink() = default;
	// Draw a shape with its origin at (x, y). False: not handled, paint it as usual.
	virtual bool shape(const ShapeID& id, int x, int y, bool translucent) = 0;
	// An outline around a shape, in the colour of game palette index idx. False: not handled.
	virtual bool outline(const ShapeID& id, int x, int y, unsigned char idx) = 0;
	// A game-resolution palette index rectangle; the colour is the one set by set_index_colour
	// or else the game palette's. Index 255 clears.
	virtual void fill_index(unsigned char idx, int x, int y, int w, int h) = 0;
	// Give a palette index its own ARGB colour for this pass (the bar's backing, line and plate).
	virtual void set_index_colour(unsigned char idx, uint32_t argb) = 0;
	// A health, mana or food bar: value of max, painted at native resolution, in the colour of palette index idx.
	virtual void stat_bar(unsigned char idx, int value, int max, int x, int y, int w, int h) = 0;
	// Limit later drawing to a game-pixel rectangle, and lift the limit.
	virtual void set_clip(int x, int y, int w, int h) = 0;
	virtual void clear_clip()                         = 0;
	// Text with its top-left at (x, y), h game pixels tall.
	virtual void text(const char* s, int x, int y, int h) = 0;

	// The pass in progress, or null.
	static Hires_sink* current() {
		return active;
	}

	static void set_current(Hires_sink* s) {
		active = s;
	}

private:
	static inline Hires_sink* active = nullptr;
};
#endif
