/*
 *  relit_stamp.cc - What painting records in the Relit G-buffer (the stamp of an object)
 *
 *  Copyright (C) 2026  Britannia Relit (the code adopted from f2fdb21 gamerend.cc, GPL-2.0-or-later)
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

#include "relit_stamp.h"

#include "actors.h"
#include "barge.h"
#include "chunks.h"
#include "gamemap.h"
#include "gamerend.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "ignore_unused_variable_warning.h"
#include "objiter.h"
#include "relit/hdlights.h"
#include "relit/lightrender.h"
#include "relit/relief/paving.h"
#include "relit/relief/table.h"
#include "relit_data.h"
#include "relit_shim.h"
#include "relit_terrain.h"
#include "shapeid.h"
#include "shapeinf.h"
#include "treelayer.h"
#include "vgafile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

#include "relit/relief/ground-relief.h"
#ifdef RELIT_CAPTURE_SHIM
#	define SDL_GetTicks Relit_shim::ticks    // (Test build: the lighting reads a held clock.)
#endif
#include <utility>

int Light_brightness(const Game_object* obj, const Hd_light** kind) {
	const int frame = obj->get_framenum();
	if (Relit_data::get().is_unlit(obj->get_shapenum())) {    // (Changed from f2fdb21: hd_lights.txt 'unlit'.)
		if (kind) {
			*kind = nullptr;
		}
		return 0;
	}
	const Hd_light* k = Hd_object_table::get().light(obj->get_shapenum(), frame);
	if (kind) {
		*kind = k;
	}
	if (k && k->brightness >= 0) {
		return k->brightness;
	}
	return std::max(obj->get_info().get_object_light(frame), 0);
}

/*
 *  Floors and carpets: thin building pieces, laid edge to edge.
 */
static bool Is_floor_piece(const Shape_info& info) {
	return info.get_shape_class() == Shape_info::building && info.get_3d_height() <= 1;
}

/*
 *  Where floor pieces have their tops on each tile of a chunk: a bit per
 *  lift (0-15).  Made again when a few seconds old.
 */
struct Chunk_floors {
	std::array<uint16, size_t(c_tiles_per_chunk) * c_tiles_per_chunk> tops{};
	Uint64                                                            made = 0;
};

// Cave walls only join other cave walls. A platform or doorway at the
// same lift must not close off a cave mouth. (Britannia Relit v0.3.2.)
template <bool cave>
static const Chunk_floors& Floors_of(int cx, int cy, Uint64 now) {
	static std::map<int, Chunk_floors> cache;
	const int                          key = cy * c_num_chunks + cx;
	auto                               it  = cache.find(key);
	if (it != cache.end() && now - it->second.made < 3000) {
		return it->second;
	}
	if (cache.size() > 800) {
		cache.clear();
	}
	Chunk_floors& f = cache[key];
	f.tops.fill(0);
	f.made        = now;
	Game_map* map = Game_window::get_instance()->get_map();
	// (Pieces are kept in the chunk of their south-east tile and reach west
	// and north from it, so those in the chunks east and south, too.)
	for (int dy = 0; dy <= 1; dy++) {
		for (int dx = 0; dx <= 1; dx++) {
			Map_chunk* chunk = map->get_chunk((cx + dx) % c_num_chunks, (cy + dy) % c_num_chunks);
			if (!chunk) {
				continue;
			}
			Object_iterator next(chunk->get_objects());
			Game_object*    obj;
			while ((obj = next.get_next()) != nullptr) {
				const Shape_info& info = obj->get_info();
				const int         top  = obj->get_lift() + info.get_3d_height();
				if (obj->as_actor() || top > 15) {
					continue;
				}
				const int frame = obj->get_framenum();
				if constexpr (cave) {
					if (info.is_door() || Hd_object_table::get().material(obj->get_shapenum(), frame) != Gbuf::Cave) {
						continue;
					}
				} else if (!Is_floor_piece(info)) {
					continue;
				}
				const int ex    = dx * c_tiles_per_chunk + obj->get_tx();
				const int ey    = dy * c_tiles_per_chunk + obj->get_ty();
				const int sx    = ex - info.get_3d_xtiles(frame) + 1;
				const int sy    = ey - info.get_3d_ytiles(frame) + 1;
				for (int ty = std::max(sy, 0); ty <= std::min(ey, c_tiles_per_chunk - 1); ty++) {
					for (int tx = std::max(sx, 0); tx <= std::min(ex, c_tiles_per_chunk - 1); tx++) {
						f.tops[size_t(ty) * c_tiles_per_chunk + tx] |= uint16(1u << top);
					}
				}
			}
		}
	}
	return f;
}

// Is a floor piece's top at lift 'top' on the tile (absolute)?
static bool Floor_top_at(int tx, int ty, int top, Uint64 now, bool cave) {
	tx                    = (tx + c_num_tiles) % c_num_tiles;
	ty                    = (ty + c_num_tiles) % c_num_tiles;
	const int           cx = tx / c_tiles_per_chunk, cy = ty / c_tiles_per_chunk;
	const Chunk_floors& f = cave ? Floors_of<true>(cx, cy, now) : Floors_of<false>(cx, cy, now);
	return f.tops[size_t(ty % c_tiles_per_chunk) * c_tiles_per_chunk + tx % c_tiles_per_chunk] & (1u << top);
}

/*
 *  Where the pieces of mountain ranges ('joined' in hd_lights.txt) stand on
 *  each tile of a chunk: a bit per lift they fill (0-15).  Made again when
 *  a few seconds old.
 */
static const Chunk_floors& Ranges_of(int cx, int cy, Uint64 now) {
	static std::map<int, Chunk_floors> cache;
	const int                          key = cy * c_num_chunks + cx;
	auto                               it  = cache.find(key);
	if (it != cache.end() && now - it->second.made < 3000) {
		return it->second;
	}
	if (cache.size() > 800) {
		cache.clear();
	}
	Chunk_floors& f = cache[key];
	f.tops.fill(0);
	f.made                 = now;
	Game_map*        map   = Game_window::get_instance()->get_map();
	Hd_object_table& table = Hd_object_table::get();
	// (Pieces are kept in the chunk of their south-east tile and reach west
	// and north from it, so those in the chunks east and south, too.)
	for (int dy = 0; dy <= 1; dy++) {
		for (int dx = 0; dx <= 1; dx++) {
			Map_chunk* chunk = map->get_chunk((cx + dx) % c_num_chunks, (cy + dy) % c_num_chunks);
			if (!chunk) {
				continue;
			}
			Object_iterator next(chunk->get_objects());
			Game_object*    obj;
			while ((obj = next.get_next()) != nullptr) {
				const Shape_info& info = obj->get_info();
				const int         lift = obj->get_lift();
				const int         top  = std::min(lift + info.get_3d_height(), 16);
				if (obj->as_actor() || lift > 15 || top <= lift || !table.is_joined(obj->get_shapenum())) {
					continue;
				}
				// (A tall piece is drawn a lift higher, its top level with the
				// shallow caps beside it (Object_stamp): it fills that lift too.)
				const int  reach = std::min(info.get_3d_height() > 1 ? top + 1 : top, 16);
				const auto bits  = uint16(((1u << reach) - 1) & ~((1u << lift) - 1));
				const int  frame = obj->get_framenum();
				const int  ex    = dx * c_tiles_per_chunk + obj->get_tx();
				const int  ey    = dy * c_tiles_per_chunk + obj->get_ty();
				const int  sx    = ex - info.get_3d_xtiles(frame) + 1;
				const int  sy    = ey - info.get_3d_ytiles(frame) + 1;
				for (int ty = std::max(sy, 0); ty <= std::min(ey, c_tiles_per_chunk - 1); ty++) {
					for (int tx = std::max(sx, 0); tx <= std::min(ex, c_tiles_per_chunk - 1); tx++) {
						f.tops[size_t(ty) * c_tiles_per_chunk + tx] |= bits;
					}
				}
			}
		}
	}
	return f;
}

// Does a piece of a mountain range fill the tile (absolute) at 'lift'?
static bool Range_at(int tx, int ty, int lift, Uint64 now) {
	tx                    = (tx + c_num_tiles) % c_num_tiles;
	ty                    = (ty + c_num_tiles) % c_num_tiles;
	const Chunk_floors& f = Ranges_of(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk, now);
	return f.tops[size_t(ty % c_tiles_per_chunk) * c_tiles_per_chunk + tx % c_tiles_per_chunk] & (1u << lift);
}

/*
 *  The lifts a mountain's slope ('slope' in hd_lights.txt) fills on a tile
 *  (absolute), a bit each, or 0: none stands there.  Kept by chunk, made
 *  again when a few seconds old.
 */
uint16 Slope_at(int tx, int ty, Uint64 now) {
	Hd_object_table& table = Hd_object_table::get();
	if (!table.has_slopes()) {
		return 0;
	}
	tx = (tx + c_num_tiles) % c_num_tiles;
	ty = (ty + c_num_tiles) % c_num_tiles;
	static std::map<int, Chunk_floors> cache;
	const int                          cx  = tx / c_tiles_per_chunk;
	const int                          cy  = ty / c_tiles_per_chunk;
	const int                          key = cy * c_num_chunks + cx;
	auto                               it  = cache.find(key);
	if (it == cache.end() || now - it->second.made >= 3000) {
		if (cache.size() > 800) {
			cache.clear();
		}
		Chunk_floors& f = cache[key];
		f.tops.fill(0);
		f.made        = now;
		Game_map* map = Game_window::get_instance()->get_map();
		// (Kept in the chunk of their south-east tile: as Ranges_of.)
		for (int dy = 0; dy <= 1; dy++) {
			for (int dx = 0; dx <= 1; dx++) {
				Map_chunk* chunk = map->get_chunk((cx + dx) % c_num_chunks, (cy + dy) % c_num_chunks);
				if (!chunk) {
					continue;
				}
				Object_iterator next(chunk->get_objects());
				Game_object*    obj;
				while ((obj = next.get_next()) != nullptr) {
					const int frame = obj->get_framenum();
					const int lift  = obj->get_lift();
					if (obj->as_actor() || lift > 15 || table.slope(obj->get_shapenum(), frame) == 0) {
						continue;
					}
					const Shape_info& info = obj->get_info();
					const int         top  = std::min(lift + info.get_3d_height(), 16);
					const auto        bits = uint16(((1u << top) - 1) & ~((1u << lift) - 1));
					const int         ex   = dx * c_tiles_per_chunk + obj->get_tx();
					const int         ey   = dy * c_tiles_per_chunk + obj->get_ty();
					const int         sx   = ex - info.get_3d_xtiles(frame) + 1;
					const int         sy   = ey - info.get_3d_ytiles(frame) + 1;
					for (int y = std::max(sy, 0); y <= std::min(ey, c_tiles_per_chunk - 1); y++) {
						for (int x = std::max(sx, 0); x <= std::min(ex, c_tiles_per_chunk - 1); x++) {
							f.tops[size_t(y) * c_tiles_per_chunk + x] |= bits;
						}
					}
				}
			}
		}
		it = cache.find(key);
	}
	return it->second.tops[size_t(ty % c_tiles_per_chunk) * c_tiles_per_chunk + tx % c_tiles_per_chunk];
}

/*
 *  A flying carpet aloft (the barge being steered, up off the ground), or
 *  none.  (Only the carpet leaves the ground: ships and carts keep to it,
 *  as Barge_object::okay_to_rotate takes it too.)
 */
const Barge_object* Carpet_aloft() {
	const Barge_object* b = Game_window::get_instance()->get_moving_barge();
	return b && b->get_lift() > 0 ? b : nullptr;
}

/*
 *  The waves in a flying carpet's cloth: how far they've rolled (radians),
 *  and how much it's flying (0 hovering, 1 under way; eased, so they don't
 *  jump as it sets off or stops).  Slowly while it hovers, faster as it
 *  flies.
 */
static std::pair<float, float> Carpet_waves(const Barge_object* b) {
	static Uint64 last  = 0;
	static float  phase = 0;
	static float  pace  = 0;
	const Uint64  now   = SDL_GetTicks();
	if (now != last) {
		const float dt = last ? std::min(float(now - last) / 1000.0f, 0.1f) : 0.0f;
		pace += ((b->is_moving() ? 1.0f : 0.0f) - pace) * std::min(dt * 2.0f, 1.0f);
		// (A wave rolls back at 10 units a second hovering, 34 flying.)
		phase = std::fmod(phase + dt * (2.2f + 5.4f * pace), 6.2831853f * 1000.0f);
		last  = now;
	}
	return {phase, pace};
}

/*
 *  The ground's material at a tile: water, swamp, or other (Solid where
 *  there's nothing, or in a dungeon).
 */
static Gbuf::Material Flat_kind(int tx, int ty) {
	tx               = (tx + c_num_tiles) % c_num_tiles;
	ty               = (ty + c_num_tiles) % c_num_tiles;
	const int  lx    = tx % c_tiles_per_chunk;
	const int  ly    = ty % c_tiles_per_chunk;
	Map_chunk* chunk = Game_window::get_instance()->get_map()->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
	if (!chunk || (chunk->has_dungeon() && chunk->is_dungeon(lx, ly))) {
		return Gbuf::Solid;
	}
	const ShapeID flat = chunk->get_flat(lx, ly);
	if (flat.is_invalid()) {
		return Gbuf::Solid;
	}
	const Gbuf::Material m = Hd_object_table::get().material(flat.get_shapenum(), flat.get_framenum());
	return m == Gbuf::Swamp ? Gbuf::Swamp : flat.get_info().is_water() || m == Gbuf::Water ? Gbuf::Water : m;
}

// A flat piece of water (a swamp's bubbles, say) lying in a swamp: more of
// the ground round it is bog than water.  (Taken for water, it showed as a
// square of open water in the bog.)
static bool In_swamp(const Game_object* obj, int xtiles, int ytiles) {
	const Tile_coord t     = obj->get_tile();
	int              swamp = 0;
	int              water = 0;
	for (int ty = t.ty - ytiles; ty <= t.ty + 1; ty++) {
		for (int tx = t.tx - xtiles; tx <= t.tx + 1; tx++) {
			const Gbuf::Material m = Flat_kind(tx, ty);
			swamp += m == Gbuf::Swamp ? 1 : 0;
			water += m == Gbuf::Water ? 1 : 0;
		}
	}
	return swamp > water;
}

/*
 *  Relief (terrain.h): how high the land is under a box (world units).
 *  People stand on it where their middle is; other things rest on the
 *  lowest corner under them, so none is lit floating over a slope (a
 *  little of the uphill side is in the ground instead).
 */
int Ground_under(const Gbuf_stamp& s, bool middle) {
	Terrain& terrain = Terrain::get();
	if (!terrain.active() || s.mode != Gbuf_stamp::Box) {
		return 0;
	}
	// (The box's X and Y are the world's, from the view's corner.)
	const Game_window* gwin = Game_window::get_instance();
	const int          wx   = gwin->get_view_px();
	const int          wy   = gwin->get_view_py();
	if (middle) {
		return int(std::lround(terrain.at_px(0.5f * float(s.xa + s.xb) + float(wx), 0.5f * float(s.ya + s.yb) + float(wy))));
	}
	return int(std::lround(terrain.lowest_px(s.xa + wx, s.ya + wy, s.xb + wx, s.yb + wy)));
}

// 'on_land': lit as standing on the land there (terrain.h).  Not the flat
// pieces of ground painted with the flats: those slope with it, as they're
// given the land's lie a pixel at a time (Paint_terrain_relief).
Gbuf_stamp Object_stamp(const Game_object* obj, int x, int y, bool on_land) {
	const Shape_info& info  = obj->get_info();
	const int         frame = obj->get_framenum();
	const bool        actor = obj->as_actor() != nullptr;
	// A patch of the ground (a snowdrift): the game gives it a box a lift
	// tall, but it's the ground there, no higher.  (As a box each stood out
	// as a square slab, with sides and a shadow.)
	const bool patch  = !actor && obj->get_lift() == 0 && Hd_object_table::get().is_patch(obj->get_shapenum(), obj->get_framenum());
	const int  height = patch ? 0 : info.get_3d_height();
	Gbuf_stamp s      = Gbuf_stamp::object_box(
            x, y, obj->get_lift(), info.get_3d_xtiles(frame), info.get_3d_ytiles(frame), height, actor ? Gbuf::Actor : 0);
	s.material = actor ? Gbuf::Person : Hd_object_table::get().material(obj->get_shapenum(), obj->get_framenum());
	// The raised flagstones share the polished material with wooden
	// floors. Only their top faces join the stone floor relief pass.
	// (Britannia Relit v0.3.2; changed from it: 'flagstone' rows, not shape numbers.)
	if (!actor && s.material == Gbuf::Polished && Hd_object_table::get().is_flagstone(obj->get_shapenum())) {
		s.material |= Gbuf::Mapped;
	}
	// (Lit as lower than its box: its art is lower and more open.)
	if (const int lifts = actor ? -1 : Hd_object_table::get().lit_height(obj->get_shapenum()); lifts >= 0) {
		s.zb = std::min(s.zb, s.za + 4 * lifts);
	}
	// Flat water pieces (ships also have the water flag, but aren't flat).
	// (Unless they're pieces of swamp, or lie in one.)  Swamp pieces lie in
	// the ground, as the bog's flats do: not floating, as a ship's.
	const bool flat = !actor && height == 0;
	if (flat && info.is_water() && s.material != Gbuf::Swamp
		&& In_swamp(obj, info.get_3d_xtiles(frame), info.get_3d_ytiles(frame))) {
		s.material = Gbuf::Swamp;
	}
	if (flat && info.is_water() && s.material != Gbuf::Swamp) {
		s.material = Gbuf::Water;
	} else if (flat && (patch || s.material == Gbuf::Swamp || s.material == Gbuf::Snow)) {
		// (Britannia Relit v0.3.2, #14: a patch is the ground, so the cave mist and pools run on across it.)
		s.flags |= Gbuf::Ground;
	} else if (!actor && (info.is_water() || obj->as_barge() || Game_window::get_instance()->get_render()->is_ship_part(obj))) {
		s.flags |= Gbuf::Floating;    // A ship (they float).
	}
	if (!actor && Hd_object_table::get().is_bare(obj->get_shapenum())) {
		s.flags |= Gbuf::Bare;
	}
	if (!actor && info.is_door()) {
		s.flags |= Gbuf::Door;
	}
	switch (s.material) {
	case Gbuf::Lava:
	case Gbuf::Swamp:    // Lies flat in the ground.
		s.bevel = 0;
		break;
	case Gbuf::Water:    // Pieces of shore, ground: flat (a bevel creased the
	case Gbuf::Sand:     // ground along their edges).
	case Gbuf::Track:
	case Gbuf::Grass:
		s.bevel = info.get_3d_height() == 0 ? 0.0f : 2.5f;
		break;
	case Gbuf::Snow:    // Floes and drifts lie flat; snow mountains are rounded, as rock.
		if (height == 0) {
			s.bevel = 0;
			break;
		}
		[[fallthrough]];
	case Gbuf::Forest:
	case Gbuf::Organic:
	case Gbuf::Stone:
	case Gbuf::Person:    // Rounded all over.
		s.bevel = std::max(0.75f * std::max({s.xb - s.xa, s.yb - s.ya, s.zb - s.za}), 4.0f);
		// (Not the big flat pieces mountains are laid with: each a dome,
		// they showed as a grid of lumps; the art's relief shades them.)
		// (Level all over their top, as roofs are: where two meet, the thin
		// strip of one's side showed as a line.)
		// (But a mound of snow by itself is a low dome: flat-topped, it
		// was a slab lying on the snowfield.)
		if (!actor && !(s.material == Gbuf::Snow && !Hd_object_table::get().is_joined(obj->get_shapenum()))
			&& info.get_3d_xtiles(frame) >= 4 && info.get_3d_ytiles(frame) >= 4 && info.get_3d_height() <= 1) {
			s.bevel    = 0;
			s.snap_top = s.zb - s.za + 1;
		}
		break;
	case Gbuf::Roof:    // Roofs only show their tops; this hides the seams
						// where the pieces meet.
		s.bevel    = 3;
		s.snap_top = s.zb - s.za + 1;
		break;
	default:
		s.bevel = 2.5f;
		// Art that begins so far below where its box's top would be drawn
		// that none of that top shows is of a thing that much lower than the
		// box says (a bridge's rail along the span: the same shape as the
		// rail down its steps, drawn lower).  With the box, the art's own top
		// was all taken for the thing's side, and the rounded edge lit along
		// its far side, a bright line there.  Lit as that low: its top where
		// the art has it, the edge along the top's near side, as the others'.
		if (!actor && info.get_3d_height() > 1) {
			if (const Shape_frame* shape = obj->get_shape()) {
				const int top_rows = 8 * info.get_3d_ytiles(frame);
				const int short_by = top_rows + 4 * info.get_3d_height() - 1 - shape->get_yabove();
				if (short_by >= top_rows - 2) {
					s.zb = std::max(s.zb - short_by, s.za + 4);
				}
			}
		}
		break;
	}
	// The crown extends well beyond the tree's footprint. Measure its
	// reach from the frame, so it curves the same way on the wind sheet
	// and when painted directly. Leave flat forest tiles alone.
	// (Britannia Relit v0.3.2; changed from it: the giant tree's boughs, which it named by shape number, are not
	// ported, and the shop signs, street boards and posts are the 'relief sign' rows of hd_lights.txt.)
	if (s.material == Gbuf::Forest && height > 1) {
		if (const Shape_frame* art = obj->get_shape()) {
			s.profile = Gbuf_stamp::Crown;
			s.bevel   = std::max(4.0f, 0.5f * (art->get_xleft() + art->get_yabove()));
		}
	} else if (s.material == Gbuf::Solid) {
		// Both games use the same shop signs, street boards and posts: a post is a thin cylinder, a board a vertical
		// plane even where it sticks out beyond the post's tile.
		const auto profile = relit::relief_rows().value(relit::Relief_family::Sign, obj->get_shapenum(), frame);
		if (profile == Gbuf_stamp::Post || profile == Gbuf_stamp::Thin_post) {
			s.profile = Gbuf_stamp::Profile(profile);
		} else if (profile == Gbuf_stamp::Board_east || profile == Gbuf_stamp::Board_south) {
			if (const Shape_frame* art = obj->get_shape()) {
				s.profile = Gbuf_stamp::Profile(profile);
				s.board_height
						= uint8(std::clamp(profile == Gbuf_stamp::Board_east ? art->get_xleft() : art->get_yabove(), 1, 255));
			}
		}
	}
	// Mountain ranges include tall, narrow pieces as well as flat ones.
	// Their box sides are joins, not exposed edges: let the art's relief
	// describe the rock without rounding each piece into a separate lump.
	if (!actor && Hd_object_table::get().is_joined(obj->get_shapenum())) {
		// The shallow cap sits on the tall edge's collision box and is
		// itself one lift thick. Align the edge with that visible cap;
		// otherwise contact shadows still draw a line along their join.
		if (info.get_3d_height() > 1) {
			s.zb += 4;
		}
		s.bevel    = 0;
		s.snap_top = s.zb - s.za + 1;
		// Where the range ends to the east or south, though, that side is
		// its rock face, drawn sloping down to the ground: lit level with
		// the top, it shone in full sun right up to the shadow it cast at
		// its foot.  (Hidden behind the next piece where the range goes on.)
		const Tile_coord t   = obj->get_tile();
		const int        top = std::min(obj->get_lift() + info.get_3d_height(), 16) - 1;
		const Uint64     now = SDL_GetTicks();
		// (Its side is the range's edge where most of it is open: a big
		// piece over a cave's mouth, open beside the doors for a couple of
		// its tiles, was rounded off its whole length, a dark line down the
		// rock.)
		if (top >= 0) {
			const int ys    = info.get_3d_ytiles(frame);
			const int xs    = info.get_3d_xtiles(frame);
			int       east  = 0;
			int       south = 0;
			for (int i = 0; i < ys; i++) {
				east += Range_at(t.tx + 1, t.ty - i, top, now) ? 0 : 1;
			}
			for (int i = 0; i < xs; i++) {
				south += Range_at(t.tx - i, t.ty + 1, top, now) ? 0 : 1;
			}
			s.shoulder_east  = 2 * east > ys;
			s.shoulder_south = 2 * south > xs;
		}
	}
	// A piece that's a mountain's side, drawn sloping from the range's top
	// down to the ground (Serpent Isle's snow mountains): lit as that slope.
	// (As a block, level with the top, the range was a slab with a sheer
	// edge, and its shadow a block's.)
	if (const uint8 way = actor ? 0 : Hd_object_table::get().slope(obj->get_shapenum(), frame); way != 0) {
		s.ramp      = way;
		s.ramp_rise = 4 * info.get_3d_height();
		// (Its box's corner is its south-east tile's, on the ground.)
		const Tile_coord t = obj->get_tile();
		s.ramp_ox          = (t.tx + 1) * c_tilesize - s.xb + (s.za - 4 * obj->get_lift());
		s.ramp_oy          = (t.ty + 1) * c_tilesize - s.yb + (s.za - 4 * obj->get_lift());
	}
	if (actor && obj->as_actor()->is_in_party()) {
		s.material |= Gbuf::Party;
	}
	if (!actor && Hd_object_table::get().is_dusted(obj->get_shapenum())) {
		s.material |= Gbuf::Dusted;
	}
	if (!actor && Hd_object_table::get().is_laden(obj->get_shapenum())) {
		s.material |= Gbuf::Laden;
	}
	// A thin thing held up well off the ground (a lattice roof on posts, an
	// awning; not a house's roof, under which the walls are solid): the
	// shadow trace takes it as solid only through its own thickness.
	if (!actor && info.get_3d_height() <= 1 && s.za >= 12 && s.material != Gbuf::Roof) {
		s.material |= Gbuf::Raised;
	}
	// Pieces that make one level thing (a bench): their art runs on over
	// the next piece's box, so the box's side came out as a groove between
	// them; lit as one continuous top, as roofs are.
	if (!actor && Hd_object_table::get().is_flat(obj->get_shapenum())) {
		s.snap_top = s.zb - s.za + 1;
	}
	// A flying carpet's cloth, aloft: it ripples, the waves rolling back
	// from the way it flies (and gently while it hovers).
	if (const Barge_object* b = actor ? nullptr : Carpet_aloft();
		b && obj->get_lift() == b->get_lift() && b->is_grouped_member(obj)) {
		constexpr static int ways[4][2] = {
				{ 0,  1},
                {-1,  0},
                { 0, -1},
                { 1,  0}
        };        // (Back from facing N, E, S, W.)
		constexpr float k        = 6.2831853f / 28.0f;    // (A wave every 3.5 tiles.)
		const int*      back     = ways[b->get_dir() & 3];
		const auto [phase, pace] = Carpet_waves(b);
		int bx;
		int by;
		Game_window::get_instance()->get_shape_location(b, bx, by);
		// (Its south-east corner, so the waves go with it.)
		const float ox = float(bx + 1 + 4 * b->get_lift());
		const float oy = float(by + 1 + 4 * b->get_lift());
		s.ripple_kx    = k * float(back[0]);
		s.ripple_ky    = k * float(back[1]);
		s.ripple_phase = s.ripple_kx * ox + s.ripple_ky * oy + phase;
		s.ripple       = (0.25f + 0.2f * pace) * float(std::min(b->get_lift(), 4)) / 4.0f;
	}
	// Floors and carpets: where the next piece carries the floor on at the
	// same level, there's no edge to round off (the bevel showed as a line
	// at every join).  Ones with no thickness lie flush all round.
	const bool cave = (s.material & 15) == Gbuf::Cave && !info.is_door() && height > 0;
	if (!actor && (Is_floor_piece(info) || cave)) {
		const int height = info.get_3d_height();
		const int top    = obj->get_lift() + height;
		if (height == 0) {
			s.joined_east = s.joined_south = true;
		} else if (top <= 15) {
			const Tile_coord t   = obj->get_tile();
			const Uint64     now = SDL_GetTicks();
			s.joined_east = s.joined_south = true;
			for (int i = 0; i < info.get_3d_ytiles(frame) && s.joined_east; i++) {
				s.joined_east = Floor_top_at(t.tx + 1, t.ty - i, top, now, cave);
			}
			for (int i = 0; i < info.get_3d_xtiles(frame) && s.joined_south; i++) {
				s.joined_south = Floor_top_at(t.tx - i, t.ty + 1, top, now, cave);
			}
			// Leave silhouettes used to mask the interior at their original depth.
			if (cave && (s.joined_east || s.joined_south) && !relit::ground_map(obj, s)) {
				s.joined_east = s.joined_south = false;
			}
		}
	}
	// Glow (32 = 1): even a candle flame shines, a lamp about twice as much.
	const int brightness = (s.material & 15) == Gbuf::Lava ? 0 : Light_brightness(obj);
	s.glow               = uint8(brightness > 0 ? std::min(24 + brightness * 3, 40) : 0);
	// (A tall, thin light: only its tip, the flame, glows.  On a lamp post
	// the tip is the whole lantern, its glass a good way down from the top
	// of its cap: the tip takes in two fifths of the art there.)
	if (brightness > 0 && info.get_3d_xtiles(frame) <= 1 && info.get_3d_ytiles(frame) <= 1) {
		if (const Shape_frame* fr = obj->get_shape(); fr && fr->get_yabove() + fr->get_ybelow() >= 14) {
			const int reach = fr->get_xleft() + fr->get_yabove();
			s.glow_min_e    = reach + 2 + 2 * s.za - std::max(10, reach * 2 / 5);
		}
	}
	if (Game_window::get_instance()->get_render()->is_window_lit(obj)) {
		s.glow_min_e = -(1 << 20);
		s.glow       = 20;    // Stained glass colours.
		s.pane_glow  = 22;    // Clear panes.
	}
	// A dragon: the fire within shows through its art (its eyes, the gold
	// plates of its belly), and its scales glimmer (glow kind 9; a drake,
	// green with crimson eyes and a red belly, 10).
	if (const int kind = actor ? Hd_object_table::get().dragon_kind(obj->get_shapenum()) : 0) {
		s.glow_kind  = uint8(8 + kind);
		s.glow       = 32;
		s.glow_min_e = -(1 << 20);
	}
	// Gold: a metal sheen, and glints flashing off it (glow kind 11; it
	// gives off no light of its own).
	if (!actor && s.glow == 0 && Hd_object_table::get().is_gold(obj->get_shapenum())) {
		s.glow_kind = 11;
	}
	// Leaves whose shadow falls whole, not dappled (glow kind 12; no light
	// of its own): palms, cacti.
	if (!actor && s.glow == 0 && s.glow_kind == 0
		&& Hd_object_table::get().is_solid_shade(obj->get_shapenum(), obj->get_framenum())) {
		s.glow_kind = 12;
	}
	// Boarded floor sheets carry the plank tag for the floor relief of the upload.
	// (Britannia Relit v0.3.2; changed from it: the 'relief plank' rows, not shape numbers.)
	if (!actor && s.glow == 0 && s.glow_kind == 0 && relit::plank_object(obj->get_shapenum(), frame)) {
		s.glow_kind = relit::plank_tag;
	}
	if (!actor && s.glow == 0 && s.glow_kind == 0 && (s.material & 15) == Gbuf::Solid) {
		const auto finish = Hd_object_table::get().finish(obj->get_shapenum());
		if (finish >= Hd_object_table::Timber) {
			s.glow_kind = uint8(finish);
		}
	}
	Game_render::apply_magic_glow(s, obj->get_shapenum());
	if (on_land) {
		s.raise(Terrain::get().under_object(obj));    // (As it's drawn, when the land's raised.)
	}
	return s;
}

bool Game_render::apply_magic_glow(Gbuf_stamp& s, int shape) {
	const Hd_magic* m = Hd_object_table::get().magic(shape);
	if (!m) {
		return false;
	}
	constexpr static uint8 kinds[] = {2, 3, 4, 5, 6, 7};    // By style (see gbuffer.h).
	uint8                  kind    = kinds[m->style];
	if (m->style == Hd_magic::Aura && !m->own) {
		// Hue, 16-255.
		const float mx = std::max({m->r, m->g, m->b});
		const float mn = std::min({m->r, m->g, m->b});
		float       h  = 0;
		if (mx > mn) {
			h = mx == m->r ? (m->g - m->b) / (mx - mn) : mx == m->g ? 2 + (m->b - m->r) / (mx - mn) : 4 + (m->r - m->g) / (mx - mn);
			h = std::fmod(h / 6 + 1, 1.0f);
		}
		kind = uint8(16 + std::lround(h * 239));
	}
	s.glow_kind  = kind;
	s.glow_min_e = -(1 << 20);    // (All of it.)
	s.glow       = uint8(std::max<int>(s.glow, 10 + 10 * m->strength));
	// Fields are see-through: their pixels keep what's behind.
	s.pane_kind = kind;
	s.pane_glow = s.glow;
	return true;
}

void Game_render::apply_aura(Gbuf_stamp& s, float hue, int glow) {
	s.glow_kind = uint8(16 + std::lround(std::fmod(hue + 1, 1.0f) * 239));
	s.glow      = uint8(std::clamp(glow, 0, 255));
}

float Game_render::enchantment_hue(const Game_object* actor) {
	// In the order the game shows them.
	if (actor->get_flag(Obj_flags::charmed)) {
		return 0.92f;    // Pink.
	} else if (actor->get_flag(Obj_flags::paralyzed)) {
		return 0.58f;    // Pale blue.
	} else if (actor->get_flag(Obj_flags::protection)) {
		return 0.12f;    // Gold.
	} else if (actor->get_flag(Obj_flags::cursed)) {
		return 0.78f;    // Purple.
	} else if (actor->get_flag(Obj_flags::poisoned)) {
		return 0.33f;    // Green.
	}
	return -1;
}

bool Game_render::is_ship_part(const Game_object* obj) const {
	// Ships are barges whose pieces (hull, deck, rails, mast) are the ship
	// shapes (changed from f2fdb21: listed in hd_lights.txt, 'ships').
	const std::vector<int>& ships = Relit_data::get().ship_shapes;
	return std::find(ships.begin(), ships.end(), obj->get_shapenum()) != ships.end();
}

/*
 *  Sand- and earth-coloured palette entries (tan, orange, brown).  In a
 *  piece of ground that's water (a shore) or grass (its edge), those pixels
 *  are sand: so a shore's sand isn't flat like the water, nor the grass's
 *  edge shaded as grass, each tile a square.
 */

static const bool* Sandy_colours() {
	static bool                 sandy[256] = {};
	static const unsigned char* made_from  = nullptr;
	const unsigned char*        pal        = Game_window::get_instance()->get_win()->get_albedo_palette();
	const Relit_data::Shore&    rule       = Relit_data::get().shore;
	if (pal && pal != made_from) {
		for (int i = 0; i < 255; i++) {
			const int r = pal[ptrdiff_t(3) * i];
			const int g = pal[3 * i + 1];
			const int b = pal[3 * i + 2];
			sandy[i]    = r >= g + rule.sandy[0] && g >= b + rule.sandy[1] && r >= rule.sandy[2];
		}
		made_from = pal;
	}
	return sandy;
}

/*
 *  Green palette entries.  In a piece of ground that's water (a river
 *  bank, a river's delta laid over the land), those pixels are grass: so
 *  the grass on it grows and is shaded as the grass round it, not cut off
 *  in a straight line where the piece begins.  (Not the sea's blues and
 *  teals.)
 */

static const bool* Grassy_colours() {
	static bool                 grassy[256] = {};
	static const unsigned char* made_from   = nullptr;
	const unsigned char*        pal         = Game_window::get_instance()->get_win()->get_albedo_palette();
	const Relit_data::Shore&    rule        = Relit_data::get().shore;
	if (pal && pal != made_from) {
		for (int i = 0; i < 255; i++) {
			const int r = pal[ptrdiff_t(3) * i];
			const int g = pal[3 * i + 1];
			const int b = pal[3 * i + 2];
			grassy[i]   = g >= r + rule.grassy[0] && g >= b + rule.grassy[1];
		}
		made_from = pal;
	}
	return grassy;
}

/*
 *  The sea's palette entries (its deep blues, and the colours that cycle
 *  as its waves).  In a piece of snow or ice (a floe, an iceberg's foot),
 *  those pixels are the sea round it, painted into its art: they're water.
 *  (Not the snow's own blue shadows: those are paler.)
 */
static const bool* Sea_colours() {
	static bool                 sea[256]  = {};
	static const unsigned char* made_from = nullptr;
	const unsigned char*        pal       = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (pal && pal != made_from) {
		for (int i = 0; i < 255; i++) {
			const int r = pal[ptrdiff_t(3) * i];
			const int g = pal[3 * i + 1];
			const int b = pal[3 * i + 2];
			// (Not the one pure blue: the snow's art has it too, in dots
			// and lines of deep shade, which came out as specks of water.)
			sea[i] = (i >= 224 && i <= 231) || (b >= 150 && b <= 240 && r <= 40 && g <= 120 && b >= g + 60);
		}
		made_from = pal;
	}
	return sea;
}

/*
 *  The colours of the snow in Serpent Isle's art (its lilac ramp, and the
 *  white of its sparkles), by palette index: the snow lying on a
 *  mountain's rock (Hd_object_table::is_snowcap).
 */
static const bool* Snow_colours() {
	static bool                 snow[256] = {};
	static const unsigned char* made_from = nullptr;
	const unsigned char*        pal       = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (pal && pal != made_from) {
		for (int i = 0; i < 255; i++) {
			const int r = pal[ptrdiff_t(3) * i];
			const int g = pal[3 * i + 1];
			const int b = pal[3 * i + 2];
			// (The rock's own greys go up to near white: not those.)
			snow[i] = r == g && b >= 250 && r >= 50;
		}
		made_from = pal;
	}
	return snow;
}

/*
 *  Is there sea painted into this piece of snow or ice (a floe, the ice's
 *  edge), a good part of it?  A drift or a snowfield has the odd pixel of
 *  those blues too, as deep shade: alone, they aren't water (each came out
 *  as a blue-green speck in the snow).
 */
static bool Art_has_sea(int shapenum, int framenum, Shape_frame* frame) {
	static std::map<int, bool>  cache;
	static const bool*          made_from = nullptr;
	const bool*                 sea       = Sea_colours();
	static const unsigned char* made_pal  = nullptr;
	const unsigned char*        pal       = Game_window::get_instance()->get_win()->get_albedo_palette();
	if (sea != made_from || pal != made_pal) {
		cache.clear();
		made_from = sea;
		made_pal  = pal;
	}
	if (!frame) {
		return false;
	}
	const int  key   = shapenum * 256 + framenum;
	const auto found = cache.find(key);
	if (found != cache.end()) {
		return found->second;
	}
	int count = 0;
	int all   = 0;
	if (!frame->is_rle()) {
		const unsigned char* data = frame->get_data();
		all                       = c_tilesize * c_tilesize;
		for (int i = 0; data && i < all; i++) {
			count += sea[data[i]] ? 1 : 0;
		}
	} else {
		const int     w = frame->get_width();
		const int     h = frame->get_height();
		Image_buffer8 a(w, h);
		Image_buffer8 b(w, h);
		a.fill8(0);
		b.fill8(255);
		frame->paint_rle(&a, frame->get_xleft(), frame->get_yabove());
		frame->paint_rle(&b, frame->get_xleft(), frame->get_yabove());
		const unsigned char* pa = a.get_bits();
		const unsigned char* pb = b.get_bits();
		const int            lw = int(a.get_line_width());
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				const unsigned char v = pa[size_t(y) * lw + x];
				if (v == pb[size_t(y) * lw + x]) {
					all++;
					count += sea[v] ? 1 : 0;
				}
			}
		}
	}
	const bool has = all > 0 && count * 16 >= all;
	cache[key]     = has;
	return has;
}

// Serpent Isle's lava edges include a strip of rock (palette 118-129).
// Keep the painted bank solid, including where two edge pieces overlap.
static void Lava_bank(Image_buffer8* ib, const TileRect& r) {
	static const auto bank = [] {
		std::array<bool, 256> ramp{};
		std::fill_n(ramp.begin() + 118, 12, true);
		return ramp;
	}();
	ib->gmaterial_where(r.x, r.y, r.w, r.h, bank.data(), Gbuf::Lava, Gbuf::Solid, 0, 0xf0);
}

static bool Paint_hd_surf(Game_object* obj, int x, int y) {
	Game_window*   gwin = Game_window::get_instance();
	Image_buffer8* ib   = gwin->get_win()->get_ib8();
	if (!gwin->is_hd_lighting_on() || Light_frame::get().classic() || !Light_frame::get().hd_water || !ib->get_gbuffer()
		|| !Hd_object_table::get().is_surf(obj->get_shapenum())) {
		return false;
	}
	ShapeID            coast(obj->get_shapenum(), obj->get_framenum() & 32, SF_SHAPES_VGA);
	const Shape_frame* frame = coast.get_shape();
	if (!frame) {
		return false;
	}
	obj->keep_animating();
	Gbuf_stamp coast_stamp = ib->get_gstamp();
	coast_stamp.material |= Gbuf::Coastal;
	const Gbuf_stamp previous = ib->set_gstamp(coast_stamp);
	coast.paint_shape(x, y);
	const TileRect r = gwin->get_shape_rect(frame, x, y);
	ib->gmaterial_where(r.x, r.y, r.w, r.h, Sandy_colours(), Gbuf::Water, Gbuf::Sand, Gbuf::Ground);
	ib->gmaterial_where(r.x, r.y, r.w, r.h, Grassy_colours(), Gbuf::Water, Gbuf::Grass, Gbuf::Ground);
	ib->set_gstamp(previous);
	return true;
}

void Game_render::relit_paint_chunk_flats(
		int cx, int cy,       // Chunk coords (0 - 12*16).
		int xoff, int yoff    // Pixel offset of top-of-screen.
) {
	Game_window* gwin  = Game_window::get_instance();
	Map_chunk*   olist = gwin->map->get_chunk(cx, cy);
	// Paint flat tiles.
	Image_buffer8* cflats = olist->get_rendered_flats();
	if (cflats) {
		Image_buffer8*   ib   = gwin->win->get_ib8();
		const Gbuf_stamp prev = ib->set_gstamp(Gbuf_stamp::constant(Gbuf::ground_pixel));
		gwin->win->copy8(cflats->get_bits(), c_chunksize, c_chunksize, xoff, yoff);
		if (ib->get_gbuffer()) {    // Mark the water and swamp tiles.
			const Gbuf_stamp water = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Water));
			const Gbuf_stamp swamp = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Swamp));
			const Gbuf_stamp grass = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Grass));
			// The starry void: stars shine by themselves, twinkling (glow kind 8).
			const Gbuf_stamp space = Gbuf_stamp::constant(
					Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Void), Gbuf::up_normal | (28u << 16) | (8u << 24));
			const Gbuf_stamp sand  = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Sand));
			const Gbuf_stamp track = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Track));
			const Gbuf_stamp shiny = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Polished));
			// (Britannia Relit v0.3.2: stone floor tiles take the floor relief. changed from it: 'flagstone' rows.)
			const Gbuf_stamp stone = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Ground, Gbuf::Polished | Gbuf::Mapped));
			const Gbuf_stamp dusty
					= Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Solid | Gbuf::Dusted));
			const Gbuf_stamp snow   = Gbuf_stamp::constant(Gbuf::pack(0, 0, Gbuf::Face_top | Gbuf::Ground, Gbuf::Snow));
			const bool*      sandy  = Sandy_colours();
			const bool*      grassy = Grassy_colours();
			for (int ty = 0; ty < c_tiles_per_chunk; ty++) {
				for (int tx = 0; tx < c_tiles_per_chunk; tx++) {
					const ShapeID flat = olist->get_flat(tx, ty);
					if (flat.is_invalid()) {
						continue;
					}
					const Gbuf::Material m  = Hd_object_table::get().material(flat.get_shapenum(), flat.get_framenum());
					const int            px = xoff + tx * c_tilesize;
					const int            py = yoff + ty * c_tilesize;
					// (Britannia Relit v0.3.2: a paved, cobbled, boarded or carpeted tile carries its finish tag in its
					// normals, for the relief passes of the upload. changed from v0.3.2: the tag is a 'relief floor' row.)
					if (m == Gbuf::Solid) {
						if (const auto tag = relit::floor_tag(flat.get_shapenum(), flat.get_framenum())) {
							ib->set_gstamp(Gbuf_stamp::constant(Gbuf::ground_pixel, Gbuf::up_normal | tag));
							ib->gstamp_rect(px, py, c_tilesize, c_tilesize);
							continue;
						}
					}
					if (m == Gbuf::Swamp || m == Gbuf::Water || flat.get_info().is_water()) {
						ib->set_gstamp(m == Gbuf::Swamp ? swamp : water);
						ib->gstamp_rect(px, py, c_tilesize, c_tilesize);
						if (m != Gbuf::Swamp) {
							ib->gmaterial_where(px, py, c_tilesize, c_tilesize, sandy, Gbuf::Water, Gbuf::Sand);
							ib->gmaterial_where(px, py, c_tilesize, c_tilesize, grassy, Gbuf::Water, Gbuf::Grass);
						}
					} else if (m == Gbuf::Grass || m == Gbuf::Sand || m == Gbuf::Track || m == Gbuf::Void || m == Gbuf::Polished) {
						ib->set_gstamp(
								m == Gbuf::Grass                                           ? grass
								: m == Gbuf::Sand                                          ? sand
								: m == Gbuf::Track                                         ? track
								: m == Gbuf::Void                                          ? space
								: Hd_object_table::get().is_flagstone(flat.get_shapenum()) ? stone
																						   : shiny);
						ib->gstamp_rect(px, py, c_tilesize, c_tilesize);
						if (m == Gbuf::Grass) {
							ib->gmaterial_where(px, py, c_tilesize, c_tilesize, sandy, Gbuf::Grass, Gbuf::Sand);
						}
					} else if (m == Gbuf::Snow) {    // (And the sea at the ice's edge.)
						ib->set_gstamp(snow);
						ib->gstamp_rect(px, py, c_tilesize, c_tilesize);
						if (Art_has_sea(flat.get_shapenum(), flat.get_framenum(), flat.get_shape())) {
							ib->gmaterial_where(px, py, c_tilesize, c_tilesize, Sea_colours(), Gbuf::Snow, Gbuf::Water);
						}
					} else if (Hd_object_table::get().is_dusted(flat.get_shapenum())) {
						ib->set_gstamp(dusty);
						ib->gstamp_rect(px, py, c_tilesize, c_tilesize);
					}
				}
			}
		}
		ib->set_gstamp(prev);
	}
}

/*
 *  Paint the flat RLE (terrain) shapes in a chunk.
 */

// Original surf frames move the coastline on their own clock. In HD water
// use a stable boundary, so the shader's incoming wave controls the wash.
// Do not change the object's frame or animation state: classic water still
// uses it, and saving the game must not record a rendering choice.  But keep
// its animator running, as paint() would: it plays the surf's splashing.
void Game_render::relit_paint_chunk_flat_rles(
		int cx, int cy,       // Chunk coords (0 - 12*16).
		int xoff, int yoff    // Pixel offset of top-of-screen.
) {
	ignore_unused_variable_warning(xoff, yoff);
	Game_window*         gwin  = Game_window::get_instance();
	Map_chunk*           olist = gwin->map->get_chunk(cx, cy);
	Flat_object_iterator next(olist);    // Do flat RLE objects.
	Game_object*         obj;
	Image_buffer8*       ib      = gwin->win->get_ib8();
	const bool           hd_look = gwin->shows_hd_weather();
	while ((obj = next.get_next()) != nullptr) {
		if (hd_look && Hd_object_table::get().is_hidden(obj->get_shapenum())) {
			obj->keep_animating();
			continue;
		}
		int x;
		int y;
		gwin->get_shape_location(obj, x, y);
		const Gbuf_stamp prev = ib->set_gstamp(Object_stamp(obj, x, y, obj->get_lift() != 0 || Terrain::get().raised()));
		if (Paint_hd_surf(obj, x, y)) {
			ib->set_gstamp(prev);
			continue;
		}
		{
			relit::GroundScope relief(obj, ib->get_gstamp(), x, y, ib->get_gbuffer() != nullptr);
			obj->paint();
		}
		if (ib->get_gstamp().material == Gbuf::Water && ib->get_gbuffer()) {    // (A shore: its sand and grass.)
			const TileRect r = gwin->get_shape_rect(obj);
			ib->gmaterial_where(r.x, r.y, r.w, r.h, Sandy_colours(), Gbuf::Water, Gbuf::Sand, Gbuf::Ground);
			ib->gmaterial_where(r.x, r.y, r.w, r.h, Grassy_colours(), Gbuf::Water, Gbuf::Grass, Gbuf::Ground);
		} else if (ib->get_gbuffer() && (ib->get_gstamp().material & 0x0f) == Gbuf::Lava) {
			Lava_bank(ib, gwin->get_shape_rect(obj));
		} else if (
				ib->get_gstamp().material == Gbuf::Snow && ib->get_gbuffer()
				&& Art_has_sea(obj->get_shapenum(), obj->get_framenum(), obj->get_shape())) {    // (A floe: the sea in its art.)
			const TileRect r = gwin->get_shape_rect(obj);
			ib->gmaterial_where(r.x, r.y, r.w, r.h, Sea_colours(), Gbuf::Snow, Gbuf::Water);
		}
		ib->set_gstamp(prev);
	}
}

/*
 *  Paint a chunk's objects, left-to-right, top-to-bottom.
 *
 *  Output: # light sources found.
 */

std::vector<Game_object*>* Game_render::paint_log      = nullptr;
int                        Game_render::circles        = 0;
int                        Game_render::biggest_circle = 0;
bool                       Game_render::plain_order    = false;

namespace {
	// (Game_object::order_index of one that's been painted.)
	constexpr uint32 order_done = 0xffffffffu;
}    // namespace

/*
 *  Render an object after first rendering any that it depends on.
 *
 *  What's to be painted before what (each object's dependencies: the
 *  painter's sort, Game_object::compare) isn't always an order: A before B
 *  before C before A happens, most where art reaches past its box (trees).
 *  Going down the dependencies and painting each object once all of its own
 *  are painted, as Exult did, such a circle was cut wherever it was come
 *  into first, and that changed with what else was in view (someone walking
 *  by is ordered against one of them, and leads the painter to it first):
 *  the same three plants painted in a different order from one step to the
 *  next, swapping places.  So the circles are found (the objects that are
 *  each to be painted before another of them, round and round: Tarjan's
 *  strongly connected components, which come out dependencies first, as
 *  wanted) and each painted in an order of its own that only depends on
 *  what's in it (paint_group).
 */

void Game_render::relit_paint_object(Game_object* obj) {
	const int lift = obj->get_lift();
	if (lift >= skip) {
		// Hidden (a roof over the Avatar's head): the lighting still needs
		// to know it's there.
		Game_window*   gwin = Game_window::get_instance();
		Image_buffer8* ceil = gwin->get_win()->get_ceiling_buffer();
		obj->order_index    = order_done;    // (Nothing waits for it.)
		if (ceil && obj->render_seq != render_seq) {
			obj->render_seq = render_seq;
			int x;
			int y;
			gwin->get_shape_location(obj, x, y);
			int cx;
			int cy;
			int cw;
			int ch;
			gwin->get_win()->get_ib8()->get_clip(cx, cy, cw, ch);
			ceil->set_clip(cx, cy, cw, ch);
			ceil->set_gstamp(Object_stamp(obj, x, y));
			Image_buffer8* prev = gwin->push_render_target(ceil);
			obj->paint();
			gwin->pop_render_target(prev);
		}
		return;
	}
	if (plain_order) {
		obj->render_seq  = render_seq;
		obj->order_index = order_done;
		for (auto* dep : obj->get_dependencies()) {
			if (dep && dep->render_seq != render_seq) {
				relit_paint_object(dep);
			}
		}
		relit_paint_one(obj);
		return;
	}
	obj->render_seq  = render_seq;
	obj->order_index = order_next++;
	obj->order_low   = obj->order_index;    // The earliest come to that it's (round about) to be painted after.
	order_stack.push_back(obj);
	const Game_object::Game_object_set& deps = obj->get_dependencies();
	for (auto* dep : deps) {
		if (!dep) {
			continue;
		}
		if (dep->render_seq != render_seq) {
			relit_paint_object(dep);
			if (dep->order_index != order_done) {
				obj->order_low = std::min(obj->order_low, dep->order_low);
			}
		} else if (dep->order_index != order_done) {    // (Still waiting: a circle.)
			obj->order_low = std::min(obj->order_low, dep->order_index);
		}
	}
	if (obj->order_low != obj->order_index) {
		return;    // Part of a circle begun earlier: painted with it.
	}
	// Everything come to since is in a circle with this one.
	size_t first = order_stack.size() - 1;
	while (order_stack[first] != obj) {
		first--;
	}
	if (first + 1 == order_stack.size()) {    // By itself, as nearly all are.
		order_stack.pop_back();
		obj->order_index = order_done;
		relit_paint_one(obj);
		return;
	}
	relit_paint_group(first);
	const std::vector<Game_object*> group(order_stack.begin() + first, order_stack.end());
	order_stack.resize(first);
	for (Game_object* each : group) {
		each->order_index = order_done;
	}
	for (Game_object* each : group) {
		relit_paint_one(each);
	}
}

namespace {
	// One of a circle of objects to be put in order (paint_group).
	struct Order_member {
		Game_object* obj;
		int          x0, x1, y0, y1, ztop;    // Its box (tiles, lifts), as Ordering_info has it.
		int          tz, shape, frame;
		bool         person;    // (Moves about: an actor.)
		int          waits;     // How many to be painted before it aren't yet.
		bool         out;

		// The lowest first, then the one furthest north (as two side by
		// side are ordered).
		auto key() const {
			return std::make_tuple(ztop, y1, x1, tz, shape, frame);
		}
	};

	// Side by side across the view, one to the north-east of the other, and
	// ordered only as such (Game_object::compare: its last rule, and two as
	// tall on the same level with their boxes overlapping)?
	inline bool Order_beside(const Order_member& a, const Order_member& b) {
		if ((a.x1 < b.x0 && a.y0 > b.y1) || (a.x0 > b.x1 && a.y1 < b.y0)) {
			return true;
		}
		if (a.tz != b.tz || a.ztop != b.ztop || a.ztop < a.tz || a.x1 < b.x0 || b.x1 < a.x0 || a.y1 < b.y0 || b.y1 < a.y0) {
			return false;
		}
		// (As Compare_ranges has which is 'less'.)
		auto less = [](int from1, int to1, int from2, int to2) {
			return from1 != from2 ? (from1 < from2 ? -1 : 1) : to1 < to2 ? 1 : to1 > to2 ? -1 : 0;
		};
		return less(a.x0, a.x1, b.x0, b.x1) * less(a.y0, a.y1, b.y0, b.y1) < 0;
	}

	// Is b to be painted before a?
	inline bool Order_after(const Order_member& a, const Order_member& b) {
		return a.obj->get_dependencies().count(b.obj) != 0;
	}

	/*
	 *  Put a circle of objects (each to be painted before another of them)
	 *  in the order to paint them.  Not all of what the sort wants can be
	 *  had, so which is given up is chosen, the same way whatever the
	 *  painter came to first:
	 *    - two side by side across the view (the taller second: its top, a
	 *      tree's crown, over the other) give way to the rest (what's
	 *      nearer the viewer second: a bush in front of a trunk);
	 *    - of those free to be painted next, the lowest goes first, then
	 *      the one furthest north (as two side by side are ordered);
	 *    - where the rest are themselves a circle, the lowest of them.
	 */
	void Order_circle(std::vector<Order_member>& group) {
		const size_t count = group.size();
		std::stable_sort(group.begin(), group.end(), [](const Order_member& a, const Order_member& b) {
			return a.key() < b.key();
		});
		constexpr size_t most = 256;    // (Past that, as sorted: the rest costs the square of it.)
		if (count < 2 || count > most) {
			return;
		}
		// Is b to be painted before a, and not only as two side by side?
		auto after = [](const Order_member& a, const Order_member& b) {
			return !Order_beside(a, b) && Order_after(a, b);
		};
		for (size_t i = 0; i < count; i++) {
			group[i].waits = 0;
			group[i].out   = false;
			for (size_t j = 0; j < count; j++) {
				if (i != j && after(group[i], group[j])) {
					group[i].waits++;
				}
			}
		}
		std::vector<Order_member> sorted;
		sorted.reserve(count);
		while (sorted.size() < count) {
			size_t pick = count;
			for (size_t i = 0; i < count; i++) {
				if (!group[i].out && (group[i].waits == 0 || pick == count)) {
					pick = i;
					if (group[i].waits == 0) {
						break;
					}
				}
			}
			group[pick].out = true;
			sorted.push_back(group[pick]);
			for (size_t i = 0; i < count; i++) {
				if (!group[i].out && after(group[i], group[pick])) {
					group[i].waits--;
				}
			}
		}
		group.swap(sorted);
	}
}    // namespace

/*
 *  The objects on order_stack from 'first' on are a circle (each is to be
 *  painted before another of them): put them in the order to paint them
 *  (Order_circle).
 *
 *  With people among them, the scenery keeps the order it has without them:
 *  someone walking through a ring of plants is to be painted after one and
 *  before another, which joins plants in a circle that weren't, or widens
 *  theirs, and put in order all together two ferns swapped as he passed.
 *  So what of the scenery is a circle by itself is ordered by itself, as
 *  when nobody's there, the rest of it as the sort has it, and the people
 *  are fitted in: giving up first being painted before or after what's
 *  only beside them, then what's in front of or behind them.
 */

void Game_render::relit_paint_group(size_t first) {
	static std::vector<Order_member> group;
	group.clear();
	const size_t count  = order_stack.size() - first;
	size_t       people = 0;
	for (size_t i = first; i < order_stack.size(); i++) {
		Game_object*      obj   = order_stack[i];
		const Tile_coord  t     = obj->get_tile();    // (As Ordering_info has it.)
		const Shape_info& info  = obj->get_info();
		const int         frame = obj->get_framenum();
		const bool        who   = obj->as_actor() != nullptr;
		people += who;
		group.push_back(
				{obj, t.tx - info.get_3d_xtiles(frame) + 1, t.tx, t.ty - info.get_3d_ytiles(frame) + 1, t.ty,
				 t.tz + info.get_3d_height() - 1, t.tz, obj->get_shapenum(), frame, who, 0, false});
	}
	circles++;
	biggest_circle        = std::max(biggest_circle, int(count));
	constexpr size_t most = 64;    // (Scenery and people apart: no more than this.)
	if (!people || count > most) {
		Order_circle(group);
		for (size_t i = 0; i < count; i++) {
			order_stack[first + i] = group[i].obj;
		}
		return;
	}
	// What of the scenery is to be painted before what (bit j of 'before[i]':
	// j before i), straight and then by way of others.
	uint64 before[most] = {};
	for (size_t i = 0; i < count; i++) {
		for (size_t j = 0; j < count; j++) {
			if (i != j && !group[i].person && !group[j].person && Order_after(group[i], group[j])) {
				before[i] |= uint64(1) << j;
			}
		}
	}
	for (size_t k = 0; k < count; k++) {
		for (size_t i = 0; i < count; i++) {
			if (before[i] >> k & 1) {
				before[i] |= before[k];
			}
		}
	}
	// The units to order: each person, and the scenery by circles of its
	// own (mostly of one).
	int                                    unit_of[most];
	std::vector<std::vector<Order_member>> units;
	for (size_t i = 0; i < count; i++) {
		unit_of[i] = -1;
		if (!group[i].person) {
			for (size_t j = 0; j < i; j++) {
				if (!group[j].person && (before[i] >> j & 1) && (before[j] >> i & 1)) {
					unit_of[i] = unit_of[j];
					break;
				}
			}
		}
		if (unit_of[i] < 0) {
			unit_of[i] = int(units.size());
			units.emplace_back();
		}
		units[unit_of[i]].push_back(group[i]);
	}
	const size_t nunits = units.size();
	// How one unit waits for another: 3 scenery for scenery (as the sort has
	// it: always), 2 with a person, in front or behind, 1 a person and
	// what's beside them.
	std::vector<unsigned char> waits(nunits * nunits, 0);
	for (size_t i = 0; i < count; i++) {
		for (size_t j = 0; j < count; j++) {
			if (unit_of[i] == unit_of[j] || !Order_after(group[i], group[j])) {
				continue;
			}
			const unsigned char kind = !group[i].person && !group[j].person ? 3 : Order_beside(group[i], group[j]) ? 1 : 2;
			unsigned char&      w    = waits[unit_of[i] * nunits + unit_of[j]];
			w                        = std::max(w, kind);
		}
	}
	// Each unit in its own order, and the units by their lowest.
	std::vector<size_t> by_key(nunits);
	for (size_t u = 0; u < nunits; u++) {
		Order_circle(units[u]);
		by_key[u] = u;
	}
	auto lowest = [&](size_t u) {
		auto low = units[u][0].key();
		for (const Order_member& m : units[u]) {
			low = std::min(low, m.key());
		}
		return low;
	};
	std::stable_sort(by_key.begin(), by_key.end(), [&](size_t a, size_t b) {
		return lowest(a) < lowest(b);
	});
	std::vector<bool> out(nunits, false);
	size_t            at = 0;
	for (size_t done = 0; done < nunits; done++) {
		// The first that waits for nothing; failing that for nothing but
		// what's beside a person; then only for people; then any.
		size_t pick = nunits;
		for (int least = 1; least <= 4 && pick == nunits; least++) {
			for (const size_t u : by_key) {
				if (out[u]) {
					continue;
				}
				bool free = true;
				for (size_t v = 0; v < nunits && free; v++) {
					free = out[v] || waits[u * nunits + v] < least;
				}
				if (free) {
					pick = u;
					break;
				}
			}
		}
		out[pick] = true;
		for (const Order_member& m : units[pick]) {
			order_stack[first + at++] = m.obj;
		}
	}
}

/*
 *  Paint an object, by itself.
 */
void Game_render::relit_paint_one(Game_object* obj) {
	if (paint_log) {
		paint_log->push_back(obj);
	}
	int bbox_x, bbox_y;
	Game_window::get_instance()->get_shape_location(obj, bbox_x, bbox_y);

	// paint bbox back
	if (bbox_palindex != -1) {
		obj->get_info().paint_bbox(
				bbox_x, bbox_y, obj->get_framenum(), Game_window::get_instance()->get_win()->get_ib8(), bbox_palindex, 2);
	}
	// Finally, paint this one, recording its box for the lighting.  (Unless
	// the lighting draws it in its own way.)
	if (Game_window::get_instance()->shows_hd_weather() && Hd_object_table::get().is_hidden(obj->get_shapenum())) {
		obj->keep_animating();
		return;
	}
	// Glass goes on the glass layer, leaving what's behind it in view.
	if (Image_buffer8* glass = Game_window::get_instance()->get_win()->get_glass_buffer();
		glass && Light_frame::get().enabled && Hd_object_table::get().is_glass(obj->get_shapenum())) {
		Game_window* gwin = Game_window::get_instance();
		int          cx;
		int          cy;
		int          cw;
		int          ch;
		gwin->get_win()->get_ib8()->get_clip(cx, cy, cw, ch);
		glass->set_clip(cx, cy, cw, ch);
		// The separate colour layer preserves the scene seen through the glass. Share only the depth and normal planes
		// during this draw. (Britannia Relit v0.3.2.)
		auto*              world = gwin->get_win()->get_ib8();
		const auto         stamp = Object_stamp(obj, bbox_x, bbox_y);
		relit::GroundScope relief(obj, stamp, bbox_x, bbox_y, world->get_gbuffer() != nullptr);
		const auto         old_stamp   = glass->set_gstamp(stamp);
		auto*              old_surface = glass->get_gbuffer();
		auto*              old_normals = glass->get_gnormals();
		if (relit::ground_pose.map) {
			glass->set_gbuffer(world->get_gbuffer(), world->get_gnormals());
		}
		Image_buffer8* prev = gwin->push_render_target(glass);
		obj->paint();
		gwin->pop_render_target(prev);
		glass->set_gbuffer(old_surface, old_normals);
		glass->set_gstamp(old_stamp);
		return;
	}
	Image_buffer8*   ib    = Game_window::get_instance()->get_win()->get_ib8();
	const Gbuf_stamp stamp = Object_stamp(obj, bbox_x, bbox_y);
	// Trees go onto a sheet of their own, for the lighting to draw swaying
	// (treelayer.h), leaving what's behind them in the picture.
	if (stamp.mode == Gbuf_stamp::Box && (stamp.flags & Gbuf::Actor) == 0
		&& ((stamp.material & 15) == Gbuf::Forest || Hd_object_table::get().finish(obj->get_shapenum()) == Hd_object_table::Brush)
		&& [&] {
			   relit::GroundScope relief(obj, stamp, bbox_x, bbox_y);
			   return Tree_layer::get().paint(Game_window::get_instance(), obj, bbox_x, bbox_y, stamp);
		   }()) {
		obj->keep_animating();
		if (bbox_palindex != -1) {
			obj->get_info().paint_bbox(bbox_x, bbox_y, obj->get_framenum(), ib, bbox_palindex, 1);
		}
		return;
	}
	const Gbuf_stamp prev = ib->set_gstamp(stamp);
	if (Paint_hd_surf(obj, bbox_x, bbox_y)) {
		// (Drawn.)
	} else {
		relit::GroundScope relief(obj, stamp, bbox_x, bbox_y, ib->get_gbuffer() != nullptr);
		obj->paint();
	}
	// (A mountain's top with snow on it: the snow in its art is snow.)
	if (ib->get_gbuffer() && (stamp.material & 0x0f) == Gbuf::Stone && Hd_object_table::get().is_snowcap(obj->get_shapenum())) {
		const TileRect r = Game_window::get_instance()->get_shape_rect(obj);
		ib->gmaterial_where(r.x, r.y, r.w, r.h, Snow_colours(), Gbuf::Stone, Gbuf::Snow, 0, 0xf0);
	} else if (ib->get_gbuffer() && (stamp.material & 0x0f) == Gbuf::Lava) {
		Lava_bank(ib, Game_window::get_instance()->get_shape_rect(obj));
	}
	ib->set_gstamp(prev);
	// paint bbox front
	if (bbox_palindex != -1) {
		obj->get_info().paint_bbox(
				bbox_x, bbox_y, obj->get_framenum(), Game_window::get_instance()->get_win()->get_ib8(), bbox_palindex, 1);
	}
}

/*
 *  Paint 'dirty' rectangle.
 */
