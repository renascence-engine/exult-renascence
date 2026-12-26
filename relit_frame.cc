/*
 *  relit_frame.cc - The Relit lighting frame: what the game gives the renderer once a frame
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

#include "actors.h"
#include "aniinf.h"
#include "chunks.h"
#include "effects.h"
#include "game.h"
#include "gameclk.h"
#include "gamemap.h"
#include "gamerend.h"
#include "gamewin.h"
#include "relit/hdlights.h"
#include "relit/lightrender.h"
#include "relit_climate.h"
#include "relit_collect.h"
#include "relit_data.h"
#include "relit_shim.h"
#include "relit_solids.h"
#include "relit_stamp.h"
#include "relit_terrain.h"
#include "shapeinf.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef RELIT_CAPTURE_SHIM
#	define SDL_GetTicks Relit_shim::ticks    // (Test build: the lighting reads a held clock.)
#endif

bool Game_window::shows_hd_weather() const {
	return is_hd_lighting_on() && !Light_frame::get().classic() && Light_frame::get().hd_weather;
}

bool Game_window::relit_animates() const {
	return is_hd_lighting_on() && !Light_frame::get().classic();
}

namespace {
	// Rasterise the authored downstream paths once per camera region. This
	// stays independent of sprites, bridges and the visible shoreline, so
	// currents don't change direction when an actor or the camera moves.
	void Update_river_flow(Light_frame& frame, int map_num, int scroll_x, int scroll_y) {
		constexpr int W    = Light_frame::river_map_size;
		const int     tx   = (scroll_x / 16) * 16 - 24;
		const int     ty   = (scroll_y / 16) * 16 - 24;
		const int     game = Game::get_game_type();
		if (frame.river_tx == tx && frame.river_ty == ty && frame.river_map_num == map_num && frame.river_game == game) {
			return;
		}
		frame.river_tx      = tx;
		frame.river_ty      = ty;
		frame.river_map_num = map_num;
		frame.river_game    = game;
		frame.river_map.assign(size_t(W) * W * 4, 0);
		std::vector<float> nearest(size_t(W) * W, 1.0f);
		bool               flowing = false;
		auto               unit    = [](float x, float y) {
            const float len = std::max(std::hypot(x, y), 0.001f);
            return std::pair<float, float>{x / len, y / len};
		};
		for (const Hd_river& river : Hd_object_table::get().river_paths()) {
			if (river.map != map_num) {
				continue;
			}
			const auto& p = river.points;
			for (size_t k = 1; k < p.size(); ++k) {
				const auto  a = p[k - 1], b = p[k];
				const float dx = b.first - a.first, dy = b.second - a.second;
				const float len2 = dx * dx + dy * dy;
				if (len2 < 0.01f) {
					continue;
				}
				const auto  dir    = unit(dx, dy);
				const auto  prev   = k > 1 ? unit(a.first - p[k - 2].first, a.second - p[k - 2].second) : dir;
				const auto  next   = k + 1 < p.size() ? unit(p[k + 1].first - b.first, p[k + 1].second - b.second) : dir;
				const auto  da     = unit(prev.first + dir.first, prev.second + dir.second);
				const auto  db     = unit(next.first + dir.first, next.second + dir.second);
				const float radius = river.radius;
				const int   x0     = std::max(0, int(std::floor((std::min(a.first, b.first) - radius - tx) / 2)));
				const int   y0     = std::max(0, int(std::floor((std::min(a.second, b.second) - radius - ty) / 2)));
				const int   x1     = std::min(W, int(std::ceil((std::max(a.first, b.first) + radius - tx) / 2)));
				const int   y1     = std::min(W, int(std::ceil((std::max(a.second, b.second) + radius - ty) / 2)));
				for (int y = y0; y < y1; ++y) {
					for (int x = x0; x < x1; ++x) {
						const float px = tx + x * 2 + 1 - a.first, py = ty + y * 2 + 1 - a.second;
						const float t  = std::clamp((px * dx + py * dy) / len2, 0.0f, 1.0f);
						const float ex = px - t * dx, ey = py - t * dy;
						const float d2 = (ex * ex + ey * ey) / (radius * radius);
						const int   i  = y * W + x;
						if (d2 >= nearest[i]) {
							continue;
						}
						nearest[i]        = d2;
						const auto  v     = unit(da.first * (1 - t) + db.first * t, da.second * (1 - t) + db.second * t);
						const float fade  = std::clamp((std::sqrt(d2) - 0.65f) / 0.35f, 0.0f, 1.0f);
						float       cover = 1 - fade * fade * (3 - 2 * fade);
						if (k == 1) {
							cover *= std::clamp(t * std::sqrt(len2) / 4, 0.0f, 1.0f);
						}
						if (k + 1 == p.size()) {
							cover *= std::clamp((1 - t) * std::sqrt(len2) / 8, 0.0f, 1.0f);
						}
						frame.river_map[ptrdiff_t(i) * 4] = uint8(std::clamp(128 + v.first * 127, 0.0f, 255.0f));
						frame.river_map[i * 4 + 1]        = uint8(std::clamp(128 + v.second * 127, 0.0f, 255.0f));
						frame.river_map[i * 4 + 2]        = uint8(cover * 255);
						flowing                           = flowing || frame.river_map[i * 4 + 2] != 0;
						frame.river_map[i * 4 + 3]        = uint8(river.speed / 12 * 255);
					}
				}
			}
		}
		if (!flowing) {
			frame.river_map.clear();    // No river sampler work in ocean-only views.
		}
	}
}    // namespace

/*
 *  Tell the lighting renderer about this frame.
 */

void Game_window::update_lighting() {
	Light_frame& frame = Light_frame::get();
	frame.enabled      = win->has_hd_lighting() && main_actor != nullptr;
	frame.original     = !hd_lighting;
	if (!frame.enabled) {
		return;
	}
	// (With the ticks, so the sun moves on smoothly: by whole minutes, the
	// shadows it casts from high up, like the trees' overhead, jump.)
	frame.hour       = clock->get_hour() + (clock->get_minute() + clock->get_ticks() / float(ticks_per_minute)) / 60.0f;
	frame.cloud_time = 0;    // (Changed from f2fdb21: no sleep's time-lapse in phase 1, which is when they race by.)
	// Short winter days and long summer ones, with Britannia's seasons.
	if (Climate::active()) {
		Climate::sun_for(clock->get_total_minutes(), frame.day_length, frame.sun_peak);
	} else {
		frame.day_length = 16;
		frame.sun_peak   = 62;
	}
	// Trammel and Felucca, each in its phase (with the ticks, so they move
	// on smoothly too).
	Climate::moons_for(
			clock->get_total_minutes() + clock->get_ticks() / double(ticks_per_minute), frame.moon_phase, frame.lunar_day_held);
	// Keep the last frame's shadow casters in world coordinates before
	// updating the camera. The shadow maps hold 2 + 3 * 4 lights.
	constexpr size_t                               shadow_slots = 14;
	std::array<std::array<float, 3>, shadow_slots> previous;
	size_t                                         nprevious = 0;
	for (const auto& l : frame.lights) {
		if (!l.shadow || nprevious == shadow_slots) {
			break;
		}
		previous[nprevious++] = {l.x + frame.world_x, l.y + frame.world_y, l.z};
	}
	frame.world_x = float(scrolltx * c_tilesize + get_scrolltx_lo());
	frame.world_y = float(scrollty * c_tilesize + get_scrollty_lo());
	if (frame.hd_water && !in_dungeon) {
		Update_river_flow(frame, map->get_num(), scrolltx, scrollty);
	}
	// The roof map round the view: moved with the view (filling in what comes
	// into it), rebuilt when the Avatar's floor changes, and a few rows each
	// frame redone for doors and the like.
	{
		constexpr int margin    = 24;
		const int     W         = Light_frame::roof_map_w;
		const int     H         = Light_frame::roof_map_h;
		const int     ox        = scrolltx - margin;
		const int     oy        = scrollty - margin;
		const int     lift      = main_actor->get_lift();
		constexpr int B         = Light_frame::roof_map_bytes;
		const Uint64  now       = SDL_GetTicks();
		const int     skip_lift = get_render_skip_lift();
		static int    next_row  = 0;
		if (chunk_solids.size() > 800) {
			chunk_solids.clear();
		}
		// The map's objects a little way past the view, too: the game reads
		// them (a superchunk at a time) only once they're in view, and till
		// then what's just off the screen has no roofs or walls, so a big
		// house half in view is half open to the sky.  (Newly read: all
		// filled in again now.)
		bool newly_read = false;
		for (const int ty : {scrollty - margin, scrollty + get_height() / c_tilesize + 32}) {
			for (const int tx : {scrolltx - margin, scrolltx + get_width() / c_tilesize + 32}) {
				const int cx = ((tx + c_num_tiles) % c_num_tiles) / c_tiles_per_chunk;
				const int cy = ((ty + c_num_tiles) % c_num_tiles) / c_tiles_per_chunk;
				if (!map->is_chunk_read(cx, cy)) {
					map->ensure_chunk_read(cx, cy);
					newly_read = true;
				}
			}
		}
		const bool inside_now = is_main_actor_inside();
		auto       fill_rect  = [&](int i0, int j0, int i1, int j1) {    // (Map cells, in the new origin.)
            const Chunk_solids* sol     = nullptr;
            int                 sol_key = -1;
            for (int j = std::max(j0, 0); j < std::min(j1, H); j++) {
                for (int i = std::max(i0, 0); i < std::min(i1, W); i++) {
                    const int  tx    = (ox + i + c_num_tiles) % c_num_tiles;
                    const int  ty    = (oy + j + c_num_tiles) % c_num_tiles;
                    const int  cx    = tx / c_tiles_per_chunk;
                    const int  cy    = ty / c_tiles_per_chunk;
                    const int  ix    = tx % c_tiles_per_chunk;
                    const int  iy    = ty % c_tiles_per_chunk;
                    Map_chunk* chunk = map->get_chunk(cx, cy);
                    int        r0    = 255;
                    int        r1    = 255;
                    if (chunk && chunk->has_dungeon() && chunk->is_dungeon(ix, iy)) {
                        // (Caves have their own ceiling.)  From an adjoining house we
                        // see under the hill; outdoors the exposed rock still gets rain.
                        // changed from v0.3.2: the decision is Relit_dungeon_roof().
                        if (inside_now && !in_dungeon) {
                            r0 = r1 = Relit_dungeon_roof(chunk->get_lowest_blocked(skip_lift, ix, iy));
                        }
                    } else if (chunk) {
                        r0 = std::min(chunk->is_roof(ix, iy, 0), 255);
                        // (The roof over the Avatar's own floor: asked for only
                        // while it's inside, upstairs, where the floor it stands
                        // on would be taken for the roof.  Outside, on a bridge's
                        // steps say, what it found four lifts up was the body of
                        // the rail beside them, so the rail counted as sheltered
                        // from the rain, and dried and wetted again as the Avatar
                        // went up.)
                        r1 = lift > 0 && inside_now ? std::min(chunk->is_roof(ix, iy, lift), 255) : r0;
                        // In a tall hall the first obstruction can be a visible upper
                        // floor or the body of a wall: the hidden roof shelters both,
                        // wall tops upstairs included.  (Britannia Relit #16 and #19,
                        // vandrioni; changed from v0.3.2: the rule is the pure
                        // Relit_roof_above_shown() in relit_collect_core.cc.)
                        if (inside_now && r0 < skip_lift) {
                            const int hidden = chunk->get_lowest_blocked(skip_lift, ix, iy);
                            const int above  = hidden >= 0 ? 255 : std::min(chunk->is_roof(ix, iy, r0), 255);
                            r0               = Relit_roof_above_shown(r0, skip_lift, hidden, above);
                            r1               = Relit_roof_above_shown(r1, skip_lift, hidden, lift == 0 ? above : 255);
                        }
                        // (A mountain's slope is no roof over its own ground:
                        // the game's test finds its body, four lifts up.  With
                        // the range's top hidden, the Avatar in a cave's mouth,
                        // the slopes round the opening were lit as indoors, a
                        // grey band along them.  Only what's above it counts.)
                        if (r0 != 255 || r1 != 255) {
                            if (const uint16 body = Slope_at(tx, ty, now); body != 0) {
                                int top = 0;
                                while (top < 16 && (body >> top) != 0) {
                                    top++;
                                }
                                const int above = std::min(chunk->is_roof(ix, iy, std::max(top - 4, 0)), 255);
                                r0              = r0 < top ? above : r0;
                                r1              = r1 < top ? above : r1;
                            }
                        }
                    }
                    // (Over raised land, the roof's raised with what it's on: lifts
                    // above the land there, as what's drawn is.  Hidden rock too.)
                    if (Terrain& terrain = Terrain::get(); terrain.active() && (r0 != 255 || r1 != 255)) {
                        const int up = int(std::lround(
                                terrain.at_px((float(tx) + 0.5f) * c_tilesize, (float(ty) + 0.5f) * c_tilesize) / 4.0f));
                        r0           = r0 == 255 ? r0 : std::min(r0 + up, 254);
                        r1           = r1 == 255 ? r1 : std::min(r1 + up, 63);
                    }
                    if (cy * c_num_chunks + cx != sol_key) {
                        sol_key = cy * c_num_chunks + cx;
                        sol     = &Solids_of(map, cx, cy, now, skip_lift);
                    }
                    const uint16 bits                 = frame.off_view_solids == 2 ? 0xffff
															   : frame.off_view_solids ? sol->lifts[size_t(iy) * c_tiles_per_chunk + ix]
																					   : 0;
                    uint8*       cell                 = &frame.roof_map[size_t(B) * (size_t(j) * W + i)];
                    cell[0]                           = uint8(r0);
                    cell[1]                           = uint8(r1);
                    cell[2]                           = uint8(bits & 0xff);
                    cell[3]                           = uint8(bits >> 8);
                    frame.woodland[size_t(j) * W + i] = sol->woodland[size_t(iy) * c_tiles_per_chunk + ix];
                    frame.leaf_map[size_t(j) * W + i]
                            = frame.off_view_solids == 1 ? uint16(bits & ~sol->hard[size_t(iy) * c_tiles_per_chunk + ix]) : 0;
                }
            }
		};
		int dx = ox - frame.roof_tx;
		int dy = oy - frame.roof_ty;
		dx     = (dx + c_num_tiles + c_num_tiles / 2) % c_num_tiles - c_num_tiles / 2;
		dy     = (dy + c_num_tiles + c_num_tiles / 2) % c_num_tiles - c_num_tiles / 2;
		if (frame.roof_map.empty() || frame.leaf_map.size() != size_t(W) * H
			|| Relit_roof_map_stale(
					lift, inside_now, skip_lift, in_dungeon != 0, frame.avatar_lift, frame.inside, frame.roof_skip, frame.dungeon)
			|| std::abs(dx) >= W / 2 || std::abs(dy) >= H / 2 || newly_read) {
			frame.roof_map.assign(size_t(B) * W * H, 255);
			frame.leaf_map.assign(size_t(W) * H, 0);
			frame.woodland.resize(size_t(W) * H);
			fill_rect(0, 0, W, H);
		} else {
			if (dx != 0 || dy != 0) {
				// Move what's still in the maps, row by row (in the right order).
				auto shift = [&](auto* m, int per) {    // ('per' entries a tile.)
					for (int k = 0; k < H; k++) {
						const int j  = dy > 0 ? k : H - 1 - k;    // New row.
						const int sj = j + dy;                    // Old row.
						if (sj < 0 || sj >= H) {
							continue;
						}
						const int i0 = std::max(0, -dx);
						const int i1 = std::min(W, W - dx);
						if (i1 > i0) {
							std::memmove(
									&m[size_t(per * (j * W + i0))], &m[size_t(per * (sj * W + i0 + dx))],
									sizeof(*m) * size_t(per * (i1 - i0)));
						}
					}
				};
				shift(frame.roof_map.data(), B);
				shift(frame.leaf_map.data(), 1);
				shift(frame.woodland.data(), 1);
				// Fill what's come in.
				if (dy > 0) {
					fill_rect(0, H - dy, W, H);
				} else if (dy < 0) {
					fill_rect(0, 0, W, -dy);
				}
				if (dx > 0) {
					fill_rect(W - dx, 0, W, H);
				} else if (dx < 0) {
					fill_rect(0, 0, -dx, H);
				}
			}
			// A few rows redone, so in a second or so it's all fresh.
			const int rows = 6;
			fill_rect(0, next_row, W, next_row + rows);
			next_row = (next_row + rows) % H;
		}
		frame.roof_tx     = ox;
		frame.roof_ty     = oy;
		frame.avatar_lift = lift;
		frame.roof_skip   = skip_lift;
		// (Its floor, as the lighting sees heights: over the land.)
		frame.avatar_floor
				= lift + (Terrain::get().active() ? int(std::lround(Terrain::get().under_object(main_actor) / 4.0f)) : 0);
		// The lie of the land at the map's tile corners (terrain.h).
		frame.terrain_raised = Terrain::get().raised();
		if (Terrain& terrain = Terrain::get(); terrain.active()) {
			frame.terrain_map.resize(size_t(W) * H);
			frame.desert_map.resize(size_t(W) * H);
			terrain.fill(ox, oy, W, H, frame.terrain_map.data(), W, frame.desert_map.data());
		} else {
			frame.terrain_map.clear();
			frame.desert_map.clear();
		}
		frame.inside = is_main_actor_inside();

		// While the Avatar's inside: which tiles round the view are rooms
		// (roofed and walled in, at the Avatar's floor) and which the walls
		// round them, so the weather's mist stays out of the rooms
		// (air.frag).  Marked in the top bits of the second byte (the roof
		// over the Avatar's floor, a lift): 128 a room, 64 a wall of one.
		// (Found again when the view's moved or the floor's changed, and a
		// few times a second for doors opening and closing.)
		static std::vector<uint8> rooms;    // A tile at a time, from world tile room_tx, room_ty.
		static int                room_tx = 0, room_ty = 0, room_w = 0, room_h = 0, room_lift = -1;
		static Uint64             room_time = 0;
		// (Tall things in view stand on tiles below and right of it.)
		const int rx0 = scrolltx - 2;
		const int ry0 = scrollty - 2;
		const int rw  = get_width() / c_tilesize + 16;
		const int rh  = get_height() / c_tilesize + 16;
		if (!frame.inside || in_dungeon || lift + 3 >= 16) {
			rooms.clear();
		} else if (
				rooms.empty() || rx0 != room_tx || ry0 != room_ty || rw != room_w || rh != room_h || lift != room_lift
				|| now > room_time + 300 || newly_read) {
			room_tx   = rx0;
			room_ty   = ry0;
			room_w    = rw;
			room_h    = rh;
			room_lift = lift;
			room_time = now;
			// Each tile out as far as a room's walls are looked for: 1
			// roofed, 2 a wall (blocked from just over the floor to well
			// up, as the game has it: a tree only where its trunk is).
			constexpr int      reach = 14;
			const int          gx0   = rx0 - reach - 1;
			const int          gy0   = ry0 - reach - 1;
			const int          gw    = rw + 2 * reach + 2;
			const int          gh    = rh + 2 * reach + 2;
			std::vector<uint8> kind(size_t(gw * gh), 0);
			for (int j = 0; j < gh; j++) {
				for (int i = 0; i < gw; i++) {
					const int mi = (gx0 + i - ox + c_num_tiles) % c_num_tiles;
					const int mj = (gy0 + j - oy + c_num_tiles) % c_num_tiles;
					if (mi >= W || mj >= H) {
						continue;
					}
					const int  tx     = (gx0 + i + c_num_tiles) % c_num_tiles;
					const int  ty     = (gy0 + j + c_num_tiles) % c_num_tiles;
					Map_chunk* chunk  = map->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
					const int  ix     = tx % c_tiles_per_chunk;
					const int  iy     = ty % c_tiles_per_chunk;
					const bool roofed = frame.roof_map[size_t(B) * (size_t(mj) * W + mi) + 1] != 255;
					const bool wall   = chunk && chunk->get_lowest_blocked(lift + 1, ix, iy) == lift + 1
									  && chunk->get_lowest_blocked(lift + 3, ix, iy) == lift + 3;
					kind[size_t(j) * gw + i] = uint8((roofed ? 1 : 0) | (wall ? 2 : 0));
				}
			}
			auto at = [&](int i, int j) -> int {
				return i < 0 || j < 0 || i >= gw || j >= gh ? 0 : kind[size_t(j) * gw + i];
			};
			// How walled in a roofed floor tile is: looking out eight ways,
			// in how many a wall's met before the open sky.  (Under a roof as
			// far as it looks: a hall.)  -1: not a roofed floor.
			auto walled_in = [&](int i, int j) {
				if (at(i, j) != 1) {
					return -1;
				}
				constexpr static int dirs[8][2] = {
						{ 1,  0},
                        {-1,  0},
                        { 0,  1},
                        { 0, -1},
                        { 1,  1},
                        { 1, -1},
                        {-1,  1},
                        {-1, -1}
                };
				int shut = 0;
				for (const auto& d : dirs) {
					int s = 1;
					for (; s <= reach; s++) {
						const int q = at(i + s * d[0], j + s * d[1]);
						if ((q & 2) != 0 || (q & 1) == 0) {
							break;
						}
					}
					shut += s > reach || (at(i + s * d[0], j + s * d[1]) & 2) != 0;
				}
				return shut;
			};
			// The rooms, with a tile more all round for the walls at the edge:
			// where it's walled in all but two ways (a doorway), and from there
			// on through the roofed floor that's walled in at least half way
			// round (by open doors and windows, where the sky's seen more).
			const int         qw = rw + 2;
			const int         qh = rh + 2;
			std::vector<int>  shut(size_t(qw * qh));
			std::vector<bool> room(size_t(qw * qh));
			std::vector<int>  todo;
			for (int j = 0; j < qh; j++) {
				for (int i = 0; i < qw; i++) {
					const int k     = j * qw + i;
					shut[size_t(k)] = walled_in(i + reach, j + reach);
					if (shut[size_t(k)] >= 6) {
						room[size_t(k)] = true;
						todo.push_back(k);
					}
				}
			}
			while (!todo.empty()) {
				const int k = todo.back();
				todo.pop_back();
				for (const int n : {k - 1, k + 1, k - qw, k + qw}) {
					if (n >= 0 && n < qw * qh && std::abs(n % qw - k % qw) <= 1 && !room[size_t(n)] && shut[size_t(n)] >= 4) {
						room[size_t(n)] = true;
						todo.push_back(n);
					}
				}
			}
			rooms.assign(size_t(rw) * rh, 0);
			for (int j = 0; j < rh; j++) {
				for (int i = 0; i < rw; i++) {
					uint8& r = rooms[size_t(j) * rw + i];
					if (room[size_t(j + 1) * (rw + 2) + i + 1]) {
						r = 128;
					} else if ((at(i + reach + 1, j + reach + 1) & 3) == 3) {    // A roofed wall: round a room?
						for (int k = 0; k < 9 && r == 0; k++) {
							r = room[size_t(j + k / 3) * (rw + 2) + i + k % 3] ? 64 : 0;
						}
					}
				}
			}
		}
		for (size_t k = 1; k < frame.roof_map.size(); k += B) {
			if (frame.roof_map[k] != 255) {
				frame.roof_map[k] &= 63;
			}
		}
		for (int j = 0; j < room_h && !rooms.empty(); j++) {
			for (int i = 0; i < room_w; i++) {
				const uint8 r = rooms[size_t(j) * room_w + i];
				if (r == 0) {
					continue;
				}
				const int mi = (room_tx + i - ox + c_num_tiles) % c_num_tiles;
				const int mj = (room_ty + j - oy + c_num_tiles) % c_num_tiles;
				if (mi < W && mj < H) {
					uint8& c = frame.roof_map[size_t(B) * (size_t(mj) * W + mi) + 1];
					if (c < 64) {
						c |= r;
					}
				}
			}
		}
	}
	// The starry void: are there stars (the void's frames 0-3) in view?
	{
		int               stars = 0;
		const Relit_data& star  = Relit_data::get();
		const int         cx0   = scrolltx / c_tiles_per_chunk;
		const int         cy0   = scrollty / c_tiles_per_chunk;
		for (int j = 0; j <= get_height() / c_chunksize + 1 && !in_dungeon; j++) {
			for (int i = 0; i <= get_width() / c_chunksize + 1; i++) {
				Map_chunk* chunk = map->get_chunk((cx0 + i) % c_num_chunks, (cy0 + j) % c_num_chunks);
				for (int t = 0; t < c_tiles_per_chunk * c_tiles_per_chunk; t += 3) {
					const ShapeID f = chunk->get_flat(t % c_tiles_per_chunk, t / c_tiles_per_chunk);
					stars += f.get_shapenum() == star.star_shape && f.get_framenum() < star.star_frames;    // (hd_lights.txt.)
				}
			}
		}
		frame.ether += (std::min(stars / 12.0f, 1.0f) - frame.ether) * 0.1f;
	}
	// Is most of the ground in view the starry void (a crystal ball)?  Then no
	// weather shows there (lightrender.cc).  Which frames are void is the
	// material rows of hd_lights.txt.  (Britannia Relit #18, v0.3.2; changed
	// from v0.3.2: no remote view here, and the rows, not shape numbers.)
	{
		auto&          table = Hd_object_table::get();
		const TileRect view  = get_win_tile_rect();
		int            voids = 0, samples = 0;
		for (int y = 0; !in_dungeon && y < view.h; y += 2) {
			const int ty = (view.y + y + c_num_tiles) % c_num_tiles;
			for (int x = 0; x < view.w; x += 2) {
				const int     tx    = (view.x + x + c_num_tiles) % c_num_tiles;
				Map_chunk*    chunk = map->get_chunk(tx / c_tiles_per_chunk, ty / c_tiles_per_chunk);
				const ShapeID f     = chunk->get_flat(tx % c_tiles_per_chunk, ty % c_tiles_per_chunk);
				++samples;
				voids += table.material(f.get_shapenum(), f.get_framenum()) == Gbuf::Void;
			}
		}
		frame.void_view = voids * 2 > samples;
	}
	frame.dungeon = in_dungeon != 0;
	// A cave's ceiling is where the rock hidden above the Avatar starts.
	const int skip = get_render_skip_lift();
	frame.ceiling  = frame.dungeon && skip < 31 ? 4.0f * skip : 1000.0f;
	// (Eased, so clouds coming over and clearing don't switch at once.)
	static Uint64 cloud_ticks = SDL_GetTicks();
	const float   cloud_dt    = std::min(float(SDL_GetTicks() - cloud_ticks) / 1000.0f, 0.5f);
	cloud_ticks               = SDL_GetTicks();
	const float ease          = 1.0f - std::exp(-cloud_dt / 6.0f);
	// Britannia's own weather and seasons (climate.h), where the Avatar is.
	Climate&   climate = Climate::get();
	const bool seasons = Climate::active() && main_actor;
	if (seasons) {
		const Tile_coord at = main_actor->get_tile();
		climate.update(at.tx, at.ty, clock->get_total_minutes() + clock->get_ticks() / double(ticks_per_minute));
	}
	const Climate::Sky& sky  = climate.now();
	const float         grey = seasons ? std::clamp((sky.cloud - 0.55f) / 0.35f, 0.0f, 1.0f) : 0.0f;
	frame.overcast += (std::max(clock->is_overcast() ? 1.0f : 0.0f, grey * grey * (3 - 2 * grey)) - frame.overcast) * ease;
	if (frame.overcast_held >= 0) {
		frame.overcast = frame.overcast_held;
	}
	frame.light_spell = is_special_light() || in_infravision();
	frame.flash       = frame.palette == Relit_data::get().palettes.lightning ? 1.0f : 0.0f;
	render->collect_lights(frame.lights);
	// Avoid trading a shadow back and forth every step past two equally
	// distant lamps. Within half a tile either side of the cutoff, keep
	// the previous casters first. Closer lights always take priority.
	auto& lights = frame.lights;
	if (nprevious && lights.size() > shadow_slots && lights[shadow_slots].shadow) {
		int ax, ay;
		get_shape_location(main_actor, ax, ay);
		auto distance = [ax, ay](const Point_light& l) {
			return std::hypot(l.x - l.z - ax, l.y - l.z - ay);
		};
		const float cutoff = distance(lights[shadow_slots - 1]);
		auto        first  = lights.begin() + shadow_slots - 1;
		while (first != lights.begin() && distance(*(first - 1)) >= cutoff - 4.0f) {
			--first;
		}
		auto last = lights.begin() + shadow_slots;
		while (last != lights.end() && last->shadow && distance(*last) <= cutoff + 4.0f) {
			++last;
		}
		if (last != lights.begin() + shadow_slots) {
			std::stable_partition(first, last, [&](const Point_light& l) {
				return std::any_of(previous.begin(), previous.begin() + nprevious, [&](const auto& p) {
					const float dx = l.x + frame.world_x - p[0];
					const float dy = l.y + frame.world_y - p[1];
					const float dz = l.z - p[2];
					return dx * dx + dy * dy + dz * dz < 9.0f;
				});
			});
		}
	}

	// Rain and snow, if out in them.
	float rain    = 0;
	float snow    = 0;
	float gale    = 0;
	bool  clouds  = false;
	bool  fog     = false;
	bool  thunder = false;
	effects->for_each_effect([&](const Special_effect& effect) {
		clouds  = clouds || effect.is_clouds();
		fog     = fog || effect.is_fog();
		thunder = thunder || effect.is_thunder();
		gale    = std::max(gale, effect.gale());
		float     amount;
		const int kind = effect.precipitation(amount);
		float&    dest = kind == 1 ? rain : snow;
		if (kind != 0) {
			dest = std::max(dest, amount);
		}
	});
	// Eggs can replace or remove every weather effect in a single step.
	// Ease the visible precipitation independently of those script events.
	// Keep the same rain front if the party steps back across a boundary.
	// (Britannia Relit #7, v0.3.2.  The original sprites show instead when
	// hd_weather is off.)
	const float clearing = 1.0f - std::exp(-cloud_dt / 2.0f);
	auto        blend    = [clearing](float current, float target) {
        const float next = current + (target - current) * clearing;
        return target == 0 && next < 0.002f ? 0.0f : next;
	};
	frame.fx_rain = frame.hd_weather ? blend(frame.fx_rain, rain) : 0;
	frame.fx_snow = frame.hd_weather ? blend(frame.fx_snow, snow) : 0;
	rain          = frame.fx_rain;
	snow          = frame.fx_snow;
	// The ground outside goes on getting wet or snowed on while the Avatar
	// is indoors or underground; only the falling rain and snow are hidden.
	const float fall_rain = rain;
	const float fall_snow = snow;
	if (seasons) {
		rain = std::max(rain, sky.rain);
		snow = std::max(snow, sky.snow);
	}
	// (Indoors it still rains outside, round the house: the shaders keep
	// it off the rooms under the roof.  Not underground.)
	if (in_dungeon) {
		rain = snow = 0;
	}
	frame.rain = frame.hd_weather ? rain : 0;
	frame.snow = frame.hd_weather ? snow : 0;
	// Sample neighbouring weather even on a dry tile. Fix the sample grid to the world so the shower stays put as the
	// party walks.  (From v0.2.1; the weather is Climate::sample, over the hd_lights.txt regions.)
	auto& showers = frame.showers;
	if (in_dungeon || !frame.hd_weather || !main_actor) {
		showers = {};
	} else {
		const Tile_coord at     = main_actor->get_tile();
		constexpr int    stride = 32;
		const int        ox     = (at.tx / stride - 1) * stride;
		const int        oy     = (at.ty / stride - 1) * stride;
		const int        minute = clock->get_total_minutes();
		if (!seasons || climate.quiet) {
			showers.peak = showers.spacing = 0;
		} else if (!showers.spacing || showers.minute != minute || showers.x != ox * c_tilesize || showers.y != oy * c_tilesize) {
			showers.minute  = minute;
			showers.x       = float(ox * c_tilesize);
			showers.y       = float(oy * c_tilesize);
			showers.spacing = float(stride * c_tilesize);
			showers.peak    = 0;
			for (int y = 0; y < 4; ++y) {
				for (int x = 0; x < 4; ++x) {
					const int tx    = (ox + x * stride + c_num_tiles) % c_num_tiles;
					const int ty    = (oy + y * stride + c_num_tiles) % c_num_tiles;
					float&    value = showers.grid[y][x];
					value           = Climate::sample(tx, ty, minute).rain;
					showers.peak    = std::max(showers.peak, value);
				}
			}
		}
		// Scripted rain has no position. Start its leading edge upwind
		// once, then let it pass the Avatar independently of the camera.
		const int   half_tile = c_tilesize / 2;
		const float x         = float(at.tx * c_tilesize + half_tile);
		const float y         = float(at.ty * c_tilesize + half_tile);
		if (fall_rain > 0 && showers.amount == 0) {
			showers.front_x         = x;
			showers.front_y         = y;
			showers.age             = 0;
			showers.initial_wetness = frame.wetness;
		} else if (fall_rain > 0) {
			showers.age = std::min(16.0f, showers.age + cloud_dt);
			if (std::abs(x - showers.front_x) + std::abs(y - showers.front_y) > 512) {
				showers.age = 16.0f;    // Teleported into an ongoing storm.
			}
		}
		showers.amount = fall_rain;
	}
	// (The game itself has no fog at night; the lighting keeps it.)
	const float fog_amount = std::max((fog || clock->is_foggy()) ? 1.0f : 0.0f, seasons ? sky.fog : 0.0f);
	frame.fog              = !in_dungeon && frame.hd_weather ? blend(frame.fog, fog_amount) : 0.0f;
	// Clouds' shadows: many when it's cloudy, a few on a fair day, or as
	// set; eased in and out.
	float cloud_target = clouds ? 1.0f : seasons ? 0.1f + 0.9f * sky.cloud : 0.35f;
	// Fireflies and butterflies keep to warm days and nights, not over snow.
	// (Without seasons: not on ground that is always snow and ice.)
	frame.insects = seasons ? std::clamp((sky.temp - 6.0f) / 4.0f, 0.0f, 1.0f) * (frame.snow_cover < 0.15f ? 1.0f : 0.0f)
					: frame.snow_cover < 0.15f && Frozen_ground(Game_window::get_instance()) < 0.15f ? 1.0f
																									 : 0.0f;
	switch (frame.cloud_mode) {
	case 1:
		cloud_target = 0;
		break;
	case 2:
		cloud_target = 0.35f;
		break;
	case 3:
		cloud_target = 1.0f;
		break;
	default:
		break;
	}
	if (in_dungeon || !frame.hd_weather) {
		cloud_target = 0;
	}
	frame.clouds += (cloud_target - frame.clouds) * ease;
	// Surfaces get wet in the rain and dry off slowly afterwards; snow
	// settles and melts (real-time seconds).
	// (changed from v0.3.2: the one clock above, cloud_dt, not a second one.)
	const float dt = cloud_dt;
	if (!frame.ground_held) {
		frame.fx_wetness    = std::clamp(frame.fx_wetness + dt * (fall_rain > 0.05f ? 0.25f * fall_rain : -0.01f), 0.0f, 1.0f);
		frame.fx_snow_cover = std::clamp(frame.fx_snow_cover + dt * (fall_snow > 0.05f ? 0.03f * fall_snow : -0.006f), 0.0f, 1.0f);
		// A new climate sample can be dry or bare just across the next
		// boundary. Let puddles and settled snow recede more slowly than
		// the weather overhead, even when crossing back and forth.  The
		// ground as the days' weather has left it, eased, for going somewhere else.
		const float k      = 1.0f - std::exp(-dt / 1.5f);
		const float drying = 1.0f - std::exp(-dt / 12.0f);
		auto        ground = [k, drying](float& current, float target) {
            current += (target - current) * (target < current ? drying : k);
            if (target == 0 && current < 0.001f) {
                current = 0;
            }
		};
		ground(frame.wetness, std::max(frame.fx_wetness, seasons ? climate.ground().wet : 0.0f));
		ground(frame.snow_cover, std::max(frame.fx_snow_cover, seasons ? climate.ground().snow : 0.0f));
		// Puddles frozen over: only with the seasons, which know the frosts.
		frame.ice += ((seasons ? climate.ground().ice : 0.0f) - frame.ice) * k;
	}
	// The wind: a gale as the weather has it (or a blizzard the game's
	// scripts or the test window started), or as set by hand.  Eased (it
	// gets up and dies down over some seconds), and summed for what it
	// blows along.  (None underground.)
	if (seasons) {
		gale = std::max(gale, sky.gale);
	}
	if (!frame.hd_weather || in_dungeon) {
		gale = 0;
	}
	if (frame.gale_held >= 0) {
		gale = frame.gale_held;
	}
	frame.gale += (gale - frame.gale) * (1.0f - std::exp(-dt / 4.0f));
	frame.gale_drift += frame.gale * dt;
	// The trees: rain comes on a wind that tosses them, a thunderstorm on
	// one that's nearly a gale.  (Theirs alone: what else goes by the wind
	// keeps to the breeze and the gale.)
	float blow = gale;
	if (frame.hd_weather && !in_dungeon) {
		const float storm = std::max(thunder && rain > 0.05f ? 1.0f : 0.0f, seasons ? sky.storm : 0.0f);
		blow              = std::max(
                {blow, 0.9f * storm, 0.5f * std::clamp(rain / 0.3f, 0.0f, 1.0f), 0.25f * std::clamp(snow / 0.3f, 0.0f, 1.0f)});
	}
	frame.tree_wind += (blow - frame.tree_wind) * (1.0f - std::exp(-dt / 4.0f));
}

/*
 *  The frames an animated shape goes through, as one area round its hot spot (cached).  From f2fdb21 gamewin.cc.
 */
static TileRect Animated_reach(int shnum, int frnum) {
	static std::unordered_map<uint32, TileRect> known;
	const int                                   rotflag = frnum & (1 << 5);
	const int                                   frame   = frnum & ~(1 << 5);
	const ShapeID                               shp(shnum, frame);
	const int                                   total = shp.get_num_frames();
	if (total <= 0) {
		return TileRect(0, 0, 0, 0);
	}
	const Animation_info* aniinf = ShapeID::get_info(shnum).get_animation_info_safe(shnum, total);
	const int             cnt    = aniinf ? aniinf->get_frame_count() : -1;
	int                   count  = cnt < 0 || cnt > total ? total : std::max(cnt, 1);
	int                   first  = count == total ? 0 : frame - frame % count;
	if (first + count > total) {
		count = total - first;
	}
	const uint32 key = (uint32(shnum) << 16) | uint32((first | rotflag) & 0xffff);
	if (const auto it = known.find(key); it != known.end()) {
		return it->second;
	}
	TileRect reach(0, 0, 0, 0);
	for (int f = first; f < first + count; f++) {
		const ShapeID      each(shnum, f | rotflag);
		const Shape_frame* s = each.get_shape();
		if (!s || s->is_empty()) {
			continue;
		}
		const TileRect one(-s->get_xleft(), -s->get_yabove(), s->get_width(), s->get_height());
		reach = reach.w > 0 ? reach.add(one) : one;
	}
	known[key] = reach;
	return reach;
}

/*
 *  The screen area something's sorted for painting by (Ordering_info): where it's drawn, and in Relit mode, for
 *  animated scenery, over all the frames it goes through.  (Changed from f2fdb21 gamewin.cc: stock (order_beside
 *  off) is get_shape_rect; the smooth-walk widening for people is left out, as our smooth walking is our own and the
 *  phase 1 scenes are still.)
 */
TileRect Game_window::get_sort_rect(const Game_object* obj) const {
	TileRect r = get_shape_rect(obj);
	if (!Game_object::order_beside || r.w <= 0 || obj->as_actor()) {
		return r;
	}
	if (obj->get_info().is_animated()) {
		if (const Shape_frame* cur = obj->get_shape()) {
			const TileRect reach = Animated_reach(obj->get_shapenum(), obj->get_framenum());
			if (reach.w > 0) {
				r = r.add(TileRect(r.x + cur->get_xleft() + reach.x, r.y + cur->get_yabove() + reach.y, reach.w, reach.h));
			}
		}
	}
	return r;
}
