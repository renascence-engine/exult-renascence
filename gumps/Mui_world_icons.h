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
#ifndef MUI_WORLD_ICONS_H
#define MUI_WORLD_ICONS_H
#include "Mui_theme.h"
#include "tiles.h"

#include <cstdint>
class Mui_painter;
/*
 *  The world map's icon set (docs/world_map.md): one glyph per kind of thing
 *  on the map, drawn two-tone with an outline so it reads on any ground. The
 *  glyphs are built in; if the patch gumps.vga has shape 256
 *  ("gumps/worldmap_icons", docs/sir/registry.md section 18), its frame N
 *  replaces icon N.
 */
enum class Map_icon {
	town         = 0,
	dungeon      = 1,
	shrine       = 2,
	poi          = 3,
	quest_giver  = 4,
	quest_target = 5,
	quest_step   = 6,    // Also a quest area.
	pin          = 7,
	avatar       = 8,
	place        = 9,     // A named place with no kind.
	gate         = 10,    // A Serpent Gate.
	dock         = 11,
	count        = 12
};
constexpr int map_icon_shape = 256;
constexpr int map_icon_min   = 12;    // Smallest drawn size in screen pixels.
// Pixel size of an icon for the painter's scale (never below map_icon_min).
int map_icon_size(const Mui_painter& p);
/*
 *  Draw 'icon' centred at (cx, cy), 'size' pixels square. 'main' is the glyph's colour, 'edge' its outline and
 *  'light' the inner detail. Pins stand with their point at (cx, cy) instead of being centred.
 */
void draw_map_icon(Mui_painter& p, Map_icon icon, int cx, int cy, int size, Mui_colour main, Mui_colour edge, Mui_colour light);
/*
 *  The marker of the detailed map (Modern): a disc in the colour of the kind of place (map_marker_rgb) with the
 *  kind's glyph in it, centred at (cx, cy), 'size' pixels (the disc is a quarter larger). Only the kinds of
 *  places have one (map_marker_icon); quest markers and pins keep their glyphs.
 */
void     draw_map_marker(Mui_painter& p, Map_icon icon, int cx, int cy, int size);
uint32_t map_marker_rgb(Map_icon icon);    // 0x00RRGGBB.
bool     map_marker_icon(Map_icon icon);
// The Avatar's arrow pointing in 'dir' (0 = north, then clockwise in steps of 45 degrees; 0-7).
void draw_map_avatar(Mui_painter& p, int cx, int cy, int size, int dir);
// True if the patch gumps.vga replaces this glyph (self-test).
bool map_icon_patched(Map_icon icon);
#endif
