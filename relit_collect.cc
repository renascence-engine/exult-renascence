/*
 *  relit_collect.cc - The lights and what else the Relit lighting needs from the map, once a frame
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from f2fdb21 gamerend.cc, GPL-2.0-or-later)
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
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "relit_collect.h"

#include "actors.h"
#include "barge.h"
#include "chunks.h"
#include "effects.h"
#include "game.h"
#include "gamemap.h"
#include "gamerend.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "monstinf.h"
#include "objiter.h"
#include "ready.h"
#include "relit/hdlights.h"
#include "relit/lightrender.h"
#include "relit_climate.h"
#include "relit_data.h"
#include "relit_shim.h"
#include "relit_solids.h"
#include "relit_stamp.h"
#include "relit_terrain.h"
#include "shapeid.h"
#include "vgafile.h"
#include "weaponinf.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#ifdef RELIT_CAPTURE_SHIM
#	define SDL_GetTicks Relit_shim::ticks    // (Test build: the lighting reads a held clock.)
#endif

/*
 *  A light's reach and strength from its brightness on the game's scale: a
 *  torch (5) reaches about 13 tiles, a candle (1) 5.
 */

static Point_light Light_for(const Hd_light& kind, int brightness) {
	// Bigger fires are brighter and reach further: a torch (5) about 14
	// tiles, a campfire (7) about 19.
	const float intensity = 1.0f + 0.4f * brightness;
	Point_light l{};
	l.radius  = 24.0f + 18.0f * brightness + 1.5f * brightness * brightness;
	l.r       = kind.r * intensity;
	l.g       = kind.g * intensity;
	l.b       = kind.b * intensity;
	l.flicker = kind.flicker;
	return l;
}

/*
 *  The light an effect sprite's frame gives off, worked out from its bright
 *  pixels: how many there are and their average colour.  Cached.
 */

namespace {
	struct Sprite_glow {
		int   pixels = 0;             // Bright pixels.
		float r = 0, g = 0, b = 0;    // Their average colour, linear, max 1.
	};
}    // namespace

static const Sprite_glow& Glow_of(const ShapeID& sprite) {
	static std::map<std::pair<int, int>, Sprite_glow> cache;
	const auto                                        key = std::make_pair(sprite.get_shapenum(), sprite.get_framenum());
	auto                                              it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	Sprite_glow          glow;
	Shape_frame*         frame = sprite.get_shape();
	const unsigned char* pal   = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (frame && pal && frame->get_width() > 0 && frame->get_height() > 0) {
		Image_buffer8 ib(frame->get_width(), frame->get_height());
		ib.fill8(255);
		frame->paint(&ib, frame->get_xleft(), frame->get_yabove());
		float sum[3] = {0, 0, 0};
		for (int y = 0; y < frame->get_height(); y++) {
			for (int x = 0; x < frame->get_width(); x++) {
				const int c = ib.get_pixel8(x, y);
				if (c == 255) {
					continue;
				}
				const unsigned char* rgb    = pal + ptrdiff_t(3) * c;
				const int            bright = std::max({rgb[0], rgb[1], rgb[2]});
				const int            chroma = bright - std::min({rgb[0], rgb[1], rgb[2]});
				if (bright > 140 && (chroma > 30 || bright > 215)) {
					glow.pixels++;
					for (int i = 0; i < 3; i++) {
						sum[i] += std::pow(rgb[i] / 255.0f, 2.2f);
					}
				}
			}
		}
		const float top = std::max({sum[0], sum[1], sum[2]});
		if (top > 0) {
			glow.r = sum[0] / top;
			glow.g = sum[1] / top;
			glow.b = sum[2] / top;
		}
	}
	return cache.emplace(key, glow).first->second;
}

/*
 *  The colours of a window's glass, in three parts along its length (linear
 *  RGB, average of its coloured pixels; white-ish for clear glass).  Cached.
 */

namespace {
	struct Glass_colours {
		float rgb[3][3];
		float panes[3][3];    // Transmitted colour of each pane in direct sun.
		bool  along_y;        // Long axis on screen: true = up/down.
	};
}    // namespace

static const Glass_colours& Glass_of(const Game_object* win) {
	static std::map<std::pair<int, int>, Glass_colours> cache;
	const auto                                          key = std::make_pair(win->get_shapenum(), win->get_framenum());
	auto                                                it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	Glass_colours        g{};
	Shape_frame*         frame = win->get_shape();
	const unsigned char* pal   = Game_window::get_instance()->get_win()->get_albedo_palette();
	float                sum[3][4]{};
	// Translucent indices are colour transforms. Sample each on black:
	// reading the raw palette here turns cobalt and ruby into gold.
	auto*     shapes = Shape_manager::get_instance();
	const int first  = win->is_translucent() ? 255 - int(shapes->get_xforms_cnt()) : 255;
	int       counts[3][256]{};
	if (frame && pal && frame->get_width() > 0 && frame->get_height() > 0) {
		const int w = frame->get_width();
		const int h = frame->get_height();
		g.along_y   = h > w;
		Image_buffer8 ib(w, h);
		ib.fill8(255);
		frame->paint(&ib, frame->get_xleft(), frame->get_yabove());
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				const int c = ib.get_pixel8(x, y);
				if (c == 255) {
					continue;
				}
				const int part = std::min(2, (g.along_y ? y * 3 / h : x * 3 / w));
				if (c >= first) {
					++counts[part][c];
				}
				const unsigned char* rgb    = pal + ptrdiff_t(3) * c;
				const int            bright = std::max({rgb[0], rgb[1], rgb[2]});
				const int            chroma = bright - std::min({rgb[0], rgb[1], rgb[2]});
				if (bright < 90 || chroma < 60) {
					continue;
				}
				for (int i = 0; i < 3; i++) {
					sum[part][i] += std::pow(rgb[i] / 255.0f, 2.2f);
				}
				sum[part][3] += 1;
			}
		}
	}
	for (int p = 0; p < 3; p++) {
		// Preserve the dominant hue of each band. A repeated colour
		// yields to another where the two occur nearly as often.
		int   best  = -1;
		float score = 0.0f;
		for (int c = first; c < 255; ++c) {
			if (!counts[p][c]) {
				continue;
			}
			const auto* rgb = pal + ptrdiff_t(3) * shapes->get_xform(c - first).colors[0];
			const auto  mm  = std::minmax_element(rgb, rgb + 3);
			if (*mm.second < 44 || *mm.first * 2 > *mm.second) {
				continue;    // Leading, wood or clear glass.
			}
			const float weight = counts[p][c] * (1.0f - float(*mm.first) / *mm.second);
			if (weight > score) {
				score = weight;
				best  = c;
			}
		}
		if (best >= 0) {
			const auto* rgb  = pal + ptrdiff_t(3) * shapes->get_xform(best - first).colors[0];
			const float peak = float(*std::max_element(rgb, rgb + 3));
			for (int i = 0; i < 3; ++i) {
				g.panes[p][i] = std::pow(rgb[i] / peak, 2.2f);
			}
			if (p < 2) {
				counts[p + 1][best] /= 2;
			}
		} else {
			std::fill_n(g.panes[p], 3, 1.0f);
		}
		const float n = sum[p][3];
		for (int i = 0; i < 3; i++) {
			// Clear glass (few coloured pixels): warm white sunlight.
			const float glass = n > 3 ? sum[p][i] / n : 0;
			const float top   = n > 3 ? std::max({sum[p][0], sum[p][1], sum[p][2]}) / n : 1;
			g.rgb[p][i]       = n > 3 ? glass / std::max(top, 0.01f) : (i == 0 ? 1.0f : i == 1 ? 0.95f : 0.85f);
		}
	}
	return cache.emplace(key, g).first->second;
}

static float smoothstep_f(float e0, float e1, float x) {
	const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
	return t * t * (3 - 2 * t);
}

/*
 *  What's solid on each tile of a chunk, for shadows cast from off the
 *  screen, as the lighting sees things on the screen: a bit per lift
 *  (0-15), from the 3D boxes of what stands there (not people, who move).
 *  Roofs are solid down to the ground (on the screen they're flat tops, and
 *  everything under a top is solid), unless they're hidden (the Avatar's
 *  inside); trees and bushes by their sprites.  Made again when a few
 *  seconds old, or when other roofs are hidden.
 */
std::map<int, Chunk_solids> chunk_solids;    // (Struct in relit_solids.h.)

/*
 *  Which 8x8 cells of a sprite (from its hot spot's cell) are mostly drawn:
 *  a canopy's shape, a tile at a time.  Kept for each shape and frame.
 */
struct Sprite_cells {
	int               x0 = 0, y0 = 0, w = 0, h = 0;    // Cells, rel. to the hot spot's.
	std::vector<bool> on;
};

static const Sprite_cells& Cells_of(Game_object* obj) {
	static std::map<int, Sprite_cells> cache;
	const int                          key = obj->get_shapenum() * 256 + obj->get_framenum();
	auto                               it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	Sprite_cells& c  = cache[key];
	Shape_frame*  sh = obj->get_shape();
	if (!sh) {
		return c;
	}
	auto floor8 = [](int v) {
		return v >= 0 ? v / 8 : -((-v + 7) / 8);
	};
	c.x0 = floor8(-sh->get_xleft());
	c.y0 = floor8(-sh->get_yabove());
	c.w  = floor8(sh->get_xright()) - c.x0 + 1;
	c.h  = floor8(sh->get_ybelow()) - c.y0 + 1;
	c.on.assign(size_t(c.w) * c.h, false);
	for (int j = 0; j < c.h; j++) {
		for (int i = 0; i < c.w; i++) {
			int count = 0;
			for (int sy = 1; sy < 8; sy += 2) {
				for (int sx = 1; sx < 8; sx += 2) {
					count += sh->has_point((c.x0 + i) * 8 + sx, (c.y0 + j) * 8 + sy) ? 1 : 0;
				}
			}
			c.on[size_t(j) * c.w + i] = count >= 6;    // (Of 16.)
		}
	}
	return c;
}

static const std::array<float, 4>& Autumn_of(Shape_frame* frame, int shape, int framenum);

const Chunk_solids& Solids_of(Game_map* map, int cx, int cy, uint64 now, int skip_lift) {
	const int key = cy * c_num_chunks + cx;
	auto      it  = chunk_solids.find(key);
	if (it != chunk_solids.end() && now - it->second.made < 3000 && it->second.skip_lift == skip_lift) {
		return it->second;
	}
	Chunk_solids& sol = chunk_solids[key];
	sol.lifts.fill(0);
	sol.hard.fill(0);
	sol.woodland.fill({});
	sol.made               = now;
	sol.skip_lift          = skip_lift;
	Hd_object_table& table = Hd_object_table::get();
	// What's in this chunk, and in the ones round it (things reach west and
	// north from the tile they stand on, and trees' tops back south-east).
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			Map_chunk* chunk = map->get_chunk((cx + dx + c_num_chunks) % c_num_chunks, (cy + dy + c_num_chunks) % c_num_chunks);
			if (!chunk) {
				continue;
			}
			Object_iterator next(chunk->get_objects());
			Game_object*    obj;
			while ((obj = next.get_next()) != nullptr) {
				const int lift = obj->get_lift();
				if (obj->as_actor() || lift > 15 || lift >= skip_lift) {
					continue;
				}
				const Shape_info& info   = obj->get_info();
				const int         frame  = obj->get_framenum();
				const int         height = info.get_3d_height();
				if (height <= 0 || info.is_water() || obj->as_barge()) {
					continue;
				}
				const Gbuf::Material m = table.material(obj->get_shapenum(), frame);
				if (m == Gbuf::Water || m == Gbuf::Swamp || m == Gbuf::Void) {
					continue;
				}
				const int  top  = std::min(lift + height, 16);
				const auto bits = uint16(((1u << top) - 1) & ~((m == Gbuf::Roof ? 1u : (1u << lift)) - 1));
				// Its footprint, in this chunk's tiles.
				const int ex = dx * c_tiles_per_chunk + obj->get_tx();
				const int ey = dy * c_tiles_per_chunk + obj->get_ty();
				if (m == Gbuf::Forest || m == Gbuf::Organic || m == Gbuf::Stone) {
					// Trees and bushes reach well past their trunks: as on the
					// screen, where their sprite's drawn is solid up to their
					// top, a lift at a time (each lift seen further south-east).
					// Each part of it only up to where the line of sight
					// through it meets the front of its box (as its surface
					// is on the screen, Gbuf_stamp::stamp): over that is air.
					// (Solid at every lift, a tree's trunk and lower leaves
					// stood in for a mass of leaves high up on its east side,
					// right where the rays from the ground there pass on the
					// way to an evening sun: just off the screen it threw a
					// broad shadow that shrank to its own as it came into
					// view, a dark band sliding along the edge.)
					// Sample at tile centres, including the influence of trees in
					// neighbouring chunks. The trunk stands at the footprint, not
					// at the centre of its projected sprite.
					if (m == Gbuf::Forest && lift == 0 && height >= 3 && obj->get_shape()) {
						const float x      = ex + 1.0f - 0.5f * info.get_3d_xtiles(frame);
						const float y      = ey + 1.0f - 0.5f * info.get_3d_ytiles(frame);
						const float radius = std::clamp(obj->get_shape()->get_width() / 16.0f, 2.5f, 6.0f);
						const auto& leaf   = Autumn_of(obj->get_shape(), obj->get_shapenum(), frame);
						for (int j = std::max(0, int(y - radius)); j < c_tiles_per_chunk && j < y + radius; ++j) {
							for (int i = std::max(0, int(x - radius)); i < c_tiles_per_chunk && i < x + radius; ++i) {
								const float u     = i + 0.5f - x;
								const float v     = j + 0.5f - y;
								const float d2    = u * u + v * v;
								auto&       w     = sol.woodland[size_t(j) * c_tiles_per_chunk + i];
								const float shade = std::max(0.0f, 1.0f - d2 / (radius * radius));
								w[1]              = std::max(w[1], uint8(255 * shade));
								const float roots = std::max(0.0f, 1.0f - d2 / 6.25f);
								if (uint8(255 * roots) > w[0]) {
									w[0] = uint8(255 * roots);
									w[2] = uint8(w[0] * (leaf[3] > 0 ? leaf[0] : 0.38f));
									w[3] = uint8(w[0] * (leaf[3] > 0 ? leaf[1] : 0.19f));
								}
							}
						}
					}
					const Sprite_cells& cells = Cells_of(obj);
					const int           hx    = ex * 8 + 7 - 4 * lift;    // Hot spot (pixels in this chunk, at lift 0).
					const int           hy    = ey * 8 + 7 - 4 * lift;
					const int           za    = 4 * lift;
					const int           zb    = 4 * (lift + height);
					// (Mountain ranges and pieced things are lit level-topped,
					// their whole height: Object_stamp's snap_top.)
					const bool level       = table.is_joined(obj->get_shapenum()) || table.is_flat(obj->get_shapenum());
					const bool solid_shade = table.is_solid_shade(obj->get_shapenum(), frame);
					for (int z = lift; z < std::min(lift + height, 16); z++) {
						const int shift = 4 * z + 2;
						for (int j = 0; j < cells.h; j++) {
							for (int i = 0; i < cells.w; i++) {
								if (!cells.on[size_t(j) * cells.w + i]) {
									continue;
								}
								const int sx = hx + (cells.x0 + i) * 8 + 4;    // (On the screen, at lift 0.)
								const int sy = hy + (cells.y0 + j) * 8 + 4;
								const int front
										= level ? zb : std::clamp(std::min({zb, (ex + 1) * 8 - sx, (ey + 1) * 8 - sy}), za, zb);
								if (shift > front) {
									continue;
								}
								const int px = hx + (cells.x0 + i) * 8 + 4 + shift;
								const int py = hy + (cells.y0 + j) * 8 + 4 + shift;
								if (px < 0 || py < 0 || px >= 8 * c_tiles_per_chunk || py >= 8 * c_tiles_per_chunk) {
									continue;
								}
								sol.lifts[size_t(py / 8) * c_tiles_per_chunk + px / 8] |= uint16(1u << z);
								if (m == Gbuf::Stone || solid_shade) {    // (Rock, palms: solid, as on the screen.)
									sol.hard[size_t(py / 8) * c_tiles_per_chunk + px / 8] |= uint16(1u << z);
								}
							}
						}
					}
					continue;
				}
				const int sx = ex - info.get_3d_xtiles(frame) + 1;
				const int sy = ey - info.get_3d_ytiles(frame) + 1;
				for (int ty = std::max(sy, 0); ty <= std::min(ey, c_tiles_per_chunk - 1); ty++) {
					for (int tx = std::max(sx, 0); tx <= std::min(ex, c_tiles_per_chunk - 1); tx++) {
						sol.lifts[size_t(ty) * c_tiles_per_chunk + tx] |= bits;
						sol.hard[size_t(ty) * c_tiles_per_chunk + tx] |= bits;
					}
				}
			}
		}
	}
	return sol;
}

/*
 *  The level (lift) of the roof over a spot (screen-relative world units,
 *  like lights: over the land there, terrain.h), or 255 if none.  (The
 *  game's lifts are over the land: its height is taken off.)
 */
static int Roof_lift(float x, float y, float z) {
	Game_window* gwin  = Game_window::get_instance();
	const int    tx    = gwin->screen_tile_x(int(std::floor(x)));
	const int    ty    = gwin->screen_tile_y(int(std::floor(y)));
	Map_chunk*   chunk = gwin->get_map()->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
	Terrain&     land  = Terrain::get();
	if (land.active()) {
		z -= land.at_px((float(tx) + 0.5f) * c_tilesize, (float(ty) + 0.5f) * c_tilesize);
	}
	return chunk->is_roof(tx % c_tiles_per_chunk, ty % c_tiles_per_chunk, std::max(0, int(z) / 4));
}

static bool Roofed(float x, float y, float z) {
	return Roof_lift(x, y, z) != 255;
}

/*
 *  The level (lift) of the ceiling over a tile, looking up from 'lift': the
 *  lowest thing in the way, or 255 if none.  (Roof_lift() looks from 4 lifts
 *  up, for the roof over someone standing there; this finds a low ceiling,
 *  the floor of the storey above, right over a sconce.)  For a thing set in
 *  a wall, from the wall's top.
 */
static int Ceiling_lift(const Tile_coord& t, int lift, bool in_wall) {
	Map_chunk* chunk = Game_window::get_instance()->get_map()->get_chunk(t.tx / c_tiles_per_chunk, t.ty / c_tiles_per_chunk);
	const int  ctx   = t.tx % c_tiles_per_chunk;
	const int  cty   = t.ty % c_tiles_per_chunk;
	if (in_wall) {
		while (lift < 16 && chunk->is_tile_occupied(ctx, cty, lift)) {
			lift++;
		}
	}
	const int r = lift >= 16 ? -1 : chunk->get_lowest_blocked(lift, ctx, cty);
	return r < 0 ? 255 : r;
}

// Is anything on the tile (absolute) at that lift?
static bool Tile_occupied(int tx, int ty, int tz) {
	tx               = (tx + c_num_tiles) % c_num_tiles;
	ty               = (ty + c_num_tiles) % c_num_tiles;
	Map_chunk* chunk = Game_window::get_instance()->get_map()->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
	return chunk->is_tile_occupied(tx % c_tiles_per_chunk, ty % c_tiles_per_chunk, tz);
}

// The height (world units) of the floor under a thing on a tile: the top of
// the highest thing below it there (below the wall it's set in, if it is), or
// the ground.
static float Floor_under(const Tile_coord& t) {
	Map_chunk* chunk = Game_window::get_instance()->get_map()->get_chunk(t.tx / c_tiles_per_chunk, t.ty / c_tiles_per_chunk);
	const int  ctx   = t.tx % c_tiles_per_chunk;
	const int  cty   = t.ty % c_tiles_per_chunk;
	int        lift  = t.tz;
	while (lift > 0 && chunk->is_tile_occupied(ctx, cty, lift - 1)) {
		lift--;
	}
	return 4.0f * float(chunk->get_highest_blocked(lift, ctx, cty) + 1)
		   + Terrain::get().lowest_px(t.tx * c_tilesize, t.ty * c_tilesize, (t.tx + 1) * c_tilesize, (t.ty + 1) * c_tilesize);
}

/*
 *  The colour (linear) of a tree frame's leaves if they're autumn ones (red,
 *  orange, yellow), else w < 0.  Cached.
 */
static const std::array<float, 4>& Autumn_of(Shape_frame* frame, int shape, int framenum) {
	static std::map<std::pair<int, int>, std::array<float, 4>> cache;
	const auto                                                 key = std::make_pair(shape, framenum);
	auto                                                       it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	std::array<float, 4> a{0, 0, 0, -1};
	const unsigned char* pal = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (frame && pal && frame->get_width() > 0) {
		Image_buffer8 ib(frame->get_width(), frame->get_height());
		ib.fill8(255);
		frame->paint(&ib, frame->get_xleft(), frame->get_yabove());
		float warm[3] = {0, 0, 0};
		float nwarm   = 0;
		float ncolour = 0;
		for (int y = 0; y < frame->get_height(); y++) {
			for (int x = 0; x < frame->get_width(); x++) {
				const int c = ib.get_pixel8(x, y);
				if (c == 255) {
					continue;
				}
				const float r  = pal[ptrdiff_t(3) * c] / 255.0f;
				const float g  = pal[3 * c + 1] / 255.0f;
				const float b  = pal[3 * c + 2] / 255.0f;
				const float mx = std::max({r, g, b});
				const float mn = std::min({r, g, b});
				if (mx - mn < 0.25f) {
					continue;    // Bark, shadows.
				}
				ncolour += 1;
				// Red to yellow, and bright (not bark).
				if (r == mx && r > 0.7f && b < 0.6f * r && g < 0.95f * r + 0.05f) {
					warm[0] += std::pow(r, 2.2f);
					warm[1] += std::pow(g, 2.2f);
					warm[2] += std::pow(b, 2.2f);
					nwarm += 1;
				}
			}
		}
		if (ncolour > 20 && nwarm > 0.4f * ncolour) {
			a = {warm[0] / nwarm, warm[1] / nwarm, warm[2] / nwarm, 1};
		}
	}
	return cache.emplace(key, a).first->second;
}

/*
 *  Where a shape frame's water is drawn: the middle of its blue pixels,
 *  relative to its hot spot, and its radius (pixels).  Cached.
 */
static const std::array<float, 3>& Water_of(Shape_frame* frame, int shape, int framenum) {
	static std::map<std::pair<int, int>, std::array<float, 3>> cache;
	const auto                                                 key = std::make_pair(shape, framenum);
	auto                                                       it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	std::array<float, 3> w{0, 0, 0};
	const unsigned char* pal = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (frame && pal && frame->get_width() > 0) {
		Image_buffer8 ib(frame->get_width(), frame->get_height());
		ib.fill8(255);
		frame->paint(&ib, frame->get_xleft(), frame->get_yabove());
		float sx = 0;
		float sy = 0;
		float n  = 0;
		for (int y = 0; y < frame->get_height(); y++) {
			for (int x = 0; x < frame->get_width(); x++) {
				const int c = ib.get_pixel8(x, y);
				if (c == 255) {
					continue;
				}
				const unsigned char* rgb = pal + ptrdiff_t(3) * c;
				if (rgb[2] > rgb[0] * 1.1f && rgb[2] + 10 > rgb[1] * 0.85f) {
					sx += x;
					sy += y;
					n += 1;
				}
			}
		}
		if (n > 0) {
			w = {sx / n + 0.5f - frame->get_xleft(), sy / n + 0.5f - frame->get_yabove(), std::sqrt(n / 3.14159f)};
		}
	}
	return cache.emplace(key, w).first->second;
}

/*
 *  A dragon's head and fire (changed from f2fdb21: moved here from gamerend.cc, text unchanged; the head-finding comment is above
 *  the reference's Dragon_head).
 */
namespace {
	struct Dragon_head {
		bool found = false;
		bool eyes  = false;    // Open.
		int  mx    = 0;
		int  my    = 0;
	};
}    // namespace

static const Dragon_head& Dragon_head_of(const ShapeID& id, int kind) {
	static std::map<std::pair<int, int>, Dragon_head> cache;
	const auto                                        key = std::make_pair(id.get_shapenum(), id.get_framenum());
	auto                                              it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	// Reflected frames transpose the entire sprite, including the offset
	// from the eye to the mouth. Use the same eye as on the original.
	if (kind == 1 && (id.get_framenum() & 32)) {
		Dragon_head h = Dragon_head_of(ShapeID(id.get_shapenum(), id.get_framenum() & ~32, id.get_shapefile()), kind);
		std::swap(h.mx, h.my);
		return cache.emplace(key, h).first->second;
	}
	Dragon_head          h;
	Shape_frame*         frame = id.get_shape();
	const unsigned char* pal   = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (frame && pal && frame->get_width() > 0 && frame->get_height() > 0) {
		const int     w  = frame->get_width();
		const int     ht = frame->get_height();
		Image_buffer8 ib(w, ht);
		ib.fill8(255);
		frame->paint(&ib, frame->get_xleft(), frame->get_yabove());
		const bool south   = (id.get_framenum() & 16) != 0;
		const bool asleep  = (id.get_framenum() & 15) == Actor::sleep_frame;
		int        eye_x   = -1;
		int        eye_y   = 0;
		int        white_x = -1;
		int        white_y = 0;
		for (int y = 0; y < ht; y++) {
			for (int x = 0; x < w; x++) {
				const int c = ib.get_pixel8(x, y);
				if (c == 255) {
					continue;
				}
				const unsigned char* rgb = pal + ptrdiff_t(3) * c;
				if (kind == 1 && rgb[1] > 100 && rgb[1] > 2 * rgb[0] && rgb[1] > 2 * rgb[2]) {
					if (x > eye_x) {    // (The right eye, seen from the front.)
						eye_x = x;
						eye_y = y;
					}
				} else if (rgb[0] > 200 && rgb[1] > 200 && rgb[2] > 200 && (asleep || y < ht / 2)) {
					if (white_x < 0 || x < white_x) {
						white_x = x;
						white_y = y;
					}
				}
			}
		}
		if (eye_x >= 0) {
			h.found = h.eyes = true;
			h.mx             = eye_x - frame->get_xleft() + (south ? -4 : 3);
			h.my             = eye_y - frame->get_yabove() + (south ? 9 : -7);
		} else if (white_x >= 0) {
			h.found = true;
			h.eyes  = kind == 2 && !asleep;
			int ox  = 2;    // The fangs: the mouth's just there.
			int oy  = 1;
			if (kind == 1 && asleep && south) {    // (The whiskers' tips, hanging from the chin.)
				ox = 10;
				oy = -3;
			} else if (kind == 2 && south && !asleep) {    // (The left eye.)
				ox = 11;
				oy = 11;
			}
			h.mx = white_x - frame->get_xleft() + ox;
			h.my = white_y - frame->get_yabove() + oy;
		}
	}
	return cache.emplace(key, h).first->second;
}

/*
 *  A dragon's fire (Dragon_fire, hd_lights.txt 'dragon'): the ember light
 *  in its mouth, the furnace behind its belly plates swelling and ebbing
 *  with its breath, and the dragon itself for the shaders (its eyes and
 *  belly glow, flames and smoke at its mouth, its scales' glimmer).
 *  Roused to attack it flares, dying down over a second or two.
 */
namespace {
	constexpr unsigned int jet_feed_ms = 420;
	constexpr unsigned int jet_fade_ms = 160;

	struct Dragon_state {
		Uint64 flare_ms = 0;    // When it last struck (0: never).
		Uint64 seen_ms  = 0;
		float  seed     = 0;
		float  phase    = 0;    // Of its breath (radians).
		// A breath in flight (Game_render::note_dragon_breath): its source, where it
		// was aimed, when it was fired and how long the missile takes (ms).
		Game_object_weak source;
		Tile_coord       target{};
		unsigned int     fired     = 0;
		int              travel_ms = 0;
	};

	std::map<const Actor*, Dragon_state> dragon_states;
}    // namespace

/*
 *  Is this breath projectile drawn as a jet of flame by the lighting?  Only for a
 *  dragon of the hd_lights.txt 'dragon' rows, with Relit on; else the game draws its
 *  fireball sprite as it always did.  (Britannia Relit v0.3.0, GPL-2.0-or-later;
 *  changed from v0.3.2: the caller doesn't test for the shape number.)
 */
bool Game_render::note_dragon_breath(Game_object* source, const Tile_coord& dst, int travel_ms) {
	const Actor* act = source->as_actor();
	// (Relit first: with it off, the hd_lights.txt table isn't even read here.)
	if (!act || !Game_window::get_instance()->is_hd_lighting_on() || Light_frame::get().classic() || act->is_dead()
		|| Hd_object_table::get().dragon_kind(act->get_shapenum()) != 1) {
		return false;
	}
	// Keep the missile's aim even if the victim moves or the dragon retargets.
	auto& st     = dragon_states[act];
	st.source    = source->weak_from_this();
	st.target    = dst;
	st.fired     = Game::get_ticks();
	st.travel_ms = std::clamp(travel_ms, 100, 450);
	st.flare_ms  = SDL_GetTicks();
	return true;
}

static void Dragon_jet(const Dragon_state& st, unsigned int elapsed, Dragon_fire& d, std::vector<Point_light>& lights) {
	int tx, ty;
	Game_window::get_instance()->get_shape_location(st.target, tx, ty);
	d.jet_dx = float(tx - c_tilesize / 2 + d.z - d.x);
	d.jet_dy = float(ty - c_tilesize / 2 + d.z - d.y);
	d.jet_z  = st.target.tz * 4.0f + Terrain::get().at_px((st.target.tx + 0.5f) * c_tilesize, (st.target.ty + 0.5f) * c_tilesize);
	// Stop feeding the jet at the jaws first. The last of the fire
	// continues out towards the impact and breaks up there.
	// Sample the middle of each 12 fps animation frame, including the
	// first one. Keep the attachment to the moving jaw at full game rate.
	constexpr unsigned int fps    = 12;
	const unsigned int     frames = elapsed * fps / 1000;
	const float            ms     = (float(frames) + 0.5f) * (1000.0f / fps);
	d.age                         = ms * 0.001f;
	d.front                       = std::min(1.0f, ms / st.travel_ms);
	d.tail                        = std::clamp((ms - jet_feed_ms) / (st.travel_ms + jet_fade_ms), 0.0f, 1.0f);
	d.intensity                   = std::min(1.0f, ms / 55.0f) * (1.0f - d.tail * d.tail);
	const Hd_light fire{3, 1.0f, 0.30f, 0.045f, 0.0f};
	for (float t : {0.4f, 0.9f}) {
		const float k = d.tail + t * (d.front - d.tail);
		Point_light p = Light_for(fire, 3);
		p.z           = d.z + k * (d.jet_z - d.z);
		p.x           = d.x + k * d.jet_dx + p.z - d.z;
		p.y           = d.y + k * d.jet_dy + p.z - d.z;
		p.r *= d.intensity;
		p.g *= d.intensity;
		p.b *= d.intensity;
		lights.push_back(p);
	}
}

static void Dragon_fire_of(
		const Actor* act, const Gbuf_stamp& box, int x, int y, std::vector<Point_light>& lights, Light_frame& frame_out) {
	auto&        states = dragon_states;
	const Uint64 now    = SDL_GetTicks();
	if (states.size() > 16) {    // (Ones not seen for a while: gone, or far off.)
		for (auto it = states.begin(); it != states.end();) {
			it = now - std::max(it->second.seen_ms, it->second.flare_ms) > 10000 ? states.erase(it) : std::next(it);
		}
	}
	Dragon_state& st = states[act];
	if (st.seen_ms == 0) {
		st.seed  = float((states.size() * 7919 + now) % 1000) / 1000.0f;
		st.phase = st.seed * 6.2832f;
	}
	const float dt             = st.seen_ms ? std::min(float(now - st.seen_ms) / 1000.0f, 0.25f) : 0.0f;
	st.seen_ms                 = now;
	const int          pose    = act->get_framenum() & 15;
	const bool         asleep  = pose == Actor::sleep_frame;
	const unsigned int elapsed = Game::get_ticks() - st.fired;
	if (st.travel_ms && (asleep || elapsed >= st.travel_ms + jet_feed_ms + jet_fade_ms || st.source.expired())) {
		st.travel_ms = 0;
	}
	// An invisible dragon gives off no idle light or smoke. Its fire
	// is still visible while it is actually breathing it.
	const bool hidden = act->get_flag(Obj_flags::invisible);
	if (hidden && !st.travel_ms) {
		return;
	}
	const bool striking = pose >= Actor::raise1_frame && pose <= Actor::strike2_frame;
	if (striking) {
		st.flare_ms = now;
	}
	// (A slow breath asleep.)
	st.phase                = std::fmod(st.phase + dt * (asleep ? 0.6f : 1.1f), 6.2832f);
	float flare             = striking ? 1.0f : st.flare_ms ? std::max(0.0f, 1.0f - float(now - st.flare_ms) / 1800.0f) : 0.0f;
	flare                   = flare * flare * (3.0f - 2.0f * flare);
	const int          kind = Hd_object_table::get().dragon_kind(act->get_shapenum());
	const Dragon_head& head = Dragon_head_of(ShapeID(act->get_shapenum(), act->get_framenum(), act->get_shapefile()), kind);
	// The mouth: over its own art (at the top of its box), so what rises
	// from it isn't hidden behind its head.
	const float z  = float(box.zb);
	const float wx = float(x + (head.found ? head.mx : -20)) + z;
	const float wy = float(y + (head.found ? head.my : -30)) + z;
	// Which way the snout points on the screen: lying asleep, to the left;
	// facing south, down and to the left; else (north) to the left and a
	// little down.
	const bool  south = (act->get_framenum() & 16) != 0;
	Dragon_fire d{wx,     wy,      z,       flare, asleep ? -1.0f : south ? -0.6f : -0.95f, asleep ? 0.1f : south ? 0.8f : 0.3f,
				  asleep, st.seed, st.phase};
	if (kind == 1 && !asleep && !south) {
		d.dx = 0.3f;
		d.dy = -0.95f;
	}
	if (kind == 1 && (act->get_framenum() & 32)) {
		std::swap(d.dx, d.dy);
	}
	if (st.travel_ms) {
		Dragon_jet(st, elapsed, d, lights);
		// Prefer active jets when more dragons than shader slots are near.
		frame_out.dragons.insert(frame_out.dragons.begin(), d);
	} else {
		frame_out.dragons.push_back(d);
	}
	if (hidden) {
		return;
	}
	// The ember light in the mouth: a dull glow, a blaze when it's roused.
	// (Flicker 0.9 and over: embers drift up from it and the air over it
	// shimmers; over 1.1 it throws sparks.)
	Hd_light ember;
	ember.r                 = 1.0f;
	ember.g                 = 0.40f;
	ember.b                 = 0.10f;
	ember.flicker           = asleep ? 0.95f : 1.0f + 0.2f * flare;
	Point_light       l     = Light_for(ember, asleep ? 1 : 2);
	const Point_light blaze = Light_for(ember, 5);
	l.radius                = l.radius + (blaze.radius - l.radius) * flare;
	l.r                     = (l.r + (blaze.r - l.r) * flare) * 0.8f;
	l.g                     = (l.g + (blaze.g - l.g) * flare) * 0.8f;
	l.b                     = (l.b + (blaze.b - l.b) * flare) * 0.8f;
	l.x                     = wx;
	l.y                     = wy;
	l.z                     = z;
	// (Its own body, which doesn't shade it: the mouth's at a corner of it.)
	l.half_x = float(box.xb - box.xa) + 2.0f;
	l.half_y = float(box.yb - box.ya) + 2.0f;
	l.z_min  = box.za - 1.0f;
	l.z_max  = box.zb + 2.0f;
	lights.push_back(l);
	// The furnace behind the belly plates, swelling and ebbing with its
	// breath: a warm light under it, on the ground about.
	Hd_light furnace;
	furnace.r          = 1.0f;
	furnace.g          = 0.42f;
	furnace.b          = 0.10f;
	furnace.flicker    = 0.2f;
	Point_light b      = Light_for(furnace, 2);
	const float breath = 0.5f + 0.5f * std::sin(st.phase);
	const float glow   = ((asleep ? 0.3f : 0.45f) + 0.45f * breath) * (1.0f + 1.5f * flare) * 0.6f;
	b.r *= glow;
	b.g *= glow;
	b.b *= glow;
	b.x      = (box.xa + box.xb) * 0.5f;
	b.y      = (box.ya + box.yb) * 0.5f;
	b.z      = box.za + 0.3f * (box.zb - box.za);
	b.half_x = 0.5f * (box.xb - box.xa) + 1.0f;
	b.half_y = 0.5f * (box.yb - box.ya) + 1.0f;
	b.z_min  = box.za - 1.0f;
	b.z_max  = box.zb + 2.0f;
	lights.push_back(b);
}

namespace {
	// How each person near the view has been moving.
	struct Walk_track {
		float      x = 0, y = 0;      // World pixels.
		float      vx = 0, vy = 0;    // Smoothed, per second.
		float      print_x = 0, print_y = 0;
		float      side        = 1;
		Uint64     seen        = 0;
		Uint64     next_breath = 0;    // When they next breathe out (in the cold).
		int        mist_map    = -1;
		Mist_trail mist{};
	};

	std::map<const void*, Walk_track> walk_tracks;

	// Footsteps on sand and dirt (for the dust they kick up), in world pixels, with when they were made.
	struct Print_record {
		float  x, y, angle, side;
		Uint64 when;
		bool   paving;
	};

	std::deque<Print_record> print_records;

	// Breath in the cold: each puff is left in the air where it was breathed out (world pixels), and fades there while its
	// breather walks on.
	struct Breath_puff {
		float  x, y, z;
		float  dx, dy;    // Which way they faced.
		float  amount, seed;
		Uint64 born;
	};

	std::deque<Breath_puff> breath_puffs;
	constexpr Uint64        breath_life_ms = 2000;

	// Blows struck, in world pixels (not screen-relative), with when (a body's fall can be due a little later).
	struct Impact_record {
		float        x, y, z;
		Uint64       when;
		Impact::Kind kind;
		bool         heavy;
		int          dir;
	};

	std::vector<Impact_record> impact_records;

	// Ground scorched by explosions: world pixels, height, radius, when.
	struct Scorch_record {
		float  x, y, z, radius;
		Uint64 when;
	};

	std::vector<Scorch_record> scorch_records;
	constexpr Uint64           scorch_life_ms = 180000;

	struct Snow_prints {
		int    ring_x = 0, ring_y = 0;
		bool   placed = false;
		Uint64 faded  = 0;    // When they last faded a step.

		static int wrap(int v) {
			const int n = Light_frame::print_map_size;
			return ((v % n) + n) % n;
		}

		// Keep the map round the view: what goes out of it is cleared, to
		// make room for what comes in.
		void follow(std::vector<unsigned char>& map, int view_x, int view_y, int vw, int vh) {
			const int n      = Light_frame::print_map_size;
			const int world  = c_num_tiles * c_tilesize;
			const int want_x = view_x + vw / 2 - n / 2;
			const int want_y = view_y + vh / 2 - n / 2;
			if (map.size() != size_t(n) * n) {
				map.assign(size_t(n) * n, 0);
				placed = false;
			}
			auto delta = [world](int d) {
				return ((d % world) + world + world / 2) % world - world / 2;
			};
			const int dx = delta(want_x - ring_x);
			const int dy = delta(want_y - ring_y);
			if (!placed || std::abs(dx) >= n || std::abs(dy) >= n) {
				std::fill(map.begin(), map.end(), 0);
			} else {
				// (The columns and rows of the world leaving the map are
				// where those coming in go.)
				for (int k = 0; k < std::abs(dx); k++) {
					const int col = wrap(dx > 0 ? ring_x + k : ring_x + dx + k);
					for (int y = 0; y < n; y++) {
						map[size_t(y) * n + col] = 0;
					}
				}
				for (int k = 0; k < std::abs(dy); k++) {
					const int row = wrap(dy > 0 ? ring_y + k : ring_y + dy + k);
					std::fill_n(map.begin() + long(row) * n, n, 0);
				}
			}
			ring_x = want_x;
			ring_y = want_y;
			placed = true;
		}

		// A footprint at world (x, y), going way 'angle', of the left (-1)
		// or right (1) foot: a toe and a heel, pressed in.
		static void press(std::vector<unsigned char>& map, float x, float y, float angle, float side) {
			const int n = Light_frame::print_map_size;
			if (map.size() != size_t(n) * n) {
				return;
			}
			const float dirx = std::cos(angle);
			const float diry = std::sin(angle);
			const float big  = 1.3f;    // (Boots sink into snow.)
			auto        len  = [](float a, float b) {
                return std::sqrt(a * a + b * b);
			};
			auto smooth = [](float e0, float e1, float v) {
				const float t = std::clamp((v - e0) / (e1 - e0), 0.0f, 1.0f);
				return t * t * (3 - 2 * t);
			};
			for (int j = -6; j <= 6; j++) {
				for (int i = -6; i <= 6; i++) {
					const int   px   = int(std::floor(x)) + i;
					const int   py   = int(std::floor(y)) + j;
					const float rx   = px + 0.5f - x - (-diry) * side * 1.4f * big;
					const float ry   = py + 0.5f - y - dirx * side * 1.4f * big;
					const float u    = (rx * dirx + ry * diry) / big;
					const float v    = (rx * -diry + ry * dirx) / big;
					const float toe  = 1 - smooth(0.55f, 1.05f, len((u - 0.9f) / 1.4f, v / 0.95f));
					const float heel = 1 - smooth(0.5f, 1.0f, len((u + 1.3f) / 1.0f, v / 0.85f));
					const float d    = std::max(toe, heel);
					if (d <= 0) {
						continue;
					}
					unsigned char& m = map[size_t(wrap(py)) * n + wrap(px)];
					m                = std::max(m, static_cast<unsigned char>(d * 255));
				}
			}
		}

		// They fill in over three minutes.
		void fade(std::vector<unsigned char>& map, Uint64 now) {
			if (now - faded < 700) {
				return;
			}
			faded = now;
			for (unsigned char& m : map) {
				m = m > 0 ? m - 1 : 0;
			}
		}
	};

	Snow_prints snow_prints;

	uint32 Hash32(uint32 x) {
		x ^= x >> 16;
		x *= 0x7feb352du;
		x ^= x >> 15;
		x *= 0x846ca68bu;
		x ^= x >> 16;
		return x;
	}

	uint32 Hash_tile(int tx, int ty, uint32 salt) {
		return Hash32(uint32(tx) * 73856093u ^ uint32(ty) * 19349663u ^ salt);
	}

	float Unit(uint32 h) {
		return float(h % 10000) / 10000.0f;
	}
}    // namespace

/*
 *  A lantern swaying in the wind (hd_lights.txt 'sway'): its light swings a
 *  little to and fro along the wind, each at its own pace, as the game's
 *  own pool of light under a lamp drifts; further in a gale, leaning
 *  downwind, and hardly at all under a roof.  And it breathes, brighter and
 *  dimmer, slowly and unevenly, a flame behind glass, fluttering a little
 *  in a gale.  ('fx wind off': no swinging.)
 */
static void Sway_light(Point_light& l, const Game_object* obj, const Light_frame& frame) {
	const Tile_coord t     = obj->get_tile();
	const uint32     h     = Hash_tile(t.tx, t.ty, 0x5a7au);
	const float      ph    = 6.2832f * Unit(h);
	const float      ph2   = 6.2832f * Unit(Hash32(h));
	const float      time  = float(SDL_GetTicks() % 3600000) / 1000.0f;
	const float      gale  = frame.gale;
	const float      gusts = 1.0f + 0.35f * std::sin(time * 0.07f) + 0.2f * std::sin(time * 0.23f + 1.3f);
	if (frame.on(Light_frame::Fx_wind)) {
		const float reach = Roofed(l.x, l.y, l.z) ? 0.4f : (1.2f + 3.0f * gale) * gusts;
		const float w     = 6.2832f / (2.6f + 1.2f * Unit(Hash32(h + 1)));    // (A swing in 2.6-3.8 s.)
		const float along = reach * (0.75f * std::sin(time * w + ph) + 0.25f * std::sin(time * w * 2.1f + 2.0f * ph) + 0.5f * gale);
		const float across = 0.3f * reach * std::sin(time * w * 0.63f + ph2);
		const float dx     = 0.953f * along + 0.301f * across;    // (The wind's way, as air.frag's.)
		const float dy     = -0.301f * along + 0.953f * across;
		l.x += dx;
		l.y += dy;
		// (Its own box goes with it, still taking in the whole lamp.)
		l.half_x += std::abs(dx);
		l.half_y += std::abs(dy);
	}
	const float breath = 1.0f + 0.04f * (0.6f * std::sin(time * 1.1f + ph) + 0.4f * std::sin(time * 2.9f + ph2))
						 + 0.05f * gale * gusts * std::sin(time * 9.3f + ph2);
	l.r *= breath;
	l.g *= breath;
	l.b *= breath;
}

/*
 *  Blows struck and ground scorched (from v0.2.1 gamerend.cc note_impact, note_scorch; changed from v0.2.1: the game's own
 *  damage code calls them, as this engine has no Tactical module, and they do nothing unless the Relit lighting is on, so the
 *  stock game is unchanged).
 */
void Game_render::note_impact(const Game_object* actor, int kind, const Game_object* from, bool heavy, int delay_ms) {
	Game_window* gwin = Game_window::get_instance();
	if (!actor || !gwin->relit_animates()) {
		return;
	}
	int x;
	int y;
	gwin->get_shape_location(actor, x, y);
	const Gbuf_stamp box  = Object_stamp(actor, x, y);
	const auto       what = Impact::Kind(std::clamp(kind, 0, int(Impact::thud)));
	// (Where it's struck: a little over halfway up; a body lands on the ground.)
	const float z   = what == Impact::thud ? box.za + 0.5f : box.za + 0.55f * (box.zb - box.za);
	int         dir = -1;
	if (from && from != actor) {
		// (Away from the one who struck it, in the world's ground plane.)
		const Tile_coord a  = from->get_tile();
		const Tile_coord b  = actor->get_tile();
		const int        dx = (b.tx - a.tx + c_num_tiles + c_num_tiles / 2) % c_num_tiles - c_num_tiles / 2;
		const int        dy = (b.ty - a.ty + c_num_tiles + c_num_tiles / 2) % c_num_tiles - c_num_tiles / 2;
		if (dx || dy) {
			const float ang = std::atan2(float(dy), float(dx));
			dir             = (int(std::lround(ang / (2.0f * 3.14159265f) * 16.0f)) + 16) % 16;
		}
	}
	const float wx = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
	const float wy = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
	impact_records.push_back(
			{(box.xa + box.xb) * 0.5f + wx, (box.ya + box.yb) * 0.5f + wy, z, SDL_GetTicks() + Uint64(std::max(delay_ms, 0)), what,
			 heavy, dir});
	if (impact_records.size() > 16) {
		impact_records.erase(impact_records.begin());
	}
}

void Game_render::note_scorch(const Tile_coord& t, float radius) {
	Game_window* gwin = Game_window::get_instance();
	if (!gwin->relit_animates()) {
		return;
	}
	int x;
	int y;
	gwin->get_shape_location(t, x, y);
	const Gbuf_stamp box = Gbuf_stamp::object_box(x, y, t.tz, 1, 1, 0, 0);
	// (Not over one still fresh in the same place.)
	const float wx = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
	const float wy = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
	const float cx = (box.xa + box.xb) * 0.5f + wx;
	const float cy = (box.ya + box.yb) * 0.5f + wy;
	const float r  = radius * c_tilesize;
	for (Scorch_record& old : scorch_records) {
		if (std::abs(old.x - cx) < r * 0.5f && std::abs(old.y - cy) < r * 0.5f) {
			old.when   = SDL_GetTicks();
			old.radius = std::max(old.radius, r);
			return;
		}
	}
	scorch_records.push_back({cx, cy, float(box.za), r, SDL_GetTicks()});
	if (scorch_records.size() > 8) {
		scorch_records.erase(scorch_records.begin());
	}
}

// (From v0.2.1 tactical.cc struck, glanced and fallen, the part that makes the sparks and blood.)
void Game_render::note_struck(Actor* target, Game_object* attacker, int damage, int type, int old_hp, int new_hp) {
	if (!target || !attacker || damage <= 0 || !Game_window::get_instance()->relit_animates()) {
		return;    // (Poison, hunger, a fire underfoot: no blow struck.)
	}
	const Monster_info* minf = target->get_info().get_monster_info_safe();
	int                 kind;
	switch (type) {
	case Weapon_data::normal_damage:
		kind = minf->cant_bleed() ? Impact::bone : Impact::blood;
		break;
	case Weapon_data::fire_damage:
		kind = Impact::fire;
		break;
	case Weapon_data::lightning_damage:
		kind = Impact::shock;
		break;
	default:
		kind = Impact::magic;
		break;
	}
	const int  maximum = std::max(1, target->get_property(Actor::strength));
	const bool kill    = new_hp <= 0 && old_hp > 0;
	const bool heavy   = kill || damage >= std::max(4, maximum / 4);
	note_impact(target, kind, attacker, heavy);
}

void Game_render::note_glanced(Actor* target, Game_object* attacker) {
	if (target) {
		note_impact(target, Impact::glance, attacker, false);
	}
}

void Game_render::note_fallen(Actor* actor) {
	if (actor && Game_window::get_instance()->relit_animates()) {
		// (As the body lands, once it has gone down; a big one lands harder.)
		const Shape_info& info  = actor->get_info();
		const int         frame = actor->get_framenum();
		note_impact(actor, Impact::thud, nullptr, info.get_3d_xtiles(frame) * info.get_3d_ytiles(frame) > 1, 350);
	}
}

/*
 *  How much of the ground in view is always snow and ice (Serpent Isle's
 *  north), 0-1: the flats' shapes with a 'snow' row in hd_lights.txt.  Kept
 *  till the view moves a few tiles.
 */
float Frozen_ground(Game_window* gwin) {
	static int        last_tx   = -1000;
	static int        last_ty   = -1000;
	static int        last_map  = -1;
	static Exult_Game last_game = NONE;
	static float      frozen    = 0;
	Game_map*         map       = gwin->get_map();
	const int         mid_tx    = gwin->get_scrolltx() + gwin->get_width() / (2 * c_tilesize);
	const int         mid_ty    = gwin->get_scrollty() + gwin->get_height() / (2 * c_tilesize);
	if (std::abs(mid_tx - last_tx) < 3 && std::abs(mid_ty - last_ty) < 3 && map->get_num() == last_map
		&& Game::get_game_type() == last_game) {
		return frozen;
	}
	last_tx                = mid_tx;
	last_ty                = mid_ty;
	last_map               = map->get_num();
	last_game              = Game::get_game_type();
	Hd_object_table& table = Hd_object_table::get();
	int              count = 0;
	int              snowy = 0;
	for (int dy = -18; dy <= 18; dy += 3) {
		for (int dx = -24; dx <= 24; dx += 3) {
			const int  tx    = (mid_tx + dx + c_num_tiles) % c_num_tiles;
			const int  ty    = (mid_ty + dy + c_num_tiles) % c_num_tiles;
			Map_chunk* chunk = map->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
			if (!chunk) {
				continue;
			}
			const ShapeID flat = chunk->get_flat(tx % c_tiles_per_chunk, ty % c_tiles_per_chunk);
			if (flat.is_invalid()) {
				continue;
			}
			count++;
			snowy += table.is_snow(flat.get_shapenum());
		}
	}
	frozen = count ? float(snowy) / float(count) : 0.0f;
	return frozen;
}

void Game_render::collect_lights(std::vector<Point_light>& lights) {
	lights.clear();
	Light_frame& frame_out = Light_frame::get();
	frame_out.fountains.clear();
	frame_out.motes.clear();
	frame_out.leaves.clear();
	frame_out.smokes.clear();
	frame_out.breaths.clear();
	frame_out.wisps.clear();
	frame_out.walkers.clear();
	frame_out.mist_trails.clear();
	frame_out.wakes.clear();
	frame_out.dragons.clear();
	frame_out.footprints.clear();
	frame_out.impacts.clear();
	frame_out.carpets.clear();
	frame_out.roof_lighting.clear();
	frame_out.gold                  = 0;
	Game_window* gwin               = Game_window::get_instance();
	frame_out.roof_lighting.world_x = gwin->get_view_px();
	frame_out.roof_lighting.world_y = gwin->get_view_py();
	Main_actor* av                  = gwin->get_main_actor();
	if (!av) {
		return;
	}
	// 'forward' moves the light out in front of the object, towards the
	// viewer (a torch held out, lighting its carrier's front).
	auto add = [&](const Game_object* obj, int brightness, const Hd_light& kind, float height, bool forward = false) {
		int x;
		int y;
		gwin->get_shape_location(obj, x, y);
		const Gbuf_stamp box = Object_stamp(obj, x, y);
		Point_light      l   = Light_for(kind, brightness);
		l.x                  = (box.xa + box.xb) * 0.5f + (forward ? 0.6f * (box.xb - box.xa) : 0.0f);
		l.y                  = (box.ya + box.yb) * 0.5f + (forward ? 0.6f * (box.yb - box.ya) : 0.0f);
		l.z                  = box.za + height * (box.zb - box.za) + 1.0f;
		// A tall, thin light (a candlestick, a torch on a stand) is often
		// drawn much taller than the game's box for it: the light's at the
		// flame, at the tip of the sprite, up and to the left.
		if (box.glow_min_e > -(1 << 19)) {
			if (const Shape_frame* fr = obj->get_shape()) {
				l.z = std::max(l.z, box.za - 3.0f + 0.5f * float(fr->get_xleft() + fr->get_yabove()) - 2.0f);
			}
		}
		// A light on a wall (a sconce, a torch in a bracket): a small thing
		// off the floor with nothing under it, beside a wall; or set in the
		// wall's own tile (some are), the wall above and below it.
		const Tile_coord t        = obj->get_tile();
		const bool       small    = box.xb - box.xa <= c_tilesize && box.yb - box.ya <= c_tilesize;
		const int        land     = Terrain::get().under_object(obj);    // (The box is over the land: terrain.h.)
		const int        top_lift = (box.zb - land + 3) / 4;             // The first lift above it (the game's).
		const bool       held_up  = t.tz <= 0 || Tile_occupied(t.tx, t.ty, t.tz - 1);
		const bool       in_wall  = small && t.tz > 0 && held_up && Tile_occupied(t.tx, t.ty, top_lift);
		bool             on_wall  = false;
		if (small && !held_up) {
			for (int k = 0; k < 4 && !on_wall; k++) {
				on_wall = Tile_occupied(t.tx + (k == 0 ? 1 : k == 1 ? -1 : 0), t.ty + (k == 2 ? 1 : k == 3 ? -1 : 0), t.tz);
			}
		}
		// (Not up in the ceiling over it: a sconce up a wall reaches the
		// floor of the storey above, and a light in there lit nothing, every
		// shadow ray to it ending in the floor.  Kept 4 under it: the hidden
		// ceiling counts as solid a little below its underside, trace.glsl.)
		const int ceiling = Ceiling_lift(t, top_lift, in_wall);
		if (ceiling != 255) {
			l.z = std::max(std::min(l.z, 4.0f * ceiling - 4.0f + float(land)), box.za + 1.0f);
		}
		l.half_x = 0.5f * (box.xb - box.xa) + 1.0f;
		l.half_y = 0.5f * (box.yb - box.ya) + 1.0f;
		l.z_min  = box.za - 1.0f;
		l.z_max  = std::max(box.zb + 2.0f, l.z + 1.0f);
		// A light on a wall is drawn on the wall, and lights both sides of it
		// in the game, as it did without shadows: the wall's a tile thick,
		// and which side it's on is the map's business, not the player's.
		// So its own box, which its shadow rays pass through, takes in the
		// wall tiles beside it (or round it), down to the floor.
		if (on_wall || in_wall) {
			l.half_x += float(c_tilesize);
			l.half_y += float(c_tilesize);
			l.z_min = std::min(l.z_min, Floor_under(t) - 1.0f);
		}
		lights.push_back(l);
	};
	// A chunk past the screen on every side, so lights just off it still
	// reach onto it.
	const int  start_cx    = (gwin->scrolltx / c_tiles_per_chunk - 1 + c_num_chunks) % c_num_chunks;
	const int  start_cy    = (gwin->scrollty / c_tiles_per_chunk - 1 + c_num_chunks) % c_num_chunks;
	const int  ncx         = gwin->get_width() / c_chunksize + 3;
	const int  ncy         = gwin->get_height() / c_chunksize + 3;
	const bool dungeon     = gwin->is_in_dungeon() != 0;
	const bool pitch_roofs = !frame_out.classic() && !dungeon;    // Roof slopes: not in Classic, not underground.
	// Windows, and lights that mean someone's home (not street lamps or
	// campfires), for lighting windows at night.
	std::vector<const Game_object*>             windows;
	std::vector<const Game_object*>             daylight_objs;     // Let daylight into rooms.
	int                                         tree_count = 0;    // Trees round the view.
	std::vector<const Game_object*>             sunlit;
	std::vector<std::array<float, 3>>           forest;    // Trees (crown's middle, ground).
	std::vector<const Game_object*>             magic_objs;
	std::vector<Actor*>                         enchanted;    // Actors: magic weapons, enchantments.
	std::vector<std::pair<float, Smoke_source>> smokes;       // Likewise.
	std::vector<std::pair<float, Breath>>       breaths;      // Likewise.
	std::vector<const Game_object*>             roofs;        // For drips after rain.
	// The cold (Britannia's seasons; without them, only over snow): homes
	// are heated (chimneys smoke more, windows glow), and breath shows.
	const bool seasons = Climate::active();
	// (Nor without them on ground that is always snow and ice, as Serpent
	// Isle's north: the more of it in view, the colder.)
	const float frozen  = seasons ? 0.0f : Frozen_ground(gwin);
	const float temp    = seasons                       ? Climate::get().now().temp
						  : frame_out.snow_cover > 0.3f ? -2.0f
														: 15.0f - 21.0f * std::clamp((frozen - 0.1f) / 0.4f, 0.0f, 1.0f);
	const float heating = seasons ? std::clamp((14.0f - temp) / 14.0f, 0.0f, 1.0f) : 0.0f;
	const float chill   = std::clamp((6.0f - temp) / 8.0f, 0.0f, 1.0f);
	const float mid_x   = gwin->get_width() * 0.5f;
	const float mid_y   = gwin->get_height() * 0.5f;

	// One pool of spill light per eight tiles across. Anchor the groups
	// to the world so scrolling never repositions them.
	struct Lava_pool {
		Point_light light{};
		int         count = 0;
	};

	std::map<std::pair<int, int>, Lava_pool> lava;
	std::vector<Point_light>                 home_lights;
	std::vector<std::pair<float, Leaf_fall>> leaf_trees;    // By distance from the middle.
	Hd_object_table&                         table = Hd_object_table::get();
	for (int j = 0; j < ncy; j++) {
		for (int i = 0; i < ncx; i++) {
			Map_chunk*      chunk       = gwin->map->get_chunk((start_cx + i) % c_num_chunks, (start_cy + j) % c_num_chunks);
			const bool      has_dungeon = chunk->has_dungeon();
			Object_iterator next(chunk->get_objects());
			Game_object*    obj;
			while ((obj = next.get_next()) != nullptr) {
				if (table.is_window(obj->get_shapenum(), obj->get_framenum())) {
					windows.push_back(obj);
				}
				if (!dungeon && table.is_daylight(obj->get_shapenum(), obj->get_framenum())) {
					daylight_objs.push_back(obj);
				}
				if (!dungeon && table.is_sunlit(obj->get_shapenum())) {
					sunlit.push_back(obj);
				}
				if (table.magic(obj->get_shapenum())) {
					magic_objs.push_back(obj);
				}
				if (table.is_gold(obj->get_shapenum())) {
					frame_out.gold++;
				}
				if (Actor* act = obj->as_actor()) {
					enchanted.push_back(act);
				}
				// (Changed from v0.2.1: roofs for drips and for their slopes (rooflighting.h); the birds that sit on them are
				// phase 5.)
				if (!dungeon && !has_dungeon && table.material(obj->get_shapenum()) == Gbuf::Roof
					&& obj->get_lift() < gwin->get_render_skip_lift()) {
					if (frame_out.wetness > 0.15f) {
						roofs.push_back(obj);
					}
					const Shape_info& info = obj->get_info();
					const int         fr   = obj->get_framenum();
					if (pitch_roofs && info.get_3d_xtiles(fr) == 4 && info.get_3d_ytiles(fr) == 4 && info.get_3d_height() == 1) {
						// (No raised land here: terrain raising is not part of this tier, so the land under it is 0.)
						int x, y;
						gwin->get_shape_location(obj, x, y);
						constexpr int inset = Roof_lighting::piece_size - 1;
						frame_out.roof_lighting.pieces.push_back(
								{x - inset, y - inset, 4 * (obj->get_lift() + 1), Roof_cover(obj->get_shapenum())});
					}
				}
				// Smoke from chimneys and fires, and from roofs over hearths.
				if (!dungeon && !has_dungeon
					&& (table.is_smoke(obj->get_shapenum()) || table.is_hearth(obj->get_shapenum())
						|| table.is_open_fire(obj->get_shapenum()))) {
					int x;
					int y;
					gwin->get_shape_location(obj, x, y);
					const Gbuf_stamp box = Object_stamp(obj, x, y);
					const float      cx  = (box.xa + box.xb) * 0.5f;
					const float      cy  = (box.ya + box.yb) * 0.5f;
					const int        top = gwin->get_render_skip_lift();
					Smoke_source     s{cx, cy, 0, 0};
					if (table.is_smoke(obj->get_shapenum()) || table.is_open_fire(obj->get_shapenum())) {
						// (Not one indoors, under a roof or a chimney hood with
						// roof round it: its smoke goes up the chimney.  The game's
						// roof test looks from 4 lifts above where it's given.)
						const bool fire   = table.is_open_fire(obj->get_shapenum());
						bool       roofed = false;
						for (int k = 0; k < 5; k++) {
							const float ox = k == 1 ? 10.0f : k == 2 ? -10.0f : 0.0f;
							const float oy = k == 3 ? 10.0f : k == 4 ? -10.0f : 0.0f;
							roofed         = roofed || Roofed(cx + ox, cy + oy, float(box.za));
						}
						if (obj->get_lift() < top && !roofed) {
							s.z      = float(box.zb);
							s.amount = fire ? 0.6f : 1.0f;    // (Fires: less.)
							if (!fire && seasons) {           // Chimneys: little in summer (cooking), a lot in winter.
								s.amount *= 0.3f + 1.15f * heating;
							}
						}
					} else {
						const int roof = Roof_lift(cx, cy, float(box.za));
						if (roof != 255 && roof < top) {
							s.z      = roof * 4.0f + 14.0f;    // Above the ridge.
							s.amount = 0.85f * (seasons ? 0.3f + 1.15f * heating : 1.0f);
						}
					}
					if (s.amount > 0) {
						const float sx = cx - s.z - mid_x;
						const float sy = cy - s.z - mid_y;
						smokes.push_back({sx * sx + sy * sy, s});
					}
				}
				// Autumn trees drop their leaves.  (Changed from f2fdb21: creatures
				// are not in the port yet.)
				if (!dungeon && !has_dungeon && table.material(obj->get_shapenum(), obj->get_framenum()) == Gbuf::Forest) {
					tree_count++;
					{
						int x;
						int y;
						gwin->get_shape_location(obj, x, y);
						const Gbuf_stamp   box = Object_stamp(obj, x, y);
						const Shape_frame* fr  = obj->get_shape();
						const float        sx  = x - fr->get_xleft() + 0.5f * fr->get_width();
						const float        sy  = y - fr->get_yabove() + 0.5f * fr->get_height();
						// (Wisps appear where they'll be seen.)
						if (sx > 40 && sy > 40 && sx < gwin->get_width() - 40 && sy < gwin->get_height() - 40) {
							forest.push_back({sx + box.zb, sy + box.zb, float(box.za)});
						}
					}
					const std::array<float, 4>& leaf = Autumn_of(obj->get_shape(), obj->get_shapenum(), obj->get_framenum());
					if (leaf[3] > 0) {
						int x;
						int y;
						gwin->get_shape_location(obj, x, y);
						const Gbuf_stamp   box = Object_stamp(obj, x, y);
						const Shape_frame* fr  = obj->get_shape();
						// The crown as drawn: the middle of the sprite, at the
						// top of the tree.
						const float sx  = x - fr->get_xleft() + 0.5f * fr->get_width();
						const float sy  = y - fr->get_yabove() + 0.45f * fr->get_height();
						const float rad = 0.3f * std::min(fr->get_width(), fr->get_height());
						leaf_trees.push_back({
								(sx - mid_x) * (sx - mid_x) + (sy - mid_y) * (sy - mid_y),
								{sx + box.zb, sy + box.zb, float(box.zb), rad, leaf[0], leaf[1], leaf[2], float(box.za)}
                        });
					}
				}
				if (table.is_fountain(obj->get_shapenum())) {
					int x;
					int y;
					gwin->get_shape_location(obj, x, y);
					const Gbuf_stamp            box = Object_stamp(obj, x, y);
					const std::array<float, 3>& w   = Water_of(obj->get_shape(), obj->get_shapenum(), obj->get_framenum());
					// The water surface is the top of the box (as the G-buffer
					// has it); screen spot + height = world position.
					const float z = float(box.zb);
					frame_out.fountains.push_back({x + w[0] + z, y + w[1] + z, z, w[2]});
				}
				const Hd_light* kind       = nullptr;
				const int       brightness = Light_brightness(obj, &kind);
				// Inside a dungeon only its own lights count, and outside
				// only those outside.
				if (brightness <= 0 || (has_dungeon && chunk->is_dungeon(obj->get_tx(), obj->get_ty()) != 0) != dungeon) {
					continue;
				}
				const Hd_light& k = kind ? *kind : Hd_object_table::default_light();
				if (table.material(obj->get_shapenum(), obj->get_framenum()) == Gbuf::Lava) {
					const Tile_coord t    = obj->get_tile();
					auto&            pool = lava[{t.tx / 8, t.ty / 8}];
					if (pool.count++ == 0) {
						pool.light = Light_for(k, brightness);
						// A broad emitter below the viewer, not a row of flames.
						pool.light.shadow = false;
						pool.light.radius += 24.0f;
					}
					int x, y;
					gwin->get_shape_location(obj, x, y);
					const auto box = Object_stamp(obj, x, y);
					pool.light.x += 0.5f * (box.xa + box.xb);
					pool.light.y += 0.5f * (box.ya + box.yb);
					pool.light.z += box.zb + 3.0f;
					continue;
				}
				add(obj, brightness, k, k.height);
				const int shape = obj->get_shapenum();
				if (table.sways(shape)) {
					Sway_light(lights.back(), obj, frame_out);
				}
				if (!Relit_data::get().is_street_light(shape)) {    // (Changed from f2fdb21: from hd_lights.txt.)
					home_lights.push_back(lights.back());
				}
			}
		}
	}
	// Windows a chunk further out too, while the Avatar's inside: by day a
	// window's light reaches 20 tiles into its room (lighting.frag), so one
	// well off the screen still lights the far end of a long hall on it.
	if (!dungeon && gwin->is_main_actor_inside() && frame_out.on(Light_frame::Fx_indoor)) {
		for (int j = -1; j <= ncy; j++) {
			for (int i = -1; i <= ncx; i++) {
				if (i >= 0 && j >= 0 && i < ncx && j < ncy) {
					continue;    // (Gone through above.)
				}
				Map_chunk* chunk = gwin->map->get_chunk(
						(start_cx + i + c_num_chunks) % c_num_chunks, (start_cy + j + c_num_chunks) % c_num_chunks);
				Object_iterator next(chunk->get_objects());
				Game_object*    obj;
				while ((obj = next.get_next()) != nullptr) {
					if (table.is_daylight(obj->get_shapenum(), obj->get_framenum())) {
						daylight_objs.push_back(obj);
					}
				}
			}
		}
	}
	// At night, a window glows when a light is lit near it, inside, and
	// spills a little warm light outside.
	static const bool            debug_windows = SDL_getenv("EXULT_DEBUG_WINDOWS") != nullptr;
	std::set<const Game_object*> now_lit;
	if (frame_out.hour >= frame_out.sunset() - 2.5f || frame_out.hour < frame_out.sunrise() + 1.0f) {
		for (const Game_object* win : windows) {
			int x;
			int y;
			gwin->get_shape_location(win, x, y);
			const Gbuf_stamp box = Object_stamp(win, x, y);
			const float      cx  = (box.xa + box.xb) * 0.5f;
			const float      cy  = (box.ya + box.yb) * 0.5f;
			bool             lit = std::any_of(home_lights.begin(), home_lights.end(), [&](const Point_light& l) {
                return std::hypot(l.x - cx, l.y - cy) < 56.0f && std::abs(l.z - (box.za + box.zb) * 0.5f) < 24.0f;
            });
			// On cold evenings and mornings most homes have their lamps
			// lit (the same windows each night; dark after bedtime), and
			// one with a fire going (its chimney smoking) always.
			if (!lit && heating > 0.3f && frame_out.hour >= 6.0f && frame_out.hour < 22.5f) {
				const Tile_coord wt = win->get_tile();
				const uint32     h  = (uint32(wt.tx) * 73856093u) ^ (uint32(wt.ty) * 19349663u) ^ (uint32(wt.tz) * 83492791u);
				lit = float(h % 1000) / 1000.0f < 0.8f * heating || std::any_of(smokes.begin(), smokes.end(), [&](const auto& e) {
						  return std::hypot(e.second.x - cx, e.second.y - cy) < 80.0f;
					  });
			}
			if (!lit) {
				continue;
			}
			now_lit.insert(win);
			// Out on the side that's open to the sky (the street): not in the
			// room, where the walls and roof kept it in while the window was
			// on the screen, and off the screen (where what's solid is only
			// roughly known) it lit the roof.  If that can't be told, out
			// from the face we see: south for east-west walls, east for
			// north-south ones.  (Walls count as roof in the game's test, so
			// look a few tiles out from the wall on each side.)
			const bool  faces_south = box.yb - box.ya <= box.xb - box.xa;
			const float storey      = float(box.za - (box.za - Terrain::get().under_object(win)) % 20);    // (Over the land.)
			bool        open[2]     = {false, false};    // North (west), south (east).
			for (int k = 0; k < 2; k++) {
				const float side = k == 0 ? -1.0f : 1.0f;
				for (const float dist : {14.0f, 22.0f}) {
					open[k] = open[k] || !Roofed(faces_south ? cx : cx + side * dist, faces_south ? cy + side * dist : cy, storey);
				}
			}
			const bool  back = open[0] && !open[1];    // Out to the north (west).
			Point_light l{};
			l.x = faces_south ? cx : back ? box.xa - 5.0f : box.xb + 5.0f;
			l.y = faces_south ? (back ? box.ya - 5.0f : box.yb + 5.0f) : cy;
			if (debug_windows) {
				const Tile_coord t = win->get_tile();
				std::cout << "[windows] glow of " << t.tx << " " << t.ty
						  << (faces_south ? " (east-west wall)" : " (north-south wall)") << " open "
						  << (faces_south ? "north " : "west ") << open[0] << (faces_south ? " south " : " east ") << open[1]
						  << ": out to the " << (back ? (faces_south ? "north" : "west") : (faces_south ? "south" : "east"))
						  << std::endl;
			}
			l.z       = box.za + 0.5f * (box.zb - box.za);
			l.radius  = 52.0f + 14.0f * heating;    // (Warmer and further on cold nights.)
			l.r       = 1.0f * 1.3f * (1.0f + 0.35f * heating);
			l.g       = 0.6f * 1.3f * (1.0f + 0.3f * heating);
			l.b       = 0.28f * 1.3f;
			l.flicker = 0.15f;
			l.half_x  = 0.5f * (box.xb - box.xa) + 1.0f;
			l.half_y  = 0.5f * (box.yb - box.ya) + 1.0f;
			l.z_min   = box.za - 1.0f;
			l.z_max   = box.zb + 2.0f;
			l.shadow  = false;    // (The roof over the wall hid it, on the screen.)
			lights.push_back(l);
		}
	}
	frame_out.lit_windows = int(now_lit.size()) * 1000 + int(windows.size());
	if (debug_windows && now_lit != lit_windows) {
		for (const Game_object* win : windows) {
			const Tile_coord t = win->get_tile();
			std::cout << "[windows] " << win->get_shapenum() << ":" << win->get_framenum() << " at " << t.tx << " " << t.ty << " "
					  << t.tz << (now_lit.count(win) ? " lit" : "") << std::endl;
		}
	}
	if (now_lit != lit_windows) {    // Their glass needs repainting.
		lit_windows = std::move(now_lit);
		gwin->set_all_dirty();
	}

	// Doorways between a room and the open air (open doors, archways), while
	// the Avatar's inside: a walkable tile with walls on both sides, roof on
	// one side and open sky on the other.  Light from outside spills in
	// through them (lighting.frag), and by day the sun may shine in.
	// (The doorways, in world tiles, are found again when the view's moved a
	// few tiles or the Avatar's floor changes, and twice a second for doors
	// opening.)
	struct Doorway {
		float tx, ty;    // Middle, in tiles.
		int   ix, iy;
		int   count;
	};

	static std::vector<Doorway> doorways;
	static int                  door_key[3] = {-1, -1, -1};
	static Uint64               door_time   = 0;
	frame_out.openings.clear();
	frame_out.sun_windows.clear();
	const bool inside_now = !dungeon && gwin->is_main_actor_inside() && frame_out.on(Light_frame::Fx_indoor);
	const int  lift_now   = av->get_lift();
	if (inside_now
		&& (std::abs(door_key[0] - gwin->get_scrolltx()) >= 3 || std::abs(door_key[1] - gwin->get_scrollty()) >= 3
			|| door_key[2] != lift_now || SDL_GetTicks() > door_time + 500)) {
		door_key[0] = gwin->get_scrolltx();
		door_key[1] = gwin->get_scrollty();
		door_key[2] = lift_now;
		door_time   = SDL_GetTicks();
		doorways.clear();
		const int lift = lift_now;
		const int tx0  = gwin->get_scrolltx() - 4;
		const int ty0  = gwin->get_scrollty() - 4;
		const int tw   = gwin->get_width() / c_tilesize + 8;
		const int th   = gwin->get_height() / c_tilesize + 8;
		// What each tile round about is (computed once): walkable, roofed.
		const int                gw = tw + 8;
		const int                gh = th + 8;
		std::vector<signed char> grid(size_t(gw * gh), -1);
		auto                     info = [&](int tx, int ty) -> int {
            const int i = tx - (tx0 - 4);
            const int j = ty - (ty0 - 4);
            if (i < 0 || j < 0 || i >= gw || j >= gh) {
                return 0;
            }
            signed char& v = grid[size_t(j) * gw + i];
            if (v < 0) {
                Map_chunk* c = gwin->get_map()->get_chunk(
                        ((tx + c_num_tiles) % c_num_tiles) / c_tiles_per_chunk,
                        ((ty + c_num_tiles) % c_num_tiles) / c_tiles_per_chunk);
                const int ctx = (tx + c_num_tiles) % c_tiles_per_chunk;
                const int cty = (ty + c_num_tiles) % c_tiles_per_chunk;
                const int b   = c->get_lowest_blocked(lift, ctx, cty);
                v = static_cast<signed char>(((b < 0 || b >= lift + 4) ? 1 : 0) | (c->is_roof(ctx, cty, lift) != 255 ? 2 : 0));
            }
            return v;
		};
		auto passable = [&](int tx, int ty) {
			return (info(tx, ty) & 1) != 0;
		};
		auto roofed = [&](int tx, int ty) {
			return (info(tx, ty) & 2) != 0;
		};

		struct Cand {
			int tx, ty, ix, iy;
		};

		std::vector<Cand> cands;
		for (int j = 0; j < th; j++) {
			for (int i = 0; i < tw; i++) {
				const int tx = tx0 + i;
				const int ty = ty0 + j;
				if (!passable(tx, ty)) {
					continue;
				}
				for (int axis = 0; axis < 2; axis++) {
					const int ax    = axis == 0 ? 1 : 0;    // Along the way through.
					const int ay    = axis == 0 ? 0 : 1;
					const int px    = ay;    // Along the wall.
					const int py    = ax;
					auto      flank = [&](int s) {
                        return !passable(tx + s * px, ty + s * py) || !passable(tx + 2 * s * px, ty + 2 * s * py);
					};
					if (!flank(1) || !flank(-1) || !passable(tx + ax, ty + ay) || !passable(tx - ax, ty - ay)) {
						continue;
					}
					int pos = 0;
					int neg = 0;
					for (int k = 1; k <= 3; k++) {
						pos += roofed(tx + k * ax, ty + k * ay);
						neg += roofed(tx - k * ax, ty - k * ay);
					}
					if (pos >= 2 && neg <= 1) {
						cands.push_back({tx, ty, ax, ay});
					} else if (neg >= 2 && pos <= 1) {
						cands.push_back({tx, ty, -ax, -ay});
					}
				}
			}
		}
		// Neighbouring tiles of the same doorway make one, wider.
		std::vector<bool> used(cands.size(), false);
		for (size_t a = 0; a < cands.size() && doorways.size() < 16; a++) {
			if (used[a]) {
				continue;
			}
			used[a]     = true;
			float sx    = cands[a].tx;
			float sy    = cands[a].ty;
			int   count = 1;
			for (size_t b = a + 1; b < cands.size(); b++) {
				if (!used[b] && cands[b].ix == cands[a].ix && cands[b].iy == cands[a].iy
					&& std::abs(cands[b].tx - cands[a].tx) + std::abs(cands[b].ty - cands[a].ty) <= 2) {
					used[b] = true;
					sx += cands[b].tx;
					sy += cands[b].ty;
					count++;
				}
			}
			doorways.push_back({sx / count, sy / count, cands[a].ix, cands[a].iy, count});
		}
	}
	if (!inside_now) {
		doorways.clear();
		door_key[0] = -1;
	}
	for (const Doorway& d : doorways) {
		Opening o;
		// Screen-relative world units, like lights: the tile's middle, at
		// the floor.
		o.x = (d.tx - gwin->get_scrolltx() + 0.5f) * c_tilesize - gwin->get_scrolltx_lo() + lift_now * 4.0f;
		o.y = (d.ty - gwin->get_scrollty() + 0.5f) * c_tilesize - gwin->get_scrollty_lo() + lift_now * 4.0f;
		// (Over the land there, as the lighting has heights: terrain.h.)
		o.z          = lift_now * 4.0f + Terrain::get().at_px((d.tx + 0.5f) * c_tilesize, (d.ty + 0.5f) * c_tilesize);
		o.in_x       = float(d.ix);
		o.in_y       = float(d.iy);
		o.half_width = 0.5f * c_tilesize * d.count;
		o.height     = 14.0f;
		frame_out.openings.push_back(o);
	}
	// Windows, too, let the daylight in (whatever their state; shut ones, a
	// little): each lights the room round it.  (Which side's inside: roofed
	// at the floor's level.)
	if (inside_now) {
		// (The floor as the lighting has it, over the land; the game's own
		// roof test without.)
		const float floor_z = 4.0f * lift_now + float(Terrain::get().under_object(av));

		// Those near enough the screen for their light to reach onto it (by
		// day 20 tiles, from up to a storey over the floor: lighting.frag),
		// the nearest first, as only so many openings are passed on.  (When
		// only those just off the screen were, a hall's far end went dark
		// as the window at its other end scrolled away.)
		struct Near_window {
			float              off;    // How far off the screen.
			const Game_object* win;
			Gbuf_stamp         box;
		};

		std::vector<Near_window> near_windows;
		for (const Game_object* win : daylight_objs) {
			int x;
			int y;
			gwin->get_shape_location(win, x, y);
			const Gbuf_stamp box = Object_stamp(win, x, y);
			if (box.zb < floor_z || box.za > floor_z + 24) {
				continue;    // Another storey.
			}
			const float sx = (box.xa + box.xb) * 0.5f - box.za;
			const float sy = (box.ya + box.yb) * 0.5f - box.za;
			const float off
					= std::hypot(std::max({0.0f, -sx, sx - gwin->get_width()}), std::max({0.0f, -sy, sy - gwin->get_height()}));
			if (off <= 160.0f + 24.0f) {
				near_windows.push_back({off, win, box});
			}
		}
		std::stable_sort(near_windows.begin(), near_windows.end(), [](const Near_window& a, const Near_window& b) {
			return a.off < b.off;
		});
		for (const Near_window& cand : near_windows) {
			if (Relit_openings_full(frame_out.openings)) {
				break;
			}
			const Game_object* win = cand.win;
			const Gbuf_stamp&  box = cand.box;
			const bool         ew  = box.xb - box.xa >= box.yb - box.ya;
			const float        cx  = (box.xa + box.xb) * 0.5f;
			const float        cy  = (box.ya + box.yb) * 0.5f;
			// (Looking for a roof from the sill up, for a high window: one
			// over ground raised outside, as a terrace up to its sill, would
			// have it as a roof over the floor, and the window between rooms.
			// The game's roof test looks from 4 lifts up.)
			const float sill    = std::max(floor_z, float(box.za) - 16.0f);
			int         in_side = 0;
			for (const int side : {-1, 1}) {
				const float px = ew ? cx : cx + side * 14.0f;
				const float py = ew ? cy + side * 14.0f : cy;
				if (Roofed(px, py, sill)) {
					in_side += side;
				}
			}
			if (in_side == 0) {
				continue;    // Roofed (or open) on both sides: between rooms.
			}
			Opening o;
			o.in_x       = ew ? 0.0f : float(in_side);
			o.in_y       = ew ? float(in_side) : 0.0f;
			o.x          = ew ? cx : (in_side > 0 ? float(box.xb) : float(box.xa));
			o.y          = ew ? (in_side > 0 ? float(box.yb) : float(box.ya)) : cy;
			o.z          = float(box.za);
			o.half_width = 0.5f * (ew ? box.xb - box.xa : box.yb - box.ya);
			o.height     = std::max(4.0f, float(box.zb - box.za));
			o.window     = true;
			o.let_in     = table.is_shut(win->get_shapenum(), win->get_framenum()) ? 0.3f : 1.0f;
			// (Shutters beside a window, a window in two pieces: once, and
			// shut if any piece is: relit_collect_core.cc.)
			Relit_add_window_opening(frame_out.openings, o);
		}
	}

	// Project each sunlit window into the room while inside. Keep the
	// three coloured pools for moonlight and the view from outside.
	struct Beam {
		float dir[3];
		float rgb[3];    // Through clear glass.
		bool  project = false;
	};

	Beam               beams[3];
	int                num_beams = 0;
	const Light_frame& lf        = Light_frame::get();
	const float        clouds    = (1.0f - 0.8f * lf.overcast) * (lf.rain > 0.05f ? 0.3f : 1.0f);
	{
		Beam& b = beams[num_beams];
		float elevation;
		// In the room the GPU already knows the sun colour and cloud cover.
		const float sunshine = lf.sun_direction(b.dir, elevation) * (inside_now ? 1.0f : clouds);
		const float k        = 2.4f * sunshine * smoothstep_f(0.2f, 0.3f, sunshine) * smoothstep_f(6.0f, 8.0f, elevation);
		if (k > 0.0f) {
			b.rgb[0] = b.rgb[1] = b.rgb[2] = k;
			b.project                      = inside_now;
			num_beams++;
		}
	}
	const Light_frame::Key_lights keys = lf.key_lights();
	for (int i = 0; i < 2 && lf.on(Light_frame::Fx_moons) && keys.night > 0; i++) {
		Beam& b = beams[num_beams];
		float elevation;
		lf.moon_direction(i, b.dir, elevation);
		lf.moon_light(i, b.rgb);
		const float bright = 0.2126f * b.rgb[0] + 0.7152f * b.rgb[1] + 0.0722f * b.rgb[2];
		// (About half lit and more; Felucca, the smaller, only near full.)
		const float k = 4.0f * keys.night * clouds * smoothstep_f(0.04f, 0.08f, bright) * smoothstep_f(8.0f, 14.0f, elevation);
		if (k > 0.0f) {
			for (float& c : b.rgb) {
				c *= k;
			}
			num_beams++;
		}
	}
	for (int bi = 0; bi < num_beams; bi++) {
		const float* sun = beams[bi].dir;
		for (const Game_object* win : sunlit) {
			int x;
			int y;
			gwin->get_shape_location(win, x, y);
			const Gbuf_stamp     box   = Object_stamp(win, x, y);
			const Glass_colours& glass = Glass_of(win);
			const bool           ew    = box.xb - box.xa >= box.yb - box.ya;    // Wall runs east-west.
			const float          len   = ew ? float(box.xb - box.xa) : float(box.yb - box.ya);
			const float          wz    = box.za + 0.55f * (box.zb - box.za);    // Middle of the glass.
			// The floor: the one the Avatar stands on if that's below the
			// window (the room the Avatar is in), else the window's storey.
			// (Heights over the land there: terrain.h.  A storey's 5 lifts over
			// the land the building stands on.)
			const int   land_w  = Terrain::get().under_object(win);
			const int   av_z    = 4 * av->get_lift() + Terrain::get().under_object(av);
			const float floor_z = av_z <= box.za ? float(av_z) : float(box.za - (box.za - land_w) % 20);
			// Which side of the wall is outside (open sky over the floor's
			// level) and which inside (roofed)?  The sun must be outside.
			const float cx      = (box.xa + box.xb) * 0.5f;
			const float cy      = (box.ya + box.yb) * 0.5f;
			const bool  ew_wall = box.xb - box.xa >= box.yb - box.ya;
			// (Walls count as roof in the game's test, so look a few tiles
			// out from the wall on each side.)
			// (From the sill up, as for the daylight above.)
			const float sill  = std::max(floor_z, float(box.za) - 16.0f);
			float       out_x = 0;
			float       out_y = 0;
			for (const float side : {-1.0f, 1.0f}) {
				bool open = false;
				for (const float dist : {14.0f, 22.0f}) {
					const float px = ew_wall ? cx : cx + side * dist;
					const float py = ew_wall ? cy + side * dist : cy;
					open           = open || !Roofed(px, py, sill);
				}
				if (open) {
					(ew_wall ? out_y : out_x) += side;
				}
			}
			const float sun_h  = std::hypot(sun[0], sun[1]);
			const float facing = (out_x * sun[0] + out_y * sun[1]) / std::max(sun_h, 0.01f);
			if ((out_x == 0 && out_y == 0) || facing < 0.2f) {
				if (SDL_getenv("EXULT_DEBUG_SUNBEAMS")) {
					std::cout << "window " << win->get_shapenum() << " at " << win->get_tile().tx << "," << win->get_tile().ty
							  << "," << win->get_tile().tz << (ew_wall ? " ew" : " ns") << ": outside " << out_x << "," << out_y
							  << " sun " << sun[0] << "," << sun[1] << std::endl;
				}
				continue;
			}
			if (beams[bi].project) {
				// Intersect the actual panes in the shaders. This also frees
				// three point-light slots per window for lamps and fires.
				Sun_window pane{};
				pane.x          = cx - out_x * 0.5f * (box.xb - box.xa);
				pane.y          = cy - out_y * 0.5f * (box.yb - box.ya);
				pane.sill       = float(box.za);
				pane.half_width = 0.5f * len;
				pane.out_x      = out_x;
				pane.out_y      = out_y;
				pane.height     = std::max(4.0f, float(box.zb - box.za));
				pane.strength   = smoothstep_f(0.20f, 0.50f, facing) * smoothstep_f(6.0f, 14.0f, keys.elevation);
				// Cull the projected extent from the head of the window down
				// to the floor, including the dust between them.
				const float top  = float(box.zb);
				const float fall = std::max(0.0f, top - floor_z) / std::max(sun[2], 0.1f);
				const float pad  = pane.half_width + 6.0f;
				const float x1   = pane.x - sun[0] * fall;
				const float y1   = pane.y - sun[1] * fall;
				if (std::max(pane.x, x1) - floor_z < -pad || std::min(pane.x, x1) - top > gwin->get_width() + pad
					|| std::max(pane.y, y1) - floor_z < -pad || std::min(pane.y, y1) - top > gwin->get_height() + pad) {
					continue;
				}
				// A shutter can be a separate object on the same tile.
				for (const Opening& o : frame_out.openings) {
					if (o.window && o.let_in < 1.0f && o.in_x == -out_x && o.in_y == -out_y && std::abs(o.x - pane.x) < 10
						&& std::abs(o.y - pane.y) < 10 && std::abs(o.z - pane.sill) < 8) {
						pane.strength = 0.0f;
						break;
					}
				}
				if (pane.strength > 0.0f) {
					std::memcpy(pane.glass, glass.panes, sizeof(pane.glass));
					frame_out.sun_windows.push_back(pane);
				}
				continue;
			}
			// The pools fall on the window's room's floor, found under the sill
			// just inside it (not the Avatar's: up on a dais they jumped as it
			// stepped on and off).  (Down through what stands there, to the
			// ground or the storey's floor.)
			const Tile_coord in_tile(
					gwin->screen_tile_x(int(std::floor(cx - out_x * 6.0f))),
					gwin->screen_tile_y(int(std::floor(cy - out_y * 6.0f))), std::max(0, (box.za - land_w) / 4));
			const float room_floor = Floor_under(in_tile);
			const float pool_z     = room_floor <= box.za ? room_floor : floor_z;
			const float drop       = (wz - pool_z) / std::max(sun[2], 0.2f);
			for (int p = 0; p < 3; p++) {
				// Screen parts run left to right or top to bottom, which is
				// west to east or north to south.
				const float t  = (p + 0.5f) / 3.0f;
				const float wx = ew ? box.xa + t * len : (box.xa + box.xb) * 0.5f;
				const float wy = ew ? (box.ya + box.yb) * 0.5f : box.ya + t * len;
				Point_light l{};
				l.x = wx - sun[0] * drop;
				l.y = wy - sun[1] * drop;
				l.z = pool_z + 9.0f;
				// (Only for windows in view: a pool off the screen is in a room
				// we can't see, and with no shadow, its light would come
				// through the walls of the rooms beside it.)
				const float psx = l.x - l.z;
				const float psy = l.y - l.z;
				if (psx < -4.0f || psy < -4.0f || psx > gwin->get_width() + 4.0f || psy > gwin->get_height() + 4.0f) {
					continue;
				}
				if (!Roofed(l.x, l.y, pool_z)) {
					if (SDL_getenv("EXULT_DEBUG_SUNBEAMS")) {
						std::cout << "window " << win->get_shapenum() << " at " << win->get_tx() << "," << win->get_ty()
								  << ": pool not under a roof" << std::endl;
					}
					continue;
				}
				l.radius = len / 3.0f + 12.0f;
				// Coloured, with a little white so even dark glass shows.
				l.r       = (0.8f * glass.rgb[p][0] + 0.2f) * beams[bi].rgb[0];
				l.g       = (0.8f * glass.rgb[p][1] + 0.2f) * beams[bi].rgb[1];
				l.b       = (0.8f * glass.rgb[p][2] + 0.2f) * beams[bi].rgb[2];
				l.flicker = 0;
				l.half_x  = 3;
				l.half_y  = 3;
				l.z_min   = l.z - 3;
				l.z_max   = l.z + 3;
				l.shadow  = false;
				if (SDL_getenv("EXULT_DEBUG_SUNBEAMS")) {
					std::cout << "window " << win->get_shapenum() << " at " << win->get_tx() << "," << win->get_ty() << ": pool "
							  << p << " at screen " << psx << "," << psy << " from light " << bi << " colour " << l.r << "," << l.g
							  << "," << l.b << std::endl;
				}
				lights.push_back(l);
			}
		}
	}

	// Magical things: a little coloured light (more for moongates and
	// fields), and motes drifting up from enchanted items and moongates.
	for (const Game_object* obj : magic_objs) {
		const Hd_magic* m = table.magic(obj->get_shapenum());
		int             x;
		int             y;
		gwin->get_shape_location(obj, x, y);
		const Gbuf_stamp box = Object_stamp(obj, x, y);
		Hd_light         kind;
		if (m->own) {
			const Sprite_glow& own = Glow_of(ShapeID(obj->get_shapenum(), obj->get_framenum()));
			kind.r                 = own.pixels > 0 ? own.r : 0.6f;
			kind.g                 = own.pixels > 0 ? own.g : 0.7f;
			kind.b                 = own.pixels > 0 ? own.b : 1.0f;
		} else {
			kind.r = std::pow(m->r, 2.2f);
			kind.g = std::pow(m->g, 2.2f);
			kind.b = std::pow(m->b, 2.2f);
		}
		kind.flicker         = m->style == Hd_magic::Energy ? 0.6f : 0.05f;
		const bool  item     = m->style == Hd_magic::Aura;
		const bool  portal   = m->style == Hd_magic::Portal || m->style == Hd_magic::Rift;
		const int   strength = item ? std::max(m->strength, 1) : m->strength + 1;
		const bool  hint     = item && m->strength == 0;    // (Reagents: a shop's shelves are full of them.)
		Point_light l        = Light_for(kind, strength);
		const float dim      = hint ? 0.12f : item ? 0.45f : portal ? 0.8f : 0.12f;
		l.r *= dim;
		l.g *= dim;
		l.b *= dim;
		l.x      = (box.xa + box.xb) * 0.5f;
		l.y      = (box.ya + box.yb) * 0.5f;
		l.z      = box.za + 0.5f * (box.zb - box.za) + 1.0f;
		l.half_x = 0.5f * (box.xb - box.xa) + 1.0f;
		l.half_y = 0.5f * (box.yb - box.ya) + 1.0f;
		l.z_min  = box.za - 1.0f;
		l.z_max  = box.zb + 2.0f;
		l.shadow = !hint;    // (Leaving the shadows to the lamps.)
		// The ordinary light pass already emitted the configured light
		// for a gate or energy field. Don't spend another shadow slot
		// on an identical box or let the current sprite frame retint it.
		const Hd_light* configured = nullptr;
		if (Light_brightness(obj, &configured) <= 0) {
			lights.push_back(l);
		}
		if (m->style == Hd_magic::Sleep) {
			// Its sprite consists of sparse points with empty space
			// between them. Hang the haze in that space, above the floor.
			const float spread = 0.5f * std::max(box.xb - box.xa, box.yb - box.ya);
			frame_out.motes.push_back({l.x, l.y, l.z, spread, kind.r, kind.g, kind.b, Magic_motes::Sleep});
		} else if (item) {
			frame_out.motes.push_back(
					{l.x, l.y, float(box.zb), hint ? 1.0f : 3.0f, kind.r, kind.g, kind.b,
					 hint ? Magic_motes::Reagent : Magic_motes::Item});
		} else if (m->style == Hd_magic::Portal) {
			// Project the middle of the vertical plane. The shader undoes
			// the perspective shear along the long axis of its footprint.
			const bool      along_x = box.xb - box.xa >= box.yb - box.ya;
			const float     spread  = 0.5f * std::max(box.xb - box.xa, box.yb - box.ya);
			const Hd_light& tint    = configured && configured->r >= 0 ? *configured : kind;
			frame_out.motes.push_back(
					{l.x, l.y, 0.5f * (box.za + box.zb), spread, tint.r, tint.g, tint.b,
					 along_x ? Magic_motes::Gate_x : Magic_motes::Gate_y});
		}
	}

	frame_out.trees = tree_count;
	// Deep woods: dozens of trees round about (a town has a handful).
#ifdef RELIT_CAPTURE_SHIM
	frame_out.woods = smoothstep_f(35.0f, 70.0f, float(tree_count));    // (Test build: no easing over frames.)
#else
	frame_out.woods += (smoothstep_f(35.0f, 70.0f, float(tree_count)) - frame_out.woods) * 0.04f;
#endif
	std::sort(leaf_trees.begin(), leaf_trees.end(), [](const auto& a, const auto& b) {
		return a.first < b.first;
	});
	for (size_t i = 0; i < leaf_trees.size() && i < 24 && frame_out.on(Light_frame::Fx_wind); i++) {
		frame_out.leaves.push_back(leaf_trees[i].second);
	}
	// Smoke: nearest the middle first, one source per house.
	// (Changed from f2fdb21: stable_sort; wisps are not in phase 1.)
	std::stable_sort(smokes.begin(), smokes.end(), [](const auto& a, const auto& b) {
		return a.first < b.first;
	});
	for (const auto& [d, s] : smokes) {
		bool close_by = false;
		for (const Smoke_source& o : frame_out.smokes) {
			close_by = close_by || (std::abs(o.x - s.x) < 20 && std::abs(o.y - s.y) < 20);
		}
		if (!close_by && frame_out.smokes.size() < 16 && frame_out.on(Light_frame::Fx_smoke)) {
			frame_out.smokes.push_back(s);
		}
	}

	// A will-o'-the-wisp now and then in the woods: it fades in among the
	// trees, drifts and bobs for a while, lighting the leaves round it,
	// then fades away.  More often at night.
	struct Wisp_state {
		bool   alive = false;
		float  x = 0, y = 0, ground = 0;    // World pixels (not screen-relative).
		float  seed = 0;
		Uint64 born = 0, next = 0;
		float  life = 0;
	};

	static Wisp_state ws;
	static uint32     rng      = 0x9e3779b9u;
	auto              random01 = [&]() {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return (rng & 0xffffff) / float(0x1000000);
	};
	const Uint64 wisp_now     = SDL_GetTicks();
	const float  wisp_world_x = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
	const float  wisp_world_y = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
	const bool   night        = frame_out.hour < frame_out.sunrise() + 1.5f || frame_out.hour > frame_out.sunset() - 2.0f;
	if (!frame_out.on(Light_frame::Fx_wildlife)) {
		ws.alive = false;
	}
	if (!ws.alive && wisp_now >= ws.next && forest.size() >= 10 && !dungeon && frame_out.on(Light_frame::Fx_wildlife)) {
		const auto& tree = forest[size_t(random01() * forest.size()) % forest.size()];
		const float a    = random01() * 6.2832f;
		ws               = {true,
							tree[0] + std::cos(a) * 12 + wisp_world_x,
							tree[1] + std::sin(a) * 12 + wisp_world_y,
							tree[2],
							random01(),
							wisp_now,
							0,
							9.0f + 5.0f * random01()};
	}
	if (ws.alive) {
		const float t = (wisp_now - ws.born) / 1000.0f;
		if (t > ws.life) {
			ws.alive = false;
			ws.next  = wisp_now + Uint64(1000 * (night ? 6 + 10 * random01() : 25 + 30 * random01()));
		} else {
			const float s = ws.seed * 40;
			const float alpha
					= std::min(t / 1.5f, 1.0f) * std::min((ws.life - t) / 2.5f, 1.0f) * (0.85f + 0.15f * std::sin(t * 7.0f + s));
			Wisp w;
			w.x = ws.x - wisp_world_x + std::sin(t * 0.45f + s) * 10 + t * 1.2f;
			w.y = ws.y - wisp_world_y + std::cos(t * 0.33f + s) * 8;
			// It rises out of the ground as it appears, and drifts up a little
			// as it goes.
			const float rise = 1.0f - std::exp(-t / 1.2f);
			w.z              = ws.ground + 2.0f + 9.0f * rise + 2.5f * std::sin(t * 0.9f + s) * rise + 1.0f * std::sin(t * 2.3f)
				  + std::max(0.0f, t - (ws.life - 2.5f)) * 2.0f;
			w.alpha = std::max(alpha, 0.0f);
			frame_out.wisps.push_back(w);
			Hd_light kind;
			kind.r          = 0.35f;
			kind.g          = 0.85f;
			kind.b          = 0.7f;
			kind.flicker    = 0.1f;
			Point_light l   = Light_for(kind, 4);
			const float dim = w.alpha * (night ? 1.0f : 0.5f);
			l.r *= dim;
			l.g *= dim;
			l.b *= dim;
			l.x      = w.x;
			l.y      = w.y;
			l.z      = w.z;
			l.half_x = 0;
			l.half_y = 0;
			l.z_min  = w.z;
			l.z_max  = w.z;
			lights.push_back(l);
			frame_out.motes.push_back({w.x, w.y, w.z - 2.0f, 4.0f, 0.3f * w.alpha, 0.8f * w.alpha, 0.65f * w.alpha});
		}
	}
	// People, as capsules for their shadows: where they are, how wide and how
	// tall they're drawn.  (Changed from f2fdb21: position, radius and height
	// only, standing still on dry ground; footprints, breath, wading, dust,
	// carpets, wakes, birds, creatures and impacts are not in phase 1.)
	{
		{
			const Uint64 snow_now = SDL_GetTicks();
			const float  snow_wx  = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
			const float  snow_wy  = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
			// The snow's footprints: round the view, filling in; gone when the
			// snow thaws.
			if ((frame_out.snow_cover > 0.3f || Frozen_ground(gwin) > 0.02f) && !dungeon
				&& frame_out.on(Light_frame::Fx_footsteps)) {
				snow_prints.follow(frame_out.print_map, int(snow_wx), int(snow_wy), gwin->get_width(), gwin->get_height());
				snow_prints.fade(frame_out.print_map, snow_now);
			} else if (!frame_out.print_map.empty()) {
				frame_out.print_map.clear();
				snow_prints.placed = false;
			}
		}
#ifdef RELIT_CAPTURE_SHIM
		// (Test build: not by address, which changes from run to run.)
		std::sort(enchanted.begin(), enchanted.end(), [](Actor* a, Actor* b) {
			const Tile_coord ta = a->get_tile();
			const Tile_coord tb = b->get_tile();
			return std::make_tuple(a->get_npc_num(), ta.tx, ta.ty, ta.tz, a->get_shapenum(), a)
				   < std::make_tuple(b->get_npc_num(), tb.tx, tb.ty, tb.tz, b->get_shapenum(), b);
		});
#else
		std::sort(enchanted.begin(), enchanted.end());
#endif
		enchanted.erase(std::unique(enchanted.begin(), enchanted.end()), enchanted.end());
		for (Actor* act : enchanted) {
			// (Not a swarm of insects: a cloud of specks cast a figure's
			// shadow, as tall as the sprite is drawn.)
			if (act->get_flag(Obj_flags::invisible) || act->is_dead() || table.is_swarm(act->get_shapenum())) {
				continue;
			}
			int x;
			int y;
			gwin->get_shape_location(act, x, y);
			const Gbuf_stamp box = Object_stamp(act, x, y);
			Walker           w;
			w.x      = (box.xa + box.xb) * 0.5f;
			w.y      = (box.ya + box.yb) * 0.5f;
			w.z      = float(box.za);
			w.radius = std::max(2.5f, 0.3f * std::max(box.xb - box.xa, box.yb - box.ya));
			// How tall they are drawn (for their shadows): the sprite above the feet.
			const Shape_frame* fr = act->get_shape();
			w.height              = fr ? float(std::max(fr->get_yabove() - 3, 0)) : float(box.zb - box.za);
			// What they're standing in.
			const bool steps = frame_out.on(Light_frame::Fx_footsteps);
			w.ground         = Walker::Dry;
			bool snow_ground = false;    // (Snow in the ground's own art.)
			bool paving      = false;
			if (steps && act->get_lift() == 0) {
				const Tile_coord t     = act->get_tile();
				Map_chunk*       chunk = gwin->get_map()->get_chunk(t.tx / c_tiles_per_chunk, t.ty / c_tiles_per_chunk);
				const ShapeID    flat  = chunk->get_flat(t.tx % c_tiles_per_chunk, t.ty % c_tiles_per_chunk);
				if (!flat.is_invalid()) {
					const Gbuf::Material m = table.material(flat.get_shapenum(), flat.get_framenum());
					w.ground               = m == Gbuf::Swamp                                   ? Walker::Swamp
											 : (m == Gbuf::Water || flat.get_info().is_water()) ? Walker::Water
											 : m == Gbuf::Sand || m == Gbuf::Track              ? Walker::Dusty
																								: Walker::Dry;
					snow_ground            = m == Gbuf::Snow;
					paving                 = m == Gbuf::Solid || m == Gbuf::Polished;
				}
			}
			// How they're moving, smoothed (they step from tile to tile).
			const Uint64 now_ms = SDL_GetTicks();
			Walk_track&  tr     = walk_tracks[act];
			const float  ax     = w.x + float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
			const float  ay     = w.y + float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
			// A teleport or a map wrap is not a stride at the destination.
			if (tr.seen == 0 || now_ms - tr.seen > 500 || std::abs(ax - tr.x) > 3 * c_tilesize
				|| std::abs(ay - tr.y) > 3 * c_tilesize) {
				tr = {ax, ay, 0, 0, ax, ay, 1, now_ms};
			}
			const float dt = std::max((now_ms - tr.seen) / 1000.0f, 0.001f);
			// The head follows the feet smoothly across tile steps. The tail
			// follows more slowly, so the wake bends and settles after a stop.
			// Both are reset by the teleport check above. Independent of dust.
			// (Britannia Relit #15 and the mist trails, v0.3.0 and v0.3.2.)
			if (dungeon && frame_out.on(Light_frame::Fx_mist) && (act == av || act->is_in_party()) && act->get_lift() < 3) {
				auto&     m   = tr.mist;
				const int map = gwin->get_map()->get_num();
				if (tr.mist_map != map) {
					tr.mist_map = map;
					m           = {ax, ay, ax, ay};
				} else if (now_ms > tr.seen) {
					const float head = 1.0f - std::exp(-dt * 16.0f);
					const float tail = 1.0f - std::exp(-dt * 1.65f);
					m.x += (ax - m.x) * head;
					m.y += (ay - m.y) * head;
					m.tail_x += (m.x - m.tail_x) * tail;
					m.tail_y += (m.y - m.tail_y) * tail;
				}
				if (std::hypot(m.x - m.tail_x, m.y - m.tail_y) > 0.5f) {
					frame_out.mist_trails.push_back(m);
				}
			} else {
				tr.mist_map = -1;
			}
			if (now_ms > tr.seen) {
				const float k = std::min(dt * 6.0f, 1.0f);
				tr.vx += (std::clamp((ax - tr.x) / dt, -60.0f, 60.0f) - tr.vx) * k;
				tr.vy += (std::clamp((ay - tr.y) / dt, -60.0f, 60.0f) - tr.vy) * k;
			}
			tr.x    = ax;
			tr.y    = ay;
			tr.seen = now_ms;
			w.vx    = steps ? tr.vx : 0;
			w.vy    = steps ? tr.vy : 0;
			frame_out.walkers.push_back(w);
			// Their breath in the cold, outdoors (not the undead and such): a puff every few seconds, quicker running, not
			// quite even.
			const Monster_info* minf = act->get_info().get_monster_info();
			if (steps && chill > 0 && !dungeon && !(minf && minf->cant_bleed())) {
#ifdef RELIT_CAPTURE_SHIM
				// (Test build: not by address, which changes from run to run; the reference's shim does the same.)
				const uint32 who = uint32(act->get_npc_num() * 2654435761u + unsigned(act->get_shapenum()));
#else
				const uint32 who = uint32(reinterpret_cast<uintptr_t>(act) >> 4);
#endif
				const uint32 h = Hash32(uint32(now_ms) ^ who);
				if (tr.next_breath == 0) {    // (Just come into view: not all at once.)
					tr.next_breath = now_ms + h % 3000;
				} else if (now_ms >= tr.next_breath) {
					const float sp     = std::hypot(tr.vx, tr.vy);
					const float period = sp < 5 ? 3.2f : std::max(1.3f, 2.6f - sp * 0.02f);
					tr.next_breath     = now_ms + Uint64(1000 * period * (0.85f + 0.3f * float(h % 1000) / 1000.0f));
					if (!Roofed(w.x, w.y, float(box.za))) {
						static const float dirs[8][2] = {
								{    0,    -1},
                                { 0.7f, -0.7f},
                                {    1,     0},
                                { 0.7f,  0.7f},
                                {    0,     1},
                                {-0.7f,  0.7f},
                                {   -1,     0},
                                {-0.7f, -0.7f}
                        };
						const int   dir = act->get_dir_facing() & 7;
						Breath_puff p;
						p.dx     = dirs[dir][0];
						p.dy     = dirs[dir][1];
						p.x      = ax + p.dx * w.radius * 0.6f;
						p.y      = ay + p.dy * w.radius * 0.6f;
						p.z      = box.za + 0.82f * (box.zb - box.za);
						p.amount = chill * (sp > 45 ? 1.15f : 1.0f);
						p.seed   = float(h % 997);
						p.born   = now_ms;
						breath_puffs.push_back(p);
					}
				}
			}
			// Footsteps in sand and dirt, a stride apart (they kick up dust),
			// and in snow, a pace apart (they leave prints).
			const bool snowy = steps && (frame_out.snow_cover > 0.3f || snow_ground) && !dungeon && act->get_lift() == 0
							   && (w.ground == Walker::Dry || w.ground == Walker::Dusty);
			// Only send steps on paving while puddles can form. The shader
			// checks the hollow under the foot and masks the wave to water.
			const bool wet_street = paving && w.ground == Walker::Dry && !dungeon && frame_out.wetness > 0.4f
									&& frame_out.on(Light_frame::Fx_wet);
			const bool  leave_step = w.ground == Walker::Dusty || snowy || wet_street;
			const float dx         = ax - tr.print_x;
			const float dy         = ay - tr.print_y;
			const float pace       = snowy ? 9.0f : 6.5f;
			if (leave_step && dx * dx + dy * dy > pace * pace) {
				const float sp = std::sqrt(tr.vx * tr.vx + tr.vy * tr.vy);
				const float a  = sp > 1 ? std::atan2(tr.vy, tr.vx) : std::atan2(dy, dx);
				if (snowy) {
					Snow_prints::press(frame_out.print_map, ax, ay, a, tr.side);
				} else if (!wet_street || !Roofed(w.x, w.y, w.z)) {
					print_records.push_back({ax, ay, a, tr.side, now_ms, wet_street});
				}
				tr.side    = -tr.side;
				tr.print_x = ax;
				tr.print_y = ay;
				if (print_records.size() > 400) {
					print_records.pop_front();
				}
			} else if (!leave_step) {
				tr.print_x = ax;
				tr.print_y = ay;
			}
		}
	}
	// Breath: the puffs still in the air, those nearest the middle.
	{
		const Uint64 now_ms = SDL_GetTicks();
		const float  wx     = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
		const float  wy     = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
		while (!breath_puffs.empty() && now_ms - breath_puffs.front().born > breath_life_ms) {
			breath_puffs.pop_front();
		}
		for (const Breath_puff& p : breath_puffs) {
			Breath b;
			b.x      = p.x - wx;
			b.y      = p.y - wy;
			b.z      = p.z;
			b.seed   = p.seed;
			b.dx     = p.dx;
			b.dy     = p.dy;
			b.age    = float(now_ms - p.born) / 1000.0f;
			b.amount = p.amount;
			breaths.push_back({(b.x - b.z - mid_x) * (b.x - b.z - mid_x) + (b.y - b.z - mid_y) * (b.y - b.z - mid_y), b});
		}
		std::sort(breaths.begin(), breaths.end(), [](const auto& a, const auto& b) {
			return a.first < b.first;
		});
		for (const auto& [d, b] : breaths) {
			if (frame_out.breaths.size() < 24) {
				frame_out.breaths.push_back(b);
			}
		}
	}
	// The dust settles in a few seconds; the newest steps in view go to the shader.
	{
		const Uint64 now_ms = SDL_GetTicks();
		const float  wx     = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
		const float  wy     = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
		// Keep the newest steps in view first. The shaders can stop
		// looking as soon as the age exceeds each effect's lifetime.
		if (!frame_out.on(Light_frame::Fx_footsteps)) {
			print_records.clear();
		}
		while (!print_records.empty() && now_ms - print_records.front().when > 6000) {
			print_records.pop_front();
		}
		const float vw = float(gwin->get_width());
		const float vh = float(gwin->get_height());
		for (auto it = print_records.rbegin(); it != print_records.rend() && frame_out.footprints.size() < 64; ++it) {
			if (it->paving && (now_ms - it->when > 1150 || frame_out.wetness <= 0.4f || !frame_out.on(Light_frame::Fx_wet))) {
				continue;
			}
			const float sx = it->x - wx;
			const float sy = it->y - wy;
			if (sx < -16 || sy < -16 || sx > vw + 16 || sy > vh + 16) {
				continue;
			}
			frame_out.footprints.push_back({sx, sy, it->angle, it->side, (now_ms - it->when) / 1000.0f});
		}
	}
	// Blows struck in the last second: sparks, blood, and a flash of light.  (A body's fall may be due a moment later.)
	{
		const Uint64 now_ms = SDL_GetTicks();
		const float  wx     = float(gwin->get_scrolltx() * c_tilesize + gwin->get_scrolltx_lo());
		const float  wy     = float(gwin->get_scrollty() * c_tilesize + gwin->get_scrollty_lo());
		auto         since  = [&](Uint64 when) {
            return Sint64(now_ms) - Sint64(when);
		};
		impact_records.erase(
				std::remove_if(
						impact_records.begin(), impact_records.end(),
						[&](const Impact_record& r) {
							return since(r.when) > 1000;
						}),
				impact_records.end());
		scorch_records.erase(
				std::remove_if(
						scorch_records.begin(), scorch_records.end(),
						[&](const Scorch_record& r) {
							return since(r.when) > Sint64(scorch_life_ms);
						}),
				scorch_records.end());
		if (frame_out.on(Light_frame::Fx_smoke)) {    // (Sparks and flashes are with smoke and fire.)
			// (The newest first, so a burst of blows keeps the latest.)
			int shown = 0;
			for (auto it = impact_records.rbegin(); it != impact_records.rend() && shown < 8; ++it) {
				const Impact_record& r = *it;
				if (since(r.when) < 0) {
					continue;    // Not yet.
				}
				Impact m;
				m.x     = r.x - wx;
				m.y     = r.y - wy;
				m.z     = r.z;
				m.age   = since(r.when) / 1000.0f;
				m.kind  = r.kind;
				m.heavy = r.heavy;
				m.dir   = r.dir;
				frame_out.impacts.push_back(m);
				shown++;

				// The flash: bright off armour, from fire, lightning and magic; dull where it wounds.
				struct Flash {
					float r, g, b, strength, life;
				};

				static const Flash flashes[] = {
						{ 1.0f, 0.85f, 0.55f,  1.2f, 0.25f}, // glance
						{ 1.0f,  0.6f, 0.35f, 0.35f, 0.18f}, // blood
						{ 1.0f,  0.9f,  0.7f,  0.5f,  0.2f}, // bone
						{ 1.0f,  0.5f, 0.15f,  1.8f, 0.45f}, // fire
						{0.55f, 0.75f,  1.0f,  2.2f, 0.22f}, // shock
						{0.75f, 0.45f,  1.0f,  1.6f,  0.4f}, // magic
						{    0,     0,     0,     0,     0}, // thud
				};
				const Flash& f = flashes[r.kind < Impact::scorch ? r.kind : 0];
				if (f.strength <= 0 || m.age >= f.life) {
					continue;
				}
				Hd_light kind;
				kind.r          = f.r;
				kind.g          = f.g;
				kind.b          = f.b;
				kind.flicker    = 0;
				Point_light l   = Light_for(kind, r.heavy ? 4 : 3);
				const float dim = (1.0f - m.age / f.life) * f.strength * (r.heavy ? 1.5f : 1.0f);
				l.r *= dim;
				l.g *= dim;
				l.b *= dim;
				l.x      = m.x + 3.0f;
				l.y      = m.y + 3.0f;
				l.z      = m.z;
				l.half_x = 0;
				l.half_y = 0;
				l.z_min  = m.z;
				l.z_max  = m.z;
				lights.insert(lights.begin(), l);    // (Shadowed: it's close.)
			}
			// Scorched ground, the newest first; a glow in it while it's fresh.
			for (auto it = scorch_records.rbegin(); it != scorch_records.rend(); ++it) {
				const Scorch_record& r = *it;
				Impact               m;
				m.x      = r.x - wx;
				m.y      = r.y - wy;
				m.z      = r.z;
				m.age    = since(r.when) / 1000.0f;
				m.kind   = Impact::scorch;
				m.radius = r.radius;
				if (std::abs(m.x - gwin->get_width() * 0.5f) > gwin->get_width() + 2 * r.radius
					|| std::abs(m.y - gwin->get_height() * 0.5f) > gwin->get_height() + 2 * r.radius) {
					continue;    // (Far off the view.)
				}
				frame_out.impacts.push_back(m);
				if (m.age < 6.0f) {
					Hd_light kind;
					kind.r          = 1.0f;
					kind.g          = 0.42f;
					kind.b          = 0.12f;
					kind.flicker    = 0.5f;
					Point_light l   = Light_for(kind, 2);
					const float dim = 0.5f * (1.0f - m.age / 6.0f) * (1.0f - m.age / 6.0f);
					l.r *= dim;
					l.g *= dim;
					l.b *= dim;
					l.x      = m.x + 3.0f;
					l.y      = m.y + 3.0f;
					l.z      = m.z + 2.0f;
					l.half_x = 0;
					l.half_y = 0;
					l.z_min  = m.z;
					l.z_max  = m.z + 2.0f;
					lights.push_back(l);
				}
			}
		}
	}
	// Water dripping off the eaves after rain: from points along the
	// lower edges (south and east) of roofs, nearest the middle first.
	frame_out.drips.clear();
	{
		std::vector<std::pair<float, Drip>> drips;
		for (const Game_object* roof : roofs) {
			int x;
			int y;
			gwin->get_shape_location(roof, x, y);
			const Gbuf_stamp box = Object_stamp(roof, x, y);
			const Tile_coord t   = roof->get_tile();
			for (int k = 0; k < 1; k++) {
				const uint32 h  = uint32(t.tx * 73856093) ^ uint32(t.ty * 19349663) ^ uint32(k * 83492791);
				const float  u  = (h % 1000) / 1000.0f;
				const bool   se = (h >> 10) & 1;    // South edge or east edge.
				Drip         d;
				d.x     = se ? box.xa + u * (box.xb - box.xa) : float(box.xb) + 0.5f;
				d.y     = se ? float(box.yb) + 0.5f : box.ya + u * (box.yb - box.ya);
				d.z     = float(box.za);
				d.phase = ((h >> 12) % 1000) / 1000.0f;
				if (d.z < 6 || Roofed(d.x + 2, d.y + 2, 0)) {
					continue;    // Too low, or it'd fall onto another roof.
				}
				const float sx = d.x - d.z - mid_x;
				const float sy = d.y - d.z - mid_y;
				drips.push_back({sx * sx + sy * sy, d});
			}
		}
		std::sort(drips.begin(), drips.end(), [](const auto& a, const auto& b) {
			return a.first < b.first;
		});
		for (size_t i = 0; i < drips.size() && i < 32 && frame_out.on(Light_frame::Fx_wet); i++) {
			frame_out.drips.push_back(drips[i].second);
		}
	}
	// In caves by day, daylight comes down through cracks in the rock here
	// and there, lighting a patch of floor.
	const float crack_from = frame_out.sunrise() + 2.0f;
	const float crack_to   = frame_out.sunset() - 2.5f;
	if (dungeon && frame_out.hour > crack_from && frame_out.hour < crack_to) {
		const float day = std::min({1.0f, (frame_out.hour - crack_from) / 1.5f, (crack_to - frame_out.hour) / 1.5f});
		for (int j = 0; j < ncy; j++) {
			for (int i = 0; i < ncx; i++) {
				const int    ccx   = (start_cx + i) % c_num_chunks;
				const int    ccy   = (start_cy + j) % c_num_chunks;
				Map_chunk*   chunk = gwin->map->get_chunk(ccx, ccy);
				const uint32 h     = uint32(ccx * 2654435761u) ^ uint32(ccy * 40503u + 0x9e37u);
				if (!chunk->has_dungeon() || h % 100 > 22) {
					continue;
				}
				const int tx = int((h >> 8) % c_tiles_per_chunk);
				const int ty = int((h >> 12) % c_tiles_per_chunk);
				if (!chunk->is_dungeon(tx, ty)) {
					continue;
				}
				const ShapeID flat = chunk->get_flat(tx, ty);
				if (flat.is_invalid()
					|| Relit_data::get().is_rock(flat.get_shapenum())) {    // (Changed from f2fdb21: from hd_lights.txt.)
					continue;                                               // Solid rock (black).
				}
				// Screen-relative world position of the tile's middle.
				const float wx
						= ((ccx * c_tiles_per_chunk + tx - gwin->get_scrolltx() + c_num_tiles) % c_num_tiles) * float(c_tilesize)
						  - gwin->get_scrolltx_lo() + 4.0f;
				const float wy
						= ((ccy * c_tiles_per_chunk + ty - gwin->get_scrollty() + c_num_tiles) % c_num_tiles) * float(c_tilesize)
						  - gwin->get_scrollty_lo() + 4.0f;
				Hd_light kind;
				kind.r        = 1.0f;
				kind.g        = 0.92f;
				kind.b        = 0.78f;
				kind.flicker  = 0;
				Point_light l = Light_for(kind, 2);
				l.r *= 0.9f * day;
				l.g *= 0.9f * day;
				l.b *= 0.9f * day;
				l.x      = wx;
				l.y      = wy;
				l.z      = 10.0f;
				l.half_x = 0;
				l.half_y = 0;
				l.z_min  = 10.0f;
				l.z_max  = 10.0f;
				lights.push_back(l);
			}
		}
	}

	// Actors wielding magic weapons: the weapon's light, at hand height,
	// and motes.  Actors under an enchantment: motes of its colour.
	for (Actor* act : enchanted) {
		int x;
		int y;
		gwin->get_shape_location(act, x, y);
		const Gbuf_stamp box = Object_stamp(act, x, y);
		const float      cx  = (box.xa + box.xb) * 0.5f;
		const float      cy  = (box.ya + box.yb) * 0.5f;
		// (Only what's in hand; get_effective_weapon_shape() needs a weapon.)
		const Game_object* held = act->get_readied(lhand);
		const int          wpn  = held && act->get_casting_mode() != Actor::show_casting_frames ? held->get_shapenum() : -1;
		const Hd_magic*    m    = wpn > 0 ? table.magic(wpn) : nullptr;
		if (m && m->style == Hd_magic::Aura && act->get_flag(Obj_flags::invisible) == 0) {
			Hd_light kind;
			kind.r        = std::pow(m->own ? 0.7f : m->r, 2.2f);
			kind.g        = std::pow(m->own ? 0.8f : m->g, 2.2f);
			kind.b        = std::pow(m->own ? 1.0f : m->b, 2.2f);
			kind.flicker  = 0.05f;
			Point_light l = Light_for(kind, m->strength);
			l.r *= 0.4f;
			l.g *= 0.4f;
			l.b *= 0.4f;
			l.x      = cx + 4.0f;
			l.y      = cy + 4.0f;
			l.z      = box.za + 0.55f * (box.zb - box.za);
			l.half_x = 0.5f * (box.xb - box.xa) + 1.0f;
			l.half_y = 0.5f * (box.yb - box.ya) + 1.0f;
			l.z_min  = box.za - 1.0f;
			l.z_max  = box.zb + 2.0f;
			lights.push_back(l);
			frame_out.motes.push_back({l.x, l.y, l.z, 3.0f, kind.r, kind.g, kind.b});
		}
		if (table.is_dragon(act->get_shapenum()) && !act->is_dead()) {
			Dragon_fire_of(act, box, x, y, lights, frame_out);
		}
		const float hue = enchantment_hue(act);
		if (hue >= 0 && !act->get_flag(Obj_flags::invisible)) {
			// The colour hue_colour() in the shaders gives.
			float rgb[3];
			for (int i = 0; i < 3; i++) {
				const float c = std::clamp(
						std::abs(
								std::fmod(
										hue
												+ (i == 0   ? 0.0f
												   : i == 1 ? 2.0f / 3
															: 1.0f / 3),
										1.0f)
										* 6
								- 3)
								- 1,
						0.0f, 1.0f);
				rgb[i] = std::pow(0.4f + 0.6f * c, 2.2f);
			}
			frame_out.motes.push_back({cx, cy, float(box.za), 8.5f, rgb[0], rgb[1], rgb[2], Magic_motes::Enchantment});
		}
	}

	// Effects: explosions, fireballs, spells.
	gwin->get_effects()->for_each_effect([&](const Special_effect& effect) {
		ShapeID sprite;
		int     x;
		int     y;
		int     lift;
		if (!effect.get_sprite_location(sprite, x, y, lift)) {
			return;
		}
		const Hd_light*    set  = Hd_object_table::get().sprite_light(sprite.get_shapenum());
		const Sprite_glow& glow = Glow_of(sprite);
		const float brightness  = set && set->brightness >= 0 ? set->brightness : std::min(8.0f, std::sqrt(float(glow.pixels)) / 4);
		if (brightness < 0.75f || (!set && glow.pixels == 0)) {
			return;
		}
		Hd_light kind;
		kind.r        = set && set->r >= 0 ? set->r : glow.r;
		kind.g        = set && set->r >= 0 ? set->g : glow.g;
		kind.b        = set && set->r >= 0 ? set->b : glow.b;
		kind.flicker  = set && set->flicker >= 0 ? set->flicker : (kind.r > 1.3f * kind.b ? 0.5f : 0.0f);
		Point_light l = Light_for(kind, int(std::floor(brightness + 0.5f)));
		// Effects are brief and fierce.
		l.r *= 1.5f;
		l.g *= 1.5f;
		l.b *= 1.5f;
		// Effect sprites are drawn flat over their spot, not raised by their height, so put the light above the frame's
		// middle as seen on screen, as high as the frame is half tall: its pool of light then centres under the fire, and
		// it lights walls from up in the fire.
		const Shape_frame* frame = sprite.get_shape();
		const float        cx    = x + (frame ? (frame->get_xright() - frame->get_xleft()) * 0.5f : 0);
		const float        cy    = y + (frame ? (frame->get_ybelow() - frame->get_yabove()) * 0.5f : 0);
		// (On the land there: terrain.h.)
		const float base = 4.0f * lift
						   + Terrain::get().at_px(
								   cx + 4.0f * lift + float(gwin->get_view_px()), cy + 4.0f * lift + float(gwin->get_view_py()));
		l.z = base + std::max(8.0f, frame ? frame->get_height() * 0.5f : 0);
		l.x = cx + base;
		l.y = cy + base;
		lights.push_back(l);
		// Spells give off motes of their colour.
		if (Hd_object_table::get().is_spell_sprite(sprite.get_shapenum())) {
			const float spread = frame ? 0.3f * std::max(frame->get_width(), frame->get_height()) : 6.0f;
			frame_out.motes.push_back({l.x, l.y, base, spread, kind.r, kind.g, kind.b, Magic_motes::Spell});
		}
	});
	// Lights carried by the party shine from about hand height, and a
	// little more strongly: a torch in hand lights the way.
	Actor*    party[9];
	const int cnt = gwin->get_party(party, 1);
	for (int i = 0; i < cnt; i++) {
		// (Not one away from the map, holding a torch still: its position is invalid, chunk 255, and a chunk that
		// does not exist is what the light's wall and ceiling tests would look in.)
		if (party[i]->get_light_source() > 0 && !party[i]->is_pos_invalid()) {
			add(party[i], party[i]->get_light_source() + 1, Hd_object_table::default_light(), 0.7f, true);
		}
	}
	for (auto& entry : lava) {
		auto&        pool = entry.second;
		Point_light& l    = pool.light;
		const float  area = std::min(1.0f, std::sqrt(pool.count / 8.0f));
		l.x /= pool.count;
		l.y /= pool.count;
		l.z /= pool.count;
		l.r *= area;
		l.g *= area;
		l.b *= area;
		lights.push_back(l);
	}
	// The screen projection is (x-z,y-z), so a sphere of radius r
	// projects at most sqrt(2)*r along either axis. Keep a margin for
	// reflections, the air around a lamp and soft shadow sampling.
	lights.erase(
			std::remove_if(
					lights.begin(), lights.end(),
					[&](const Point_light& l) {
						const float reach = 1.415f * l.radius + 32.0f;
						const float x     = l.x - l.z;
						const float y     = l.y - l.z;
						return x < -reach || y < -reach || x > gwin->get_width() + reach || y > gwin->get_height() + reach;
					}),
			lights.end());
	// Nearest first: those cast shadows, and the renderer may drop the rest.
	// (Those that cast none come after the rest, so the lamps and fires
	// keep their shadows: a fire indoors without its shadow lights up the
	// roof and the street.)
	int ax;
	int ay;
	gwin->get_shape_location(av, ax, ay);
	Relit_sort_lights(lights, ax, ay);
}
