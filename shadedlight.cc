/*
 *  shadedlight.cc - Height-aware "shaded light" scene record.
 *
 *  Copyright (C) 2025  The Exult Team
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

#include "shadedlight.h"

#include "Configuration.h"
#include "actors.h"
#include "chunks.h"
#include "data/exult_bg_flx.h"
#include "data/exult_si_flx.h"
#include "data_utils.h"
#include "databuf.h"
#include "effects.h"
#include "environment.h"
#include "exceptions.h"
#include "exult.h"
#include "fnames.h"
#include "game.h"
#include "gameclk.h"
#include "gamemap.h"
#include "gamewin.h"
#include "gpuworld/gpuworld.h"
#include "ibuf8.h"
#include "ignore_unused_variable_warning.h"
#include "iwin8.h"
#include "lut_look.h"
#include "monsters.h"
#include "moons_core.h"
#include "objiter.h"
#include "palette.h"
#include "ready.h"
#include "schedule.h"
#include "shadedgrid.h"
#include "shadedweather.h"
#include "shapeinf.h"
#include "shapevga.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#ifdef HAVE_PNG_H
#	include <png.h>
#endif

// The classifier, on a 1x1 tile, 4-lift box (8 x 8 px footprint, 16 px high).
static_assert(Shaded_classify_box(-20, -20, 8, 8, 16).facing == shaded_face_top);
static_assert(Shaded_classify_box(-20, -20, 8, 8, 16).dz_px == 16);
static_assert(Shaded_classify_box(0, -5, 8, 8, 16).facing == shaded_face_east);
static_assert(Shaded_classify_box(0, -5, 8, 8, 16).dz_px == 0);
static_assert(Shaded_classify_box(-3, 0, 8, 8, 16).facing == shaded_face_south);
static_assert(Shaded_classify_box(-3, 0, 8, 8, 16).dz_px == 0);
static_assert(Shaded_classify_box(-10, -6, 8, 8, 16).facing == shaded_face_south);
static_assert(Shaded_classify_box(-10, -6, 8, 8, 16).dz_px == 6);
static_assert(Shaded_classify_box(-40, -40, 8, 8, 16).facing == (shaded_face_east | shaded_face_clamped));
static_assert(Shaded_classify_box(-40, -40, 8, 8, 16).dz_px == 16);
// Flats are ground at the bottom of the box.
static_assert(Shaded_classify_box(-3, -3, 8, 8, 0).facing == shaded_face_ground);
static_assert(Shaded_classify_box(-3, -9, 8, 8, 0).facing == (shaded_face_ground | shaded_face_clamped));
// Mirrored frames swap x and y sizes, which swaps the south and east faces.
static_assert(Shaded_classify_box(-10, -6, 8, 16, 16).facing == shaded_face_south);
static_assert(Shaded_classify_box(-6, -10, 16, 8, 16).facing == shaded_face_east);
static_assert(Shaded_classify_box(-10, -6, 8, 16, 16).dz_px == Shaded_classify_box(-6, -10, 16, 8, 16).dz_px);
// The default rows: candle, torch and lamp.
static_assert(Shaded_default_light(1).radius == 4 && Shaded_default_light(1).brightness == 60);
static_assert(Shaded_default_light(5).radius == 8 && Shaded_default_light(5).brightness == 100);
static_assert(Shaded_default_light(7).radius == 10 && Shaded_default_light(7).brightness == 120);
// Falloff: full at the light, a quarter half way out (in d^2), none past R.
static_assert(Shaded_falloff(0.0f) == 1.0f);
static_assert(Shaded_falloff(0.5f) == 0.25f);
static_assert(Shaded_falloff(1.0f) == 0.0f && Shaded_falloff(2.0f) == 0.0f);
// Soft falloff: full at the light, 1/32 half way out (in d^2), none past R.
static_assert(Shaded_soft_falloff(0.0f) == 1.0f);
static_assert(Shaded_soft_falloff(0.5f) == 0.03125f);
static_assert(Shaded_soft_falloff(1.0f) == 0.0f && Shaded_soft_falloff(2.0f) == 0.0f);
// Dither thresholds: inside (0, 1), repeating every 4 pixels.
static_assert(Shaded_bayer4(0, 0) == 0.5f / 16.0f && Shaded_bayer4(3, 3) == 5.5f / 16.0f);
static_assert(Shaded_bayer4(0, 3) == 15.5f / 16.0f && Shaded_bayer4(4, -4) == Shaded_bayer4(0, 0));
// Facing: a south face sees lights to its south, an east face lights to
// its east, and tops and ground only lights above them.
static_assert(Shaded_faces_light(shaded_face_south, 0.0f, 2.0f, 0.0f));
static_assert(!Shaded_faces_light(shaded_face_south, 0.0f, -2.0f, 0.0f));
static_assert(Shaded_faces_light(shaded_face_east, 2.0f, 0.0f, 0.0f));
static_assert(!Shaded_faces_light(shaded_face_east, -2.0f, 0.0f, 0.0f));
static_assert(Shaded_faces_light(shaded_face_top, 1.0f, 1.0f, 0.5f));
static_assert(!Shaded_faces_light(shaded_face_top, 1.0f, 1.0f, -0.5f));
static_assert(!Shaded_faces_light(shaded_face_ground | shaded_face_clamped, 0.0f, 0.0f, -1.0f));
// Luminance weights sum to 1: white is 63 * 1000.
static_assert(Shaded_luminance(63, 63, 63) == 63000 && Shaded_luminance(0, 0, 0) == 0);
static_assert(Shaded_luminance(0, 63, 0) > Shaded_luminance(63, 0, 0) && Shaded_luminance(63, 0, 0) > Shaded_luminance(0, 0, 63));
// The cycling colours are left alone.
static_assert(shaded_last_lit_index == 0xdf && shaded_remap_size == 32 * 256);
// Projecting a recorded pixel's world position gives the pixel back.
static_assert(Shaded_project(Shaded_unproject(37, 2.5f, 100, 3, 8.0f, 4.0f), 2.5f, 100, 3, 8.0f, 4.0f) == 37.0f);
static_assert(Shaded_project(Shaded_unproject(-6, 0.0f, 2000, 0, 8.0f, 4.0f), 0.0f, 2000, 0, 8.0f, 4.0f) == -6.0f);
// Shortest way round the world.
static_assert(Shaded_wrap_delta(3070.0f) == -2.0f && Shaded_wrap_delta(-3070.0f) == 2.0f && Shaded_wrap_delta(5.0f) == 5.0f);
// A point light's target is the light, a directional one 64 units on.
static_assert(
		Shaded_shadow_target(Shaded_light_record{1.0f, 2.0f, 3.0f, 4, 1, 1, 1, 1, 0, 0, 0, 0}, Shaded_point{3071.0f, 2.0f, 0.0f}).x
		== 3073.0f);
static_assert(
		Shaded_shadow_target(
				Shaded_light_record{0.5f, 0.0f, 0.25f, 4, 1, 1, 1, 1, shaded_light_directional, 0, 0, 0},
				Shaded_point{10.0f, 10.0f, 0.0f})
				.z
		== 16.0f);

namespace {
	constexpr float box_lo[3] = {0.0f, 0.0f, 0.0f};
	constexpr float box_hi[3] = {2.0f, 2.0f, 2.0f};
	constexpr float q_out[3]  = {4.0f, 1.0f, 1.0f};
	constexpr float q_in[3]   = {1.0f, 1.0f, 1.5f};
	constexpr float q_edge[3] = {3.0f, 3.0f, 1.0f};
}    // namespace

// A grid ray to a lamp stops a margin before the lamp's own box, misses
// it unchanged, and is empty from inside it.
static_assert(Shaded_clip_to_box(Shaded_point{4.0f, 1.0f, 1.0f}, Shaded_point{0.0f, 1.0f, 1.0f}, box_lo, box_hi, 0.5f).x == 2.5f);
static_assert(Shaded_clip_to_box(Shaded_point{4.0f, 5.0f, 1.0f}, Shaded_point{1.0f, 5.0f, 1.0f}, box_lo, box_hi, 0.5f).x == 1.0f);
static_assert(Shaded_clip_to_box(Shaded_point{1.0f, 1.0f, 1.0f}, Shaded_point{1.5f, 1.0f, 1.0f}, box_lo, box_hi, 0.5f).x == 1.0f);
// Signed box distance: 2 tiles outside, half a tile inside, a corner.
static_assert(Shaded_box_sd(q_out, box_lo, box_hi).outside2 == 4.0f && Shaded_box_sd(q_out, box_lo, box_hi).inside == 0.0f);
static_assert(Shaded_box_sd(q_in, box_lo, box_hi).outside2 == 0.0f && Shaded_box_sd(q_in, box_lo, box_hi).inside == -0.5f);
static_assert(Shaded_box_sd(q_edge, box_lo, box_hi).outside2 == 2.0f);
// Cone visibility: half at the edge, full a cone radius out, none as far in.
static_assert(Shaded_cone_visibility(0.0f, 0.5f, false) == 0.5f);
static_assert(Shaded_cone_visibility(0.5f, 0.5f, false) == 1.0f && Shaded_cone_visibility(-0.5f, 0.5f, false) == 0.0f);
static_assert(Shaded_cone_visibility(0.03125f, 0.0f, false) == 0.75f);    // Cone at least 1/16.
static_assert(Shaded_cone_visibility(0.01f, 0.5f, true) == 1.0f && Shaded_cone_visibility(-0.01f, 0.5f, true) == 0.0f);

namespace {
	// Octahedral normals round-trip within 2/127 per component.
	constexpr bool Normal_round_trip(float x, float y, float z) {
		const float          len = Shaded_sqrt(x * x + y * y + z * z);
		const Shaded_normalf n   = Shaded_decode_normal(Shaded_encode_normal(x / len, y / len, z / len));
		auto                 off = [](float a, float b) {
            return (a > b ? a - b : b - a) > 2.0f / 127.0f;
		};
		return !off(n.x, x / len) && !off(n.y, y / len) && !off(n.z, z / len);
	}

	constexpr Shaded_object_volume vol_bush{
			{10.0f, 10.0f, 1.0f},
            { 1.0f,  1.5f, 0.5f},
            0.0f, 0.0f, static_cast<int32_t>(Shaded_volume::round), {    0,     0,    0}
    };
	constexpr Shaded_object_volume vol_tree{
			{10.0f, 10.0f, 12.0f},
            { 2.0f,  2.0f,  2.0f},
            0.25f, 12.0f, static_cast<int32_t>(Shaded_volume::tree), {    0,     0,     0}
    };
	constexpr float q_centre[3] = {0.0f, 0.0f, 0.0f};
	constexpr float q_beyond[3] = {2.0f, 0.0f, 0.0f};     // 1 tile past the x radius.
	constexpr float q_trunk[3]  = {0.1f, 0.0f, -4.0f};    // Under the crown, in the trunk.
	constexpr float q_beside[3] = {1.0f, 0.0f, -4.0f};    // Beside the trunk.

	constexpr bool Near(float a, float b, float e) {
		return (a > b ? a - b : b - a) <= e;
	}
}    // namespace

static_assert(Shaded_sqrt(16.0f) == 4.0f && Near(Shaded_sqrt(2.0f), 1.41421356f, 1e-6f));
static_assert(Normal_round_trip(0.0f, 0.0f, 1.0f));      // Up.
static_assert(Normal_round_trip(0.0f, 1.0f, 0.0f));      // South.
static_assert(Normal_round_trip(1.0f, 0.0f, 0.0f));      // East.
static_assert(Normal_round_trip(0.3f, -0.5f, -0.2f));    // Below the horizon.
static_assert(Normal_round_trip(-0.6f, 0.6f, 0.5f));
static_assert(Shaded_encode_normal(0.0f, 0.0f, 1.0f) == 0);    // Up is 0, as are box pixels.
// Rounded shadow volumes: inside is negative, a tile out about +1, and a
// tree's trunk is solid under its crown.
static_assert(Shaded_rounded_sd(q_centre, vol_bush, 0.5f) < 0.0f);
static_assert(Near(Shaded_rounded_sd(q_beyond, vol_bush, 0.5f), 1.0f, 0.1f));
static_assert(Shaded_rounded_sd(q_trunk, vol_tree, 0.5f) < 0.0f);
static_assert(Near(Shaded_rounded_sd(q_beside, vol_tree, 0.5f), 0.75f, 0.01f));

namespace {
	constexpr uint8_t field_clear[8] = {254, 254, 254, 254, 254, 254, 254, 254};
	constexpr uint8_t field_solid[8] = {255, 255, 255, 255, 255, 255, 255, 255};
	constexpr uint8_t field_wall[8]  = {255, 0, 255, 0, 255, 0, 255, 0};    // Solid at x, dark at x + 1.
	constexpr uint8_t field_half[8]  = {254, 0, 254, 0, 254, 0, 254, 0};
	constexpr uint8_t field_lit[8]   = {255, 254, 255, 254, 255, 254, 255, 254};
}    // namespace

// Solid-aware trilinear: solid cells are left out, all solid is open.
static_assert(Shaded_solid_trilinear(field_clear, 0.25f, 0.5f, 0.75f) == 1.0f);
static_assert(Shaded_solid_trilinear(field_solid, 0.5f, 0.5f, 0.5f) == 1.0f);
static_assert(Shaded_solid_trilinear(field_wall, 0.5f, 0.5f, 0.5f) == 0.0f);
static_assert(Shaded_solid_trilinear(field_half, 0.5f, 0.5f, 0.5f) == 0.5f);
static_assert(Shaded_solid_trilinear(field_lit, 0.25f, 0.5f, 0.5f) == 1.0f);

/*
 *  A small persistent thread pool for the light pass.  run() hands bands
 *  out to the workers and the calling thread, and returns when all are
 *  done.
 */
class Shaded_workers {
public:
	explicit Shaded_workers(int threads) {
		for (int i = 1; i < threads; i++) {
			workers.emplace_back([this]() {
				work();
			});
		}
	}

	~Shaded_workers() {
		{
			const std::lock_guard<std::mutex> lock(mutex);
			stop = true;
		}
		wake.notify_all();
		for (auto& worker : workers) {
			worker.join();
		}
	}

	Shaded_workers(const Shaded_workers&)            = delete;
	Shaded_workers& operator=(const Shaded_workers&) = delete;

	int size() const {
		return static_cast<int>(workers.size()) + 1;
	}

	void run(int bands, const std::function<void(int)>& job) {
		{
			const std::lock_guard<std::mutex> lock(mutex);
			current    = &job;
			band_count = bands;
			next_band  = 0;
			remaining  = bands;
			generation++;
		}
		wake.notify_all();
		std::unique_lock<std::mutex> lock(mutex);
		take_bands(lock);
		done.wait(lock, [this]() {
			return remaining == 0;
		});
		current = nullptr;
	}

private:
	std::vector<std::thread>        workers;
	std::mutex                      mutex;
	std::condition_variable         wake;
	std::condition_variable         done;
	const std::function<void(int)>* current    = nullptr;
	int                             band_count = 0;
	int                             next_band  = 0;
	int                             remaining  = 0;
	uint64_t                        generation = 0;
	bool                            stop       = false;

	// Run bands until none are left; the lock is held on entry and exit.
	void take_bands(std::unique_lock<std::mutex>& lock) {
		while (next_band < band_count) {
			const int                       band = next_band++;
			const std::function<void(int)>* job  = current;
			lock.unlock();
			(*job)(band);
			lock.lock();
			if (--remaining == 0) {
				done.notify_all();
			}
		}
	}

	void work() {
		uint64_t                     seen = 0;
		std::unique_lock<std::mutex> lock(mutex);
		while (true) {
			wake.wait(lock, [this, seen]() {
				return stop || generation != seen;
			});
			if (stop) {
				return;
			}
			seen = generation;
			take_bands(lock);
		}
	}
};

namespace {
	constexpr int lut_size = 64;    // False colour codes per view.

	struct Rgb {
		int r, g, b;
	};

	Shaded_rect Intersect(const Shaded_rect& a, const Shaded_rect& b) {
		const int x0 = std::max(a.x, b.x);
		const int y0 = std::max(a.y, b.y);
		const int x1 = std::min(a.x + a.w, b.x + b.w);
		const int y1 = std::min(a.y + a.h, b.y + b.h);
		if (x1 <= x0 || y1 <= y0) {
			return Shaded_rect{};
		}
		return Shaded_rect{x0, y0, x1 - x0, y1 - y0};
	}

	// Blue (low) through cyan, green and yellow to red (high); t in [0, 1].
	Rgb Height_colour(float t) {
		static const Rgb stops[] = {
				{ 30,  40, 150},
                { 40, 170, 220},
                { 60, 200,  80},
                {240, 220,  60},
                {230,  50,  40}
        };
		t               = std::clamp(t, 0.0f, 1.0f) * 4.0f;
		const int   i   = std::min(static_cast<int>(t), 3);
		const float f   = t - static_cast<float>(i);
		auto        mix = [f](int a, int b) {
            return static_cast<int>(static_cast<float>(a) + (static_cast<float>(b - a) * f));
		};
		return Rgb{mix(stops[i].r, stops[i + 1].r), mix(stops[i].g, stops[i + 1].g), mix(stops[i].b, stops[i + 1].b)};
	}

	Rgb Facing_colour(uint8_t facing) {
		Rgb col;
		switch (facing & shaded_face_mask) {
		case shaded_face_ground:
			col = Rgb{60, 140, 60};
			break;
		case shaded_face_top:
			col = Rgb{235, 215, 80};
			break;
		case shaded_face_south:
			col = Rgb{70, 110, 235};
			break;
		case shaded_face_east:
			col = Rgb{225, 70, 60};
			break;
		case shaded_face_rounded:
			col = Rgb{200, 120, 220};
			break;
		default:
			return Rgb{0, 0, 0};
		}
		if (facing & shaded_face_clamped) {
			col = Rgb{col.r * 6 / 10, col.g * 6 / 10, col.b * 6 / 10};
		}
		return col;
	}

	// Well spread, fairly bright colour per object id; black for none.
	Rgb Id_colour(unsigned id) {
		if (id == shaded_id_none) {
			return Rgb{0, 0, 0};
		}
		const uint32_t h = static_cast<uint32_t>(id) * 2654435761u;
		return Rgb{
				static_cast<int>(64 + ((h >> 24) % 192)), static_cast<int>(64 + ((h >> 16) % 192)),
				static_cast<int>(64 + ((h >> 8) % 192))};
	}

	// Face and height of one pixel of an object; (u, v) from its origin.
	// Rounded volumes are recorded by record_rounded; their non-RLE frames
	// and every box object come here.
	inline Shaded_box_hit Classify(const Shaded_object_context& obj, int u, int v) {
		return Shaded_classify_box(u, v, obj.xpx, obj.ypx, obj.hpx);
	}

	// Raw row pointers into the three buffers (fast even unoptimised).
	struct Shaded_row {
		uint16_t* height;
		uint8_t*  facing;
		uint16_t* ids;

		Shaded_row(Shaded_scene_buffers& buf, int x, int y) {
			const int idx = buf.index(x, y);
			height        = buf.height_map.data() + idx;
			facing        = buf.facing_map.data() + idx;
			ids           = buf.object_ids.data() + idx;
		}
	};

	using Light_table = std::map<std::pair<int, int>, Shaded_light_entry>;

	/*
	 *  Reads the lights section of shaded_light.txt:
	 *      shape/frame/radius/brightness/red/green/blue/height/flags
	 *  A field left blank, or left out at the end of the row, is kept as
	 *  shaded_light_inherit: the light's own light_data brightness gives it
	 *  (Shaded_default_light).  Patch rows replace static rows with the
	 *  same shape and frame.  The glows section has the same rows; its blank
	 *  fields come from Shaded_default_glow and every row is a glow.
	 */
	class Shaded_light_reader final : public Base_reader {
		Light_table& table;
		bool         glows;    // The glows section: every row is a glow.
	protected:
		void read_data(std::istream& in, size_t index, int version, bool patch, Exult_Game game, bool binary) override {
			ignore_unused_variable_warning(index, version, patch, game, binary);
			const int shape = ReadInt(in, -1);
			int       frame = ReadInt(in, -1);
			if (shape < 0) {
				return;
			}
			frame = frame < 0 ? -1 : (frame & 0xff);
			// The rest of the row, one field per '/'.
			std::string rest;
			std::getline(in, rest);
			std::vector<std::string> fields;
			std::stringstream        split(rest);
			for (std::string field; std::getline(split, field, '/');) {
				fields.push_back(field);
			}
			auto field = [&fields](size_t i) {
				if (i >= fields.size()) {
					return shaded_light_inherit;
				}
				const std::string& f     = fields[i];
				const size_t       first = f.find_first_not_of(" \t\r");
				if (first == std::string::npos) {
					return shaded_light_inherit;
				}
				char*      end   = nullptr;
				const long value = std::strtol(f.c_str() + first, &end, 10);
				return end == f.c_str() + first ? shaded_light_inherit : static_cast<int>(value);
			};
			auto clamped = [](int v, int lo, int hi) {
				return v == shaded_light_inherit ? v : std::clamp(v, lo, hi);
			};
			Shaded_light_entry entry;
			entry.radius     = clamped(field(0), 0, std::numeric_limits<int>::max());
			entry.brightness = clamped(field(1), 0, std::numeric_limits<int>::max());
			entry.red        = clamped(field(2), 0, 255);
			entry.green      = clamped(field(3), 0, 255);
			entry.blue       = clamped(field(4), 0, 255);
			entry.height     = field(5);
			entry.flags      = field(6);
			if (entry.flags != shaded_light_inherit) {
				entry.flags &= shaded_light_area | shaded_light_off | shaded_row_glow | shaded_row_hidden | shaded_row_soft;
			}
			if (glows) {
				entry.flags = entry.flags == shaded_light_inherit ? shaded_row_glow : (entry.flags | shaded_row_glow);
			}
			table[std::make_pair(shape, frame)] = entry;
		}

	public:
		explicit Shaded_light_reader(Light_table& t, bool glow_rows = false) : Base_reader(false), table(t), glows(glow_rows) {}
	};

	using Volume_table = std::map<std::pair<int, int>, uint8_t>;

	/*
	 *  Reads the volumes section of shaded_light.txt:
	 *      shape/frame/kind
	 *  Patch rows replace static rows with the same shape and frame.
	 */
	class Shaded_volume_reader final : public Base_reader {
		Volume_table& table;

	protected:
		void read_data(std::istream& in, size_t index, int version, bool patch, Exult_Game game, bool binary) override {
			ignore_unused_variable_warning(index, version, patch, game, binary);
			const int shape = ReadInt(in, -1);
			int       frame = ReadInt(in, -1);
			const int kind  = ReadInt(in, -1);
			if (shape < 0 || kind < 0) {
				return;
			}
			frame = frame < 0 ? -1 : (frame & 31);

			table[std::make_pair(shape, frame)] = static_cast<uint8_t>(std::min(kind, shaded_volume_kinds - 1));
		}

	public:
		explicit Shaded_volume_reader(Volume_table& t) : Base_reader(false), table(t) {}
	};

	/*
	 *  Reads the magic section of shaded_light.txt, the light spells:
	 *      kind/radius/brightness/red/green/blue/height/flags
	 *  Kind 0 is Light, 1 is Great Light.  Patch rows replace static rows
	 *  with the same kind.
	 */
	class Shaded_magic_reader final : public Base_reader {
		std::array<Shaded_light_entry, shaded_magic_kinds>& table;

	protected:
		void read_data(std::istream& in, size_t index, int version, bool patch, Exult_Game game, bool binary) override {
			ignore_unused_variable_warning(index, version, patch, game, binary);
			const int kind = ReadInt(in, -1);
			if (kind < 0 || kind >= shaded_magic_kinds) {
				return;
			}
			const Shaded_light_entry def = Shaded_default_magic(kind);
			Shaded_light_entry       entry;
			entry.radius     = std::max(ReadInt(in, def.radius), 0);
			entry.brightness = std::max(ReadInt(in, def.brightness), 0);
			entry.red        = std::clamp(ReadInt(in, def.red), 0, 255);
			entry.green      = std::clamp(ReadInt(in, def.green), 0, 255);
			entry.blue       = std::clamp(ReadInt(in, def.blue), 0, 255);
			entry.height     = ReadInt(in, def.height);
			entry.flags      = ReadInt(in, def.flags) & (shaded_light_area | shaded_light_off);
			table[kind]      = entry;
		}

	public:
		explicit Shaded_magic_reader(std::array<Shaded_light_entry, shaded_magic_kinds>& t) : Base_reader(false), table(t) {}
	};

	// FNV-1a over 32-bit values.
	void Hash_add(uint64_t& hash, int32_t value) {
		auto v = static_cast<uint32_t>(value);
		for (int i = 0; i < 4; i++) {
			hash ^= v & 0xffu;
			hash *= 1099511628211ull;
			v >>= 8;
		}
	}

	// The game and mod, to notice when data must be read again.
	std::string Game_key() {
		return std::to_string(static_cast<int>(Game::get_game_type())) + "/" + Game::get_gametitle() + "/" + Game::get_modtitle();
	}

	const char* Row_name(Shaded_light_row row) {
		switch (row) {
		case Shaded_light_row::exact:
			return "table exact";
		case Shaded_light_row::wildcard:
			return "table wildcard";
		case Shaded_light_row::formula:
			break;
		}
		return "default";
	}

	// Screen map cell size: 1, 2 or 4 pixels.
	int Shadow_resolution(int value) {
		return value >= 4 ? 4 : (value >= 2 ? 2 : 1);
	}

	// How much an object stops light in the screen-space shadow trace:
	// people fully (they are not in the grid); shapes the grid lets light
	// through (glass, bars, canopy, open doors) not at all, as the grid
	// already applies their share, except rounded ones (a tree's canopy)
	// stop the rest of it in the shape of their volume; other solid shapes
	// with height fully.
	uint8_t Screen_opacity(const Game_object& obj, const Shape_info& info, int frame, Shaded_volume volume) {
		if (obj.as_actor()) {
			return 255;
		}
		const Shaded_grid* grid  = Shaded_grid::active;
		const int          shape = obj.get_shapenum();
		if (grid && grid->get_rules().has_shape(shape)) {
			const int percent = grid->get_rules().lookup(shape, frame).percent;
			if (percent > 0) {
				return volume == Shaded_volume::box ? 0 : static_cast<uint8_t>(255 * (100 - std::min(percent, 100)) / 100);
			}
		}
		return info.is_solid() && info.get_3d_height() > 0 ? 255 : 0;
	}
}    // namespace

/*
 *  Writes rows of 8-bit RGB (or 16-bit big-endian grey) as a PNG.  Returns
 *  false on failure or without PNG support.
 */
bool Shaded_write_png(const std::string& path, int w, int h, bool grey16, const std::vector<unsigned char>& data) {
#ifdef HAVE_PNG_H
	FILE* fp = fopen(path.c_str(), "wb");
	if (!fp) {
		return false;
	}
	png_structp png  = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	png_infop   info = png ? png_create_info_struct(png) : nullptr;
	if (!png || !info) {
		png_destroy_write_struct(&png, &info);
		fclose(fp);
		return false;
	}
	if (setjmp(png_jmpbuf(png))) {
		png_destroy_write_struct(&png, &info);
		fclose(fp);
		return false;
	}
	png_init_io(png, fp);
	png_set_IHDR(
			png, info, static_cast<png_uint_32>(w), static_cast<png_uint_32>(h), grey16 ? 16 : 8,
			grey16 ? PNG_COLOR_TYPE_GRAY : PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
			PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png, info);
	const size_t                 row_bytes = static_cast<size_t>(w) * (grey16 ? 2 : 3);
	std::vector<png_const_bytep> rows(static_cast<size_t>(h));
	for (int y = 0; y < h; y++) {
		rows[static_cast<size_t>(y)] = data.data() + static_cast<size_t>(y) * row_bytes;
	}
	png_write_rows(png, const_cast<png_bytepp>(rows.data()), static_cast<png_uint_32>(h));
	png_write_end(png, info);
	png_destroy_write_struct(&png, &info);
	fclose(fp);
	return true;
#else
	ignore_unused_variable_warning(path, w, h, grey16, data);
	return false;
#endif
}

Shaded_rect Shaded_scene_buffers::bounds() const {
	if (stride <= 0) {
		return Shaded_rect{};
	}
	const int row0 = origin / stride;
	const int col0 = origin - row0 * stride;
	return Shaded_rect{-col0, -row0, width, height};
}

void Shaded_cpu::clear_rect(Shaded_scene_buffers& buf, const Shaded_rect& r) {
	fill_plane(buf, r, 0, shaded_face_none, shaded_id_none);
}

void Shaded_cpu::fill_plane(Shaded_scene_buffers& buf, const Shaded_rect& r, uint16_t height, uint8_t facing, uint16_t id) {
	for (int y = r.y; y < r.y + r.h; y++) {
		const Shaded_row row(buf, r.x, y);
		std::fill_n(row.height, r.w, height);
		std::memset(row.facing, facing, static_cast<size_t>(r.w));
		std::fill_n(row.ids, r.w, id);
	}
}

void Shaded_cpu::record_spans(
		Shaded_scene_buffers& buf, const Shaded_rect& clip, const Shaded_object_context& obj, const unsigned char* rle, int xoff,
		int yoff, int skip_from) {
	// Same format as Image_buffer8::paint_rle.
	const int    right  = clip.x + clip.w;
	const int    bottom = clip.y + clip.h;
	const uint8* in     = rle;
	int          scanlen;
	while ((scanlen = little_endian::Read2(in)) != 0) {
		const int encoded = scanlen & 1;
		scanlen           = scanlen >> 1;
		const int  scanx  = xoff + static_cast<sint16>(little_endian::Read2(in));
		const int  scany  = yoff + static_cast<sint16>(little_endian::Read2(in));
		const bool row_on = scany >= clip.y && scany < bottom;
		// Record count pixels from x; pix = their values (nullptr: all pixv).
		auto run = [&](int x, int count, const uint8* pix, int pixv) {
			if (!row_on) {
				return;
			}
			const int x0 = std::max(x, clip.x);
			const int x1 = std::min(x + count, right);
			if (x0 >= x1) {
				return;
			}
			const Shaded_row row(buf, x0, scany);
			const int        v = scany - obj.oy;
			if (skip_from > 0xfe) {
				// Every pixel is recorded: the row in runs.
				Shaded_record_box_row(
						x0 - obj.ox, x1 - x0, v, obj.xpx, obj.ypx, obj.hpx, obj.base_height, obj.id, row.height, row.facing,
						row.ids);
				return;
			}
			for (int px = x0; px < x1; px++) {
				const int val = pix ? pix[px - x] : pixv;
				if (val >= skip_from && val <= 0xfe) {
					continue;    // Blended, so what is beneath shows.
				}
				const Shaded_box_hit hit    = Classify(obj, px - obj.ox, v);
				const int            height = obj.base_height + hit.dz_px * (shaded_height_units_per_lift / 4);
				const int            i      = px - x0;
				row.height[i]               = static_cast<uint16_t>(std::min(height, 0xffff));
				row.facing[i]               = hit.facing;
				row.ids[i]                  = obj.id;
			}
		};
		if (!encoded) {
			run(scanx, scanlen, in, 0);
			in += scanlen;
			continue;
		}
		for (int b = 0; b < scanlen;) {
			unsigned char bcnt   = Read1(in);
			const int     repeat = bcnt & 1;
			bcnt                 = bcnt >> 1;
			if (repeat) {
				run(scanx + b, bcnt, nullptr, Read1(in));
			} else {
				run(scanx + b, bcnt, in, 0);
				in += bcnt;
			}
			b += bcnt;
		}
	}
}

namespace {
	// Visit the pixels of an RLE frame painted at (xoff, yoff), as
	// Image_buffer8::paint_rle reads it: visit(x, y, value) per pixel.
	template <typename Visit>
	void For_rle_pixels(const unsigned char* rle, int xoff, int yoff, Visit&& visit) {
		const uint8* in = rle;
		int          scanlen;
		while ((scanlen = little_endian::Read2(in)) != 0) {
			const int encoded = scanlen & 1;
			scanlen           = scanlen >> 1;
			const int scanx   = xoff + static_cast<sint16>(little_endian::Read2(in));
			const int scany   = yoff + static_cast<sint16>(little_endian::Read2(in));
			if (!encoded) {
				for (int i = 0; i < scanlen; i++) {
					visit(scanx + i, scany, static_cast<int>(in[i]));
				}
				in += scanlen;
				continue;
			}
			for (int b = 0; b < scanlen;) {
				unsigned char bcnt   = Read1(in);
				const int     repeat = bcnt & 1;
				bcnt                 = bcnt >> 1;
				if (repeat) {
					const int pixv = Read1(in);
					for (int i = 0; i < bcnt; i++) {
						visit(scanx + b + i, scany, pixv);
					}
				} else {
					for (int i = 0; i < bcnt; i++) {
						visit(scanx + b + i, scany, static_cast<int>(in[i]));
					}
					in += bcnt;
				}
				b += bcnt;
			}
		}
	}

	// 3-4 chamfer distance transform in place: inside cells (non-zero on
	// entry) get 3 x their distance in pixels to the nearest outside cell;
	// cells beyond the grid are outside.
	void Chamfer_distance(std::vector<int>& d, int w, int h) {
		auto at = [&](int x, int y) {
			return (x < 0 || y < 0 || x >= w || y >= h) ? 0 : d[static_cast<size_t>(y) * w + x];
		};
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				int& v = d[static_cast<size_t>(y) * w + x];
				if (v != 0) {
					v = std::min({v, at(x - 1, y) + 3, at(x, y - 1) + 3, at(x - 1, y - 1) + 4, at(x + 1, y - 1) + 4});
				}
			}
		}
		for (int y = h - 1; y >= 0; y--) {
			for (int x = w - 1; x >= 0; x--) {
				int& v = d[static_cast<size_t>(y) * w + x];
				if (v != 0) {
					v = std::min({v, at(x + 1, y) + 3, at(x, y + 1) + 3, at(x + 1, y + 1) + 4, at(x - 1, y + 1) + 4});
				}
			}
		}
	}
}    // namespace

void Shaded_cpu::build_silhouette(
		const unsigned char* rle, int xleft, int yabove, int w, int h, int skip_from, Shaded_volume kind, int xpx, int ypx,
		float axu, float axv, Shaded_silhouette& out) {
	out             = Shaded_silhouette{};
	out.xleft       = xleft;
	out.yabove      = yabove;
	out.w           = std::max(w, 0);
	out.h           = std::max(h, 0);
	const auto size = static_cast<size_t>(out.w) * out.h;
	out.z_units.assign(size, 0xffff);
	out.normal.assign(size, 0);
	if (size == 0) {
		return;
	}
	// The opaque pixels, with the same skip rule as record_spans.
	std::vector<uint8_t> mask(size, 0);
	int                  top = h, bottom = -1;
	For_rle_pixels(rle, xleft, yabove, [&](int x, int y, int val) {
		if (x < 0 || y < 0 || x >= w || y >= h || (val >= skip_from && val <= 0xfe)) {
			return;
		}
		mask[static_cast<size_t>(y) * w + x] = 1;
		top                                  = std::min(top, y);
		bottom                               = std::max(bottom, y);
	});
	if (bottom < 0) {
		return;
	}
	auto drawn = [&](int x, int y) {
		return x >= 0 && y >= 0 && x < w && y < h && mask[static_cast<size_t>(y) * w + x] != 0;
	};
	// Close the gaps in the art (leaves, hair, armour) with a 2 pixel
	// closing (dilate, then erode), so the bulge follows the outline and
	// not every hole in it.  The margin keeps the grid's edge (which the
	// transform counts as a source) away from the art.
	std::vector<uint8_t> closed(size, 0);
	{
		constexpr int    m  = 6;
		const int        cw = w + 2 * m;
		const int        ch = h + 2 * m;
		std::vector<int> grow(static_cast<size_t>(cw) * ch);
		for (int y = 0; y < ch; y++) {
			for (int x = 0; x < cw; x++) {
				grow[static_cast<size_t>(y) * cw + x] = drawn(x - m, y - m) ? 0 : 1 << 28;
			}
		}
		Chamfer_distance(grow, cw, ch);    // 3 x each cell's distance to the art.
		for (int& v : grow) {
			v = v <= 6 ? 1 << 28 : 0;    // Dilated: within 2 px of the art.
		}
		Chamfer_distance(grow, cw, ch);    // 3 x distance out of the dilated set.
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				closed[static_cast<size_t>(y) * w + x] = drawn(x, y) || grow[static_cast<size_t>(y + m) * cw + x + m] > 6 ? 1 : 0;
			}
		}
	}
	auto opaque = [&](int x, int y) {
		return x >= 0 && y >= 0 && x < w && y < h && closed[static_cast<size_t>(y) * w + x] != 0;
	};
	// A tree's crown is the top 60 % of its rows; the rest is its trunk.
	const bool tree  = kind == Shaded_volume::tree;
	const int  split = tree ? top + (6 * (bottom - top + 1) + 9) / 10 : top;
	// Grids pad rows above and below the art: a column whose art reaches
	// the bottom row goes on down (feet and trunks stand on the ground, so
	// they get no bottom edge), and a trunk goes on up into its crown.
	constexpr int        pad   = 32;
	const int            gh    = h + 2 * pad;
	const auto           gsize = static_cast<size_t>(w) * gh;
	std::vector<uint8_t> grounded(static_cast<size_t>(w), 0);
	for (int x = 0; x < w; x++) {
		grounded[static_cast<size_t>(x)] = opaque(x, bottom) ? 1 : 0;
	}

	// One part (body or crown): its distance grid as depths towards the
	// viewer, w = Rw * sqrt(1 - (1 - min(d / R, 1))^2).
	struct Part {
		std::vector<float> depth;
		float              r = 2.0f;    // Pixels: the part's largest inner radius, clamped.
	};

	auto make_part = [&](auto&& inside, float min_rw, int dmax_from) {
		Part             part;
		std::vector<int> d(gsize, 0);
		for (int gy = 0; gy < gh; gy++) {
			for (int x = 0; x < w; x++) {
				d[static_cast<size_t>(gy) * w + x] = inside(x, gy - pad) ? 1 << 28 : 0;
			}
		}
		Chamfer_distance(d, w, gh);
		int dmax = 0;
		for (int y = std::max(dmax_from, 0); y < h; y++) {
			for (int x = 0; x < w; x++) {
				if (inside(x, y) && opaque(x, y)) {
					dmax = std::max(dmax, d[static_cast<size_t>(y + pad) * w + x]);
				}
			}
		}
		part.r         = std::clamp(static_cast<float>(dmax) / 3.0f, 2.0f, 32.0f);
		const float rw = std::max(part.r, min_rw);
		part.depth.assign(gsize, 0.0f);
		for (size_t i = 0; i < gsize; i++) {
			if (d[i] != 0) {
				const float t = 1.0f - std::min(static_cast<float>(d[i]) / 3.0f / part.r, 1.0f);
				part.depth[i] = rw * std::sqrt(std::max(1.0f - t * t, 0.0f));
			}
		}
		return part;
	};
	const float box_rw = 0.5f * static_cast<float>(std::min(xpx, ypx));
	// The body: everything but a tree's crown.
	const Part body = make_part(
			[&](int x, int y) {
				if (y > bottom) {
					return grounded[static_cast<size_t>(x)] != 0;
				}
				if (tree && y < split) {
					return opaque(x, split);    // The trunk goes on up.
				}
				return opaque(x, y);
			},
			tree ? 0.0f : box_rw, tree ? bottom - (bottom - top + 1) / 5 : top);
	Part crown;
	if (tree) {
		crown = make_part(
				[&](int x, int y) {
					return y < split && opaque(x, y);
				},
				box_rw, top);
		out.extent.trunk_radius = body.r;
	}
	// Screen right and down, and the view direction, in world axes.
	const float inv6    = 1.0f / std::sqrt(6.0f);
	const float inv3    = 1.0f / std::sqrt(3.0f);
	const float rv[3]   = {2.0f * inv6, -inv6, -inv6};
	const float dv3[3]  = {-inv6, 2.0f * inv6, -inv6};
	const float view[3] = {inv3, inv3, inv3};
	const float root2   = std::sqrt(2.0f);
	for (int y = top; y <= bottom; y++) {
		for (int x = 0; x < w; x++) {
			if (!drawn(x, y)) {
				continue;
			}
			const bool  in_crown = tree && y < split;
			const Part& part     = in_crown ? crown : body;
			auto        depth    = [&](int px, int py) {
                const int gy = py + pad;
                return px < 0 || px >= w || gy < 0 || gy >= gh ? 0.0f : part.depth[static_cast<size_t>(gy) * w + px];
			};
			const float wd = depth(x, y);
			// Height from the depth: the point wd towards the viewer (along
			// (1, 1, 0)) that projects to this pixel.
			const float du = static_cast<float>(x - xleft) - axu;
			const float dv = static_cast<float>(y - yabove) - axv;
			const float z  = std::max((root2 * wd - (du + dv)) * 0.5f, 0.0f);
			const auto  i  = static_cast<size_t>(y) * w + x;
			out.z_units[i] = static_cast<uint16_t>(std::min(std::lround(z * 4.0f), 0xfffeL));
			(in_crown ? out.extent.crown : out.extent.body).add(du + z, dv + z, z);
			// Normal from the depth's slope across the screen: in the middle
			// it faces the viewer, at the silhouette's edge it turns sideways.
			const float sx = -(depth(x + 1, y) - depth(x - 1, y)) * 0.5f;
			const float sy = -(depth(x, y + 1) - depth(x, y - 1)) * 0.5f;
			const float f  = 1.0f / std::sqrt(1.0f + sx * sx + sy * sy);
			const float gx = sx * f;
			const float gy = sy * f;
			const float vz = std::sqrt(std::max(1.0f - gx * gx - gy * gy, 0.0f));
			float       n[3];
			for (int k = 0; k < 3; k++) {
				n[k] = view[k] * vz + rv[k] * gx + dv3[k] * gy;
			}
			// People, pillars and trunks stand upright: their sides face out
			// more than up.
			if (!in_crown && kind != Shaded_volume::round) {
				n[2] *= 0.5f;
			}
			float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			n[2]      = std::max(n[2] / len, -0.2f);
			n[0] /= len;
			n[1] /= len;
			len           = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			out.normal[i] = Shaded_encode_normal(n[0] / len, n[1] / len, n[2] / len);
		}
	}
}

void Shaded_cpu::record_rounded(
		Shaded_scene_buffers& buf, const Shaded_rect& clip, const Shaded_object_context& obj, const Shaded_silhouette& sil,
		const unsigned char* rle, int xoff, int yoff, int skip_from, long& written) {
	const int right  = clip.x + clip.w;
	const int bottom = clip.y + clip.h;
	const int mx0    = sil.xleft - xoff;    // Mask x of screen x 0.
	const int my0    = sil.yabove - yoff;
	For_rle_pixels(rle, xoff, yoff, [&](int x, int y, int val) {
		if (x < clip.x || x >= right || y < clip.y || y >= bottom || (val >= skip_from && val <= 0xfe)) {
			return;
		}
		const int mx = x + mx0;
		const int my = y + my0;
		if (mx < 0 || my < 0 || mx >= sil.w || my >= sil.h) {
			return;
		}
		const auto     m  = static_cast<size_t>(my) * sil.w + mx;
		const uint16_t zu = sil.z_units[m];
		if (zu == 0xffff) {
			return;
		}
		const int idx       = buf.index(x, y);
		buf.height_map[idx] = static_cast<uint16_t>(std::min(obj.base_height + zu, 0xffff));
		buf.facing_map[idx] = shaded_face_rounded;
		buf.normal_map[idx] = sil.normal[m];
		buf.object_ids[idx] = obj.id;
		written++;
	});
}

void Shaded_cpu::merge_roof_seams(Shaded_scene_buffers& buf, const Shaded_rect& r, long& merged) {
	std::vector<std::pair<int, uint16_t>> seams;
	find_roof_seams(buf, r, r.y, r.y + r.h, seams);
	write_roof_seams(buf, seams);
	merged += static_cast<long>(seams.size());
}

void Shaded_cpu::write_roof_seams(Shaded_scene_buffers& buf, const std::vector<std::pair<int, uint16_t>>& seams) {
	for (const auto& [idx, top] : seams) {
		buf.facing_map[idx] = shaded_face_top | shaded_face_merged;
		buf.height_map[idx] = top;
	}
}

void Shaded_cpu::find_roof_seams(
		const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, std::vector<std::pair<int, uint16_t>>& seams) {
	const Shaded_rect area  = buf.bounds();
	const int         count = static_cast<int>(std::min(buf.objects.size(), buf.object_flags.size()));
	auto              roof  = [&](int id) {
        return id != shaded_id_none && id != shaded_id_overflow && id <= count
               && (buf.object_flags[id - 1] & shaded_object_roof) != 0;
	};
	auto inside = [&](int x, int y) {
		return x >= area.x && y >= area.y && x < area.x + area.w && y < area.y + area.h;
	};
	for (int y = y0; y < y1; y++) {
		for (int x = r.x; x < r.x + r.w; x++) {
			const int     idx  = buf.index(x, y);
			const uint8_t face = buf.facing_map[idx] & shaded_face_mask;
			const int     id   = buf.object_ids[idx];
			if ((face != shaded_face_south && face != shaded_face_east) || !roof(id)) {
				continue;
			}
			// A south face runs down the screen (+y) from the slab's top
			// edge, an east face across it (+x).
			const int sx   = face == shaded_face_east ? 1 : 0;
			const int sy   = 1 - sx;
			auto      same = [&](int k) {
                const int px = x + sx * k;
                const int py = y + sy * k;
                if (!inside(px, py)) {
                    return false;
                }
                const int i = buf.index(px, py);
                return (buf.facing_map[i] & shaded_face_mask) == face && buf.object_ids[i] == id;
			};
			int before = 0, after = 0;
			while (before < 5 && same(-(before + 1))) {
				before++;
			}
			while (after < 5 && same(after + 1)) {
				after++;
			}
			if (before + after + 1 > 4) {
				continue;    // A real wall of the slab, not a seam.
			}
			const int px = x + sx * (after + 1);
			const int py = y + sy * (after + 1);
			if (!inside(px, py)) {
				continue;
			}
			const int                   next  = buf.index(px, py);
			const int                   other = buf.object_ids[next];
			const Shaded_object_record& o     = buf.objects[id - 1];
			const int                   top   = std::min((o.tz + o.ztiles) * shaded_height_units_per_lift, 0xffff);
			if ((buf.facing_map[next] & shaded_face_mask) == shaded_face_top && other != id && roof(other)
				&& std::abs(buf.height_map[next] - top) <= 4) {
				seams.emplace_back(idx, static_cast<uint16_t>(top));
			}
		}
	}
}

int Shaded_cpu::view_code(const Shaded_scene_buffers& buf, const Shaded_light_params& params, int index) {
	const uint8_t facing = buf.facing_map[index];
	switch (static_cast<Shaded_view>(params.view)) {
	case Shaded_view::height: {
		if ((facing & shaded_face_mask) == shaded_face_none) {
			return 0;
		}
		const float lifts = static_cast<float>(buf.height_map[index]) / params.height_units_per_lift;
		const int   code  = 1 + static_cast<int>(lifts / params.debug_height_range * (lut_size - 1));
		return std::min(code, lut_size - 1);
	}
	case Shaded_view::facing:
		return facing & (shaded_face_mask | shaded_face_clamped);
	case Shaded_view::object_id: {
		const unsigned id = buf.object_ids[index];
		if (id == shaded_id_none) {
			return 0;
		}
		return 1 + static_cast<int>((id * 2654435761u >> 16) % (lut_size - 1));
	}
	case Shaded_view::light:
		return 1 + buf.light_levels[index] * (lut_size - 2) / std::max(params.level_count - 1, 1);
	case Shaded_view::shadow:
		return 1 + buf.shadow_levels[index] * (lut_size - 2) / 255;
	case Shaded_view::normals: {
		// 4 levels per channel: code = 16 r + 4 g + b.
		const uint8_t face = facing & shaded_face_mask;
		if (face == shaded_face_none) {
			return 0;
		}
		const Shaded_normalf n = Shaded_pixel_normal(buf, index, face);
		auto                 q = [](float c) {
            return std::clamp(static_cast<int>((c * 0.5f + 0.5f) * 4.0f), 0, 3);
		};
		return std::max(16 * q(n.x) + 4 * q(n.y) + q(n.z), 1);
	}
	case Shaded_view::weather: {
		// 0 covered, 1..47 sky factor, 48..62 fog, 63 flashed.
		if (buf.flash_levels.size() > static_cast<size_t>(index) && buf.flash_levels[index] > 3) {
			return lut_size - 1;
		}
		if (buf.fog_codes.size() > static_cast<size_t>(index) && (buf.fog_codes[index] & 7) != 0) {
			return 48 + std::min((buf.fog_codes[index] & 7) * 2 - 1, 14);
		}
		if (buf.sky_levels.size() <= static_cast<size_t>(index) || buf.sky_levels[index] == 0) {
			return 0;
		}
		return 1 + (buf.sky_levels[index] - 1) * 46 / 254;
	}
	case Shaded_view::normal:
	case Shaded_view::unlit:
	case Shaded_view::count:
		break;
	}
	return 0;
}

bool Shaded_cpu::light_screen_span(
		const Shaded_light_params& params, const Shaded_light_record& light, float& x0, float& y0, float& x1, float& y1) {
	const float r = light.radius * params.radius_scale;
	if (r <= 0.0f || (light.flags & (shaded_light_off | shaded_light_directional))) {
		return false;
	}
	const auto tiles = static_cast<float>(c_num_tiles);
	auto       wrap  = [tiles](float d) {
        d = std::fmod(d, tiles);
        if (d > tiles * 0.5f) {
            d -= tiles;
        } else if (d < -tiles * 0.5f) {
            d += tiles;
        }
        return d;
	};
	// Heights the light can reach: within R in 3D, or the area band.
	float zlo, zhi;
	if (light.flags & shaded_light_area) {
		zlo = light.z - 1.0f;
		zhi = light.z + params.area_height;
	} else {
		zlo = light.z - r / params.tiles_per_lift;
		zhi = light.z + r / params.tiles_per_lift;
	}
	zlo = std::max(zlo, 0.0f);
	zhi = std::max(zhi, zlo);
	// Pixel range covered by world x (or y) in [lo, hi] tiles from the
	// scroll tile, at heights zlo..zhi lifts: px = 8 * w - scroll_px - 0.5 - 4 * z.
	auto cover = [&](float lo, float hi, int scroll_px, float& p0, float& p1) {
		p0 = lo * params.pixels_per_tile - static_cast<float>(scroll_px) - 0.5f - zhi * params.pixels_per_lift;
		p1 = hi * params.pixels_per_tile - static_cast<float>(scroll_px) - 0.5f - zlo * params.pixels_per_lift;
	};
	const float dx = wrap(light.x - static_cast<float>(params.scroll_tx));
	const float dy = wrap(light.y - static_cast<float>(params.scroll_ty));
	cover(dx - r, dx + r, params.scroll_px, x0, x1);
	cover(dy - r, dy + r, params.scroll_py, y0, y1);
	return true;
}

Shaded_rect Shaded_cpu::light_screen_rect(const Shaded_light_params& params, const Shaded_light_record& light, int w, int h) {
	float x0, y0, x1, y1;
	if (!light_screen_span(params, light, x0, y0, x1, y1)) {
		return Shaded_rect{};
	}
	// Whole pixels, clamped first so far lights cannot overflow an int.
	const auto lo_x = static_cast<int>(std::floor(std::clamp(x0, -1.0f, static_cast<float>(w))));
	const auto lo_y = static_cast<int>(std::floor(std::clamp(y0, -1.0f, static_cast<float>(h))));
	const auto hi_x = static_cast<int>(std::floor(std::clamp(x1, -1.0f, static_cast<float>(w))));
	const auto hi_y = static_cast<int>(std::floor(std::clamp(y1, -1.0f, static_cast<float>(h))));
	return Intersect(Shaded_rect{lo_x, lo_y, hi_x - lo_x + 1, hi_y - lo_y + 1}, Shaded_rect{0, 0, w, h});
}

void Shaded_cpu::build_bins(
		const Shaded_light_params& params, const std::vector<Shaded_light_record>& lights, std::vector<uint32_t>& offsets,
		std::vector<uint16_t>& list) {
	const int cells = std::max(params.bins_x, 0) * std::max(params.bins_y, 0);
	offsets.assign(static_cast<size_t>(cells) + 1, 0);
	list.clear();
	if (cells <= 0) {
		return;
	}

	// Bins each light covers: x0, y0, x1, y1 inclusive (x1 < x0: none).
	struct Span {
		int x0, y0, x1, y1;
	};

	std::vector<Span> spans(lights.size(), Span{0, 0, -1, -1});
	const auto        size  = static_cast<float>(params.bin_size);
	auto              cover = [size](float p0, float p1, int count, int& c0, int& c1) {
        c0 = std::max(static_cast<int>(std::floor(p0 / size)), 0);
        c1 = std::min(static_cast<int>(std::floor(p1 / size)), count - 1);
	};
	for (size_t i = 0; i < lights.size(); i++) {
		float px0, py0, px1, py1;
		if (!light_screen_span(params, lights[i], px0, py0, px1, py1)) {
			continue;
		}
		Span& span = spans[i];
		cover(px0, px1, params.bins_x, span.x0, span.x1);
		cover(py0, py1, params.bins_y, span.y0, span.y1);
		for (int y = span.y0; y <= span.y1; y++) {
			for (int x = span.x0; x <= span.x1; x++) {
				offsets[static_cast<size_t>(y * params.bins_x + x) + 1]++;
			}
		}
	}
	for (int c = 0; c < cells; c++) {
		offsets[static_cast<size_t>(c) + 1] += offsets[static_cast<size_t>(c)];
	}
	list.resize(offsets[static_cast<size_t>(cells)]);
	std::vector<uint32_t> fill(offsets.begin(), offsets.end() - 1);
	for (size_t i = 0; i < lights.size(); i++) {
		const Span& span = spans[i];
		for (int y = span.y0; y <= span.y1; y++) {
			for (int x = span.x0; x <= span.x1; x++) {
				list[fill[static_cast<size_t>(y * params.bins_x + x)]++] = static_cast<uint16_t>(i);
			}
		}
	}
}

namespace {
	int Floor_div(int a, int b) {
		const int q = a / b;
		return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
	}

	// Buffer index of the receiver pixel of screen map cell (cx, cy).
	inline int Cell_pixel(const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, int cx, int cy) {
		const int half = set.resolution / 2;
		const int x    = std::clamp(cx * set.resolution + half, 0, std::max(set.area_w - 1, 0));
		const int y    = std::clamp(cy * set.resolution + half, 0, std::max(set.area_h - 1, 0));
		return buf.index(x, y);
	}

	// A trace from a receiver to a light crosses the frame on the straight
	// line between their pixels (the projection is linear), so a change of
	// the record over [lo, hi) shades only receivers on its far side from
	// the light's pixel: on one axis, [lo, rhi) when the light is before
	// it, [rlo, hi) when after, all of [rlo, rhi) (the light's rectangle)
	// when it straddles the light.  Grows [o0, o1) to that, plus margin.
	void Far_side(float light, int lo, int hi, int rlo, int rhi, int margin, int& o0, int& o1) {
		const int a = light < static_cast<float>(lo) ? lo : rlo;
		const int b = light >= static_cast<float>(hi) ? hi : rhi;
		o0          = std::min(o0, std::max(a, rlo) - margin);
		o1          = std::max(o1, std::min(b, rhi) + margin);
	}

	// Whether cell (cx, cy) of map is traced this paint.
	inline bool Traced_here(const Shaded_shadow_set& set, const Shaded_shadow_map& map, int cx, int cy) {
		return map.build == 1
			   || (map.build == 2 && set.trace_mask[map.offset + static_cast<size_t>(cy - map.y) * map.w + (cx - map.x)] != 0);
	}

	// A point light's pixel in the frame (unclipped).
	void Light_pixel(const Shaded_light_params& params, const Shaded_light_record& l, float& x, float& y) {
		x = Shaded_project(
				static_cast<float>(params.scroll_tx) + Shaded_wrap_delta(l.x - static_cast<float>(params.scroll_tx)), l.z,
				params.scroll_tx, params.scroll_px, params.pixels_per_tile, params.pixels_per_lift);
		y = Shaded_project(
				static_cast<float>(params.scroll_ty) + Shaded_wrap_delta(l.y - static_cast<float>(params.scroll_ty)), l.z,
				params.scroll_ty, params.scroll_py, params.pixels_per_tile, params.pixels_per_lift);
	}

	// The upsampling taps of a pixel for the screen maps, as
	// Shaded_cpu::shadow_screen_at weighs them, worked out once for all the
	// lights' maps that hold all four cells.
	struct Screen_taps {
		int   i0 = 0, j0 = 0;
		float w[4] = {0.0f, 0.0f, 0.0f, 0.0f};    // (0, 0), (1, 0), (0, 1), (1, 1).
	};

	Screen_taps Screen_taps_at(const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, int x, int y, int height) {
		const int   res = set.resolution;
		const int   nx  = x - res / 2;
		const int   ny  = y - res / 2;
		Screen_taps t;
		t.i0           = Floor_div(nx, res);
		t.j0           = Floor_div(ny, res);
		const float fx = static_cast<float>(nx - t.i0 * res) / static_cast<float>(res);
		const float fy = static_cast<float>(ny - t.j0 * res) / static_cast<float>(res);
		for (int dj = 0; dj < 2; dj++) {
			for (int di = 0; di < 2; di++) {
				float w = (di ? fx : 1.0f - fx) * (dj ? fy : 1.0f - fy);
				if (w > 0.0f
					&& std::abs(buf.height_map[Cell_pixel(buf, set, t.i0 + di, t.j0 + dj)] - height)
							   > shaded_height_units_per_lift) {
					w *= 0.05f;
				}
				t.w[dj * 2 + di] = w;
			}
		}
		return t;
	}

	// Shaded_cpu::shadow_screen_at for a map that holds all four taps.
	inline bool Taps_inside(const Screen_taps& t, const Shaded_shadow_map& map) {
		return t.i0 >= map.x && t.j0 >= map.y && t.i0 + 1 < map.x + map.w && t.j0 + 1 < map.y + map.h;
	}

	inline float Taps_sample(const Screen_taps& t, const Shaded_shadow_set& set, const Shaded_shadow_map& map) {
		const uint8_t* data = set.map_data.data() + map.offset + static_cast<size_t>(t.j0 - map.y) * map.w + (t.i0 - map.x);
		float          wsum = 0.0f;
		float          vsum = 0.0f;
		for (int dj = 0; dj < 2; dj++) {
			for (int di = 0; di < 2; di++) {
				const float w = t.w[dj * 2 + di];
				if (w <= 0.0f) {
					continue;
				}
				wsum += w;
				vsum += w * static_cast<float>(data[static_cast<size_t>(dj) * map.w + di]);
			}
		}
		return wsum > 0.0f ? vsum / (wsum * 255.0f) : 1.0f;
	}

	// World position of a recorded pixel as Shaded_cpu::light_rows has it
	// (unwrapped, from the scroll tile).
	inline Shaded_point Pixel_world(const Shaded_scene_buffers& buf, const Shaded_light_params& params, int x, int y) {
		const float wz = static_cast<float>(buf.height_map[buf.index(x, y)]) / params.height_units_per_lift;
		return Shaded_point{
				Shaded_unproject(x, wz, params.scroll_tx, params.scroll_px, params.pixels_per_tile, params.pixels_per_lift),
				Shaded_unproject(y, wz, params.scroll_ty, params.scroll_py, params.pixels_per_tile, params.pixels_per_lift), wz};
	}

	// Whether record id is a roof (a slab: see shaded_object_roof).
	inline bool Is_roof_pixel(const Shaded_scene_buffers& buf, int id) {
		return id != shaded_id_none && id != shaded_id_overflow && static_cast<size_t>(id) <= buf.object_flags.size()
			   && (buf.object_flags[static_cast<size_t>(id) - 1] & shaded_object_roof) != 0;
	}

	// Unshadowed light of l at p on a face with normal n (no self-light),
	// as Shaded_cpu::light_rows adds it.
	float Unshadowed(
			const Shaded_light_params& params, const Shaded_light_record& l, const Shaded_point& p, const Shaded_normalf& n) {
		const float radius = l.radius * params.radius_scale;
		const float r2     = radius * radius;
		const float dx     = Shaded_wrap_delta(l.x - p.x);
		const float dy     = Shaded_wrap_delta(l.y - p.y);
		const float h2     = dx * dx + dy * dy;
		if ((l.flags & (shaded_light_off | shaded_light_directional)) || h2 >= r2) {
			return 0.0f;
		}
		if (l.flags & shaded_light_area) {
			return p.z >= l.z - 1.0f && p.z <= l.z + params.area_height ? l.intensity * Shaded_light_falloff(l, h2 / r2) : 0.0f;
		}
		const float dz = (l.z - p.z) * params.tiles_per_lift;
		const float d2 = h2 + dz * dz;
		if (d2 >= r2) {
			return 0.0f;
		}
		const float dot   = n.x * dx + n.y * dy + n.z * dz;
		const float ndotl = d2 > 1e-6f ? dot / std::sqrt(d2) : 1.0f;
		if (ndotl <= 0.0f) {
			return 0.0f;
		}
		return l.intensity * Shaded_light_falloff(l, d2 / r2) * (params.facing_min + (1.0f - params.facing_min) * ndotl);
	}

	/*
	 *  Screen-space transmittance from receiver p (record id own) to target:
	 *  samples along the way are projected into the frame, and the box of
	 *  the object drawn there (not the receiver's or the light's own) is
	 *  tested with a cone as wide as the light seen from p.
	 */
	float Screen_transmittance(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_shadow_set& set, const Shaded_point& p,
			const Shaded_point& target, int own, int light_id) {
		const float dx   = target.x - p.x;
		const float dy   = target.y - p.y;
		const float dz   = target.z - p.z;    // Lifts.
		const float dt   = dz * params.tiles_per_lift;
		const float dist = std::sqrt(dx * dx + dy * dy + dt * dt);
		const float bias = params.shadow_bias;
		if (dist <= bias) {
			return 1.0f;
		}
		// Samples: one per 2 screen pixels, within [4, shadow_steps].
		const float sx    = dx * params.pixels_per_tile - dz * params.pixels_per_lift;
		const float sy    = dy * params.pixels_per_tile - dz * params.pixels_per_lift;
		const int   steps = std::clamp(static_cast<int>(std::sqrt(sx * sx + sy * sy) * 0.5f), 4, std::max(params.shadow_steps, 4));
		const float size  = 0.5f * params.shadow_softness;    // Light size, tiles.
		const bool  hard  = params.shadow_softness <= 0.0f;
		const int   count = static_cast<int>(buf.objects.size());
		float       ts    = 1.0f;
		for (int k = 0; k < steps; k++) {
			const float s  = bias + (dist - bias) * (static_cast<float>(k) + 0.5f) / static_cast<float>(steps);
			const float t  = s / dist;
			const float qx = p.x + dx * t;
			const float qy = p.y + dy * t;
			const float qz = p.z + dz * t;
			const float fx
					= Shaded_project(qx, qz, params.scroll_tx, params.scroll_px, params.pixels_per_tile, params.pixels_per_lift);
			const float fy
					= Shaded_project(qy, qz, params.scroll_ty, params.scroll_py, params.pixels_per_tile, params.pixels_per_lift);
			const int px = static_cast<int>(std::floor(fx + 0.5f));
			const int py = static_cast<int>(std::floor(fy + 0.5f));
			if (px < 0 || py < 0 || px >= set.area_w || py >= set.area_h) {
				break;    // Off screen: the grid covers the rest.
			}
			const int id = buf.object_ids[buf.index(px, py)];
			if (id == shaded_id_none || id == shaded_id_overflow || id == own || id == light_id || id > count) {
				continue;
			}
			const uint8_t opacity = buf.object_opacity[id - 1];
			if (opacity == 0) {
				continue;
			}
			// A rounded object's fitted volume, relative to its centre.
			const Shaded_object_volume& rv = buf.object_volumes[id - 1];
			if (params.rounded && rv.kind != 0) {
				const float rq[3]
						= {Shaded_wrap_delta(qx - rv.centre[0]), Shaded_wrap_delta(qy - rv.centre[1]),
						   (qz - rv.centre[2]) * params.tiles_per_lift};
				const float v = Shaded_cone_visibility(Shaded_rounded_sd(rq, rv, params.tiles_per_lift), size * s / dist, hard);
				ts            = std::min(ts, 1.0f - static_cast<float>(opacity) / 255.0f * (1.0f - v));
				if (ts <= 0.0f) {
					break;
				}
				continue;
			}
			// The object's box, relative to its SE bottom corner, in tiles.
			const Shaded_object_record& o = buf.objects[id - 1];
			const float                 q[3]
					= {Shaded_wrap_delta(qx - static_cast<float>(o.tx + 1)), Shaded_wrap_delta(qy - static_cast<float>(o.ty + 1)),
					   (qz - static_cast<float>(o.tz)) * params.tiles_per_lift};
			const float               lo[3] = {-static_cast<float>(o.xtiles), -static_cast<float>(o.ytiles), 0.0f};
			const float               hi[3] = {0.0f, 0.0f, static_cast<float>(o.ztiles) * params.tiles_per_lift};
			const Shaded_box_distance bd    = Shaded_box_sd(q, lo, hi);
			const float               sd    = bd.outside2 > 0.0f ? std::sqrt(bd.outside2) : bd.inside;
			const float               v     = Shaded_cone_visibility(sd, size * s / dist, hard);
			ts                              = std::min(ts, 1.0f - static_cast<float>(opacity) / 255.0f * (1.0f - v));
			if (ts <= 0.0f) {
				break;
			}
		}
		return ts;
	}

	// What a height walk leaves standing: a surface this many lifts above
	// the ray does not block it (grass, reeds, rubble).
	constexpr float shaded_cheap_clutter = 2.0f;
	// Most samples of a height walk, and the screen pixels between them.
	constexpr int   shaded_cheap_samples = 16;
	constexpr float shaded_cheap_step    = 3.0f;

	/*
	 *  The cheap tier of the screen-space trace, for the lights past the
	 *  strongest few at a cell: a walk over the recorded heights, at most
	 *  shaded_cheap_samples samples from p to target.  A sample is blocked
	 *  where the surface over it (not the receiver's or the light's own) is
	 *  more than shaded_cheap_clutter lifts above the ray, by that object's
	 *  opacity; the light let through falls with the share of samples held
	 *  up (none at half of them), which keeps a thin post from cutting the
	 *  light off.  A receiver at or above the light is not shadowed.  The
	 *  rules (sample count, step, clutter margin, receivers above the lamp)
	 *  are after the lamp walk of XCAST3D's Quest of the Companions; this is
	 *  written for our record and has none of its code.  It reads the frame
	 *  along the same line from the receiver to the light as
	 *  Screen_transmittance does, so the same changes of the record make it
	 *  stale.  Boxes only, no penumbra: the maps' blur softens the edges.
	 */
	float Cheap_transmittance(
			const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_shadow_set& set, const Shaded_point& p,
			const Shaded_point& target, int own, int light_id) {
		if (p.z >= target.z) {
			return 1.0f;
		}
		const float dx   = target.x - p.x;
		const float dy   = target.y - p.y;
		const float dz   = target.z - p.z;    // Lifts.
		const float dt   = dz * params.tiles_per_lift;
		const float dist = std::sqrt(dx * dx + dy * dy + dt * dt);
		const float bias = params.shadow_bias;
		const float stop = 3.0f * bias;    // Short of the light, as of the receiver.
		if (dist <= bias + stop) {
			return 1.0f;
		}
		const float sx    = dx * params.pixels_per_tile - dz * params.pixels_per_lift;
		const float sy    = dy * params.pixels_per_tile - dz * params.pixels_per_lift;
		const int   steps = std::clamp(static_cast<int>(std::sqrt(sx * sx + sy * sy) / shaded_cheap_step), 2, shaded_cheap_samples);
		const int   count = static_cast<int>(buf.objects.size());
		float       blocked = 0.0f;    // Samples held up, by opacity.
		for (int k = 0; k < steps; k++) {
			const float t  = (bias + (dist - bias - stop) * (static_cast<float>(k) + 0.5f) / static_cast<float>(steps)) / dist;
			const float qx = p.x + dx * t;
			const float qy = p.y + dy * t;
			const float qz = p.z + dz * t;
			// The height of the surface above (qx, qy): the pixel that q is
			// seen at shows the nearest surface, which may stand in front of
			// the ray, so look again where the surface it found would be
			// seen, until the two agree (3 looks at most).
			float h    = qz;
			int   id   = shaded_id_none;
			bool  seen = true;
			for (int look = 0; look < 3 && seen; look++) {
				const int px = static_cast<int>(std::floor(
						Shaded_project(qx, h, params.scroll_tx, params.scroll_px, params.pixels_per_tile, params.pixels_per_lift)
						+ 0.5f));
				const int py = static_cast<int>(std::floor(
						Shaded_project(qy, h, params.scroll_ty, params.scroll_py, params.pixels_per_tile, params.pixels_per_lift)
						+ 0.5f));
				if (px < 0 || py < 0 || px >= set.area_w || py >= set.area_h) {
					seen = false;    // Off screen: the grid covers the rest.
					break;
				}
				const int at = buf.index(px, py);
				id           = buf.object_ids[at];
				if ((buf.facing_map[at] & shaded_face_mask) == shaded_face_none) {
					id = shaded_id_none;
					break;
				}
				const float next = static_cast<float>(buf.height_map[at]) / params.height_units_per_lift;
				const bool  same = std::abs(next - h) <= 0.5f;
				h                = next;
				if (same) {
					break;
				}
			}
			if (!seen) {
				break;
			}
			if (id == shaded_id_none || id == shaded_id_overflow || id == own || id == light_id || id > count) {
				continue;
			}
			const uint8_t opacity = buf.object_opacity[id - 1];
			if (opacity == 0 || h <= qz + shaded_cheap_clutter) {
				continue;
			}
			blocked += static_cast<float>(opacity) / 255.0f;
		}
		return std::max(1.0f - 2.0f * blocked / static_cast<float>(steps), 0.0f);
	}
}    // namespace

bool Shaded_cpu::mount_on_open_side(const Shaded_grid_volume& vol, Shaded_light_record& light) {
	const int tx = static_cast<int>(std::floor(light.x));
	const int ty = static_cast<int>(std::floor(light.y));
	const int tz = std::max(static_cast<int>(std::floor(light.z)), 0);
	// Opacity of the cell dx, dy away; outside the grid it counts as open.
	auto opacity = [&](int dx, int dy) {
		int lx, ly;
		return vol.local(tx + dx, ty + dy, lx, ly) && vol.inside(lx, ly, tz) ? static_cast<int>(vol.opacity(lx, ly, tz)) : 0;
	};
	if (opacity(0, 0) < 255) {
		return false;    // In the open: nothing to do.
	}
	const int east = opacity(1, 0), south = opacity(0, 1), north = opacity(0, -1), west = opacity(-1, 0);
	// A wall running north-south has the room on its east side, one running
	// east-west on its south side (the lights of the other two sides sit in the
	// room's own tile).  A corner or a stub: whichever of the two is open.
	bool go_east = false, go_south = false;
	if (east < 255 && north == 255 && south == 255) {
		go_east = true;
	} else if (south < 255 && east == 255 && west == 255) {
		go_south = true;
	} else if (east < 255 && south == 255) {
		go_east = true;
	} else if (south < 255 && east == 255) {
		go_south = true;
	}
	// Just out of the wall, a quarter tile into the open cell.
	const auto tiles = static_cast<float>(c_num_tiles);
	if (go_east) {
		light.x = std::fmod(light.x + 0.75f + tiles, tiles);
	} else if (go_south) {
		light.y = std::fmod(light.y + 0.75f + tiles, tiles);
	}
	if (go_east || go_south) {
		light.flags |= shaded_light_mounted;
	}
	return go_east || go_south;
}

float Shaded_cpu::grid_transmittance(
		const Shaded_grid_volume& vol, const Shaded_light_record& light, const Shaded_light_box& box, const Shaded_point& p,
		uint32_t options) {
	Shaded_point t = Shaded_shadow_target(light, p);
	if (box.valid) {
		const float lo[3] = {p.x + Shaded_wrap_delta(box.lo[0] - p.x), p.y + Shaded_wrap_delta(box.lo[1] - p.y), box.lo[2]};
		const float hi[3] = {lo[0] + (box.hi[0] - box.lo[0]), lo[1] + (box.hi[1] - box.lo[1]), box.hi[2]};
		t                 = Shaded_clip_to_box(p, t, lo, hi, 0.01f);
		if (t.x == p.x && t.y == p.y && t.z == p.z) {
			return 1.0f;    // In the light's own box.
		}
		// The end cell is skipped below, but it is in front of the light
		// now: a solid one (the wall behind a sconce) stops the light.
		int        x, y;
		const int  z = static_cast<int>(std::floor(t.z));
		const bool own_cell
				= std::floor(t.x) == std::floor(p.x) && std::floor(t.y) == std::floor(p.y) && std::floor(t.z) == std::floor(p.z);
		if (!own_cell && vol.local(static_cast<int>(std::floor(t.x)), static_cast<int>(std::floor(t.y)), x, y)
			&& vol.inside(x, y, z) && vol.opacity(x, y, z) == 255) {
			return 0.0f;
		}
	}
	// The end cells are skipped: a receiver's pixel centre can lie just
	// inside its own box.
	const Shaded_grid_ray ray{
			{p.x, p.y, p.z, 0.0f},
            {t.x, t.y, t.z, 0.0f}
    };
	return Shaded_grid_cpu::trace(vol, ray, options).transmittance;
}

void Shaded_cpu::grid_field_rows(
		const Shaded_grid_volume& vol, const Shaded_light_params& params, const Shaded_light_record& light,
		const Shaded_light_box& box, const Shaded_shadow_field& field, int y0, int y1, uint8_t* data) {
	ignore_unused_variable_warning(params);
	for (int y = y0; y < y1; y++) {
		const int ly = field.y + y;
		for (int z = 0; z < field.d; z++) {
			const int lz  = field.z + z;
			uint8_t*  out = data + field.offset + (static_cast<size_t>(z) * field.h + y) * field.w;
			for (int x = 0; x < field.w; x++) {
				const int lx = field.x + x;
				if (vol.opacity(lx, ly, lz) == 255) {
					out[x] = shaded_field_solid;
					continue;
				}
				const Shaded_point c{
						static_cast<float>(vol.origin_tx + lx) + 0.5f, static_cast<float>(vol.origin_ty + ly) + 0.5f,
						static_cast<float>(lz) + 0.5f};
				const float tr = grid_transmittance(vol, light, box, c);
				out[x]         = static_cast<uint8_t>(std::lround(std::clamp(tr, 0.0f, 1.0f) * shaded_field_scale));
			}
		}
	}
}

void Shaded_cpu::screen_shadow_rows(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
		const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_grid_volume* ray_grid, Shaded_shadow_set& set,
		const Shaded_rect& cells, int y0, int y1, long& traces, long& cheap) {
	if (params.bins_x <= 0 || params.bins_y <= 0) {
		return;
	}

	struct Candidate {
		float light;    // Unshadowed.
		float value;    // Transmittance so far.
		int   map;
		int   index;    // Into lights.
		bool  taken;
		bool  screen;    // Got the full screen-space trace.
	};

	Candidate cand[shaded_max_lights];
	const int top_k   = std::clamp(params.shadow_lights, 1, 16);
	const int cheap_k = std::clamp(params.shadow_cheap, 0, shaded_max_lights);
	for (int cy = y0; cy < y1; cy++) {
		for (int cx = cells.x; cx < cells.x + cells.w; cx++) {
			const int     idx  = Cell_pixel(buf, set, cx, cy);
			const uint8_t face = buf.facing_map[idx] & shaded_face_mask;
			if (face == shaded_face_none) {
				continue;    // Maps hold 1.
			}
			const int            row = (idx - buf.origin) / buf.stride;
			const int            col = idx - buf.origin - row * buf.stride;
			const Shaded_point   p   = Pixel_world(buf, params, col, row);
			const int            own = buf.object_ids[idx];
			const Shaded_normalf n   = Shaded_pixel_normal(buf, idx, face);
			const int            bin = std::clamp(row / params.bin_size, 0, params.bins_y - 1) * params.bins_x
							+ std::clamp(col / params.bin_size, 0, params.bins_x - 1);
			int   count = 0;
			float best  = 0.0f;
			for (uint32_t k = bin_offsets[bin]; k < bin_offsets[bin + 1]; k++) {
				const int                  li = bin_lights[k];
				const Shaded_rect&         lc = set.light_cells[li];
				const Shaded_light_record& l  = lights[li];
				if (cx < lc.x || cy < lc.y || cx >= lc.x + lc.w || cy >= lc.y + lc.h
					|| (own != shaded_id_none && l.object_id == own) || (l.flags & shaded_light_glow)) {
					continue;    // Self-light is never shadowed, nor a glow.
				}
				const float c = Unshadowed(params, l, p, n);
				if (c <= 0.0f) {
					continue;
				}
				// Lights without a map here are ranked but not traced.
				int m = set.light_map[li];
				if (m >= 0) {
					const Shaded_shadow_map& map = set.maps[m];
					m                            = cx < map.x || cy < map.y || cx >= map.x + map.w || cy >= map.y + map.h ? -1 : m;
				}
				cand[count++] = Candidate{c, 1.0f, m, li, false, false};
				best          = std::max(best, c);
			}
			// The strongest lights get the screen-space trace.
			for (int round = 0; set.screen && round < top_k + cheap_k; round++) {
				int pick = -1;
				for (int i = 0; i < count; i++) {
					if (!cand[i].taken && (pick < 0 || cand[i].light > cand[pick].light)) {
						pick = i;
					}
				}
				if (pick < 0 || cand[pick].light < best / 64.0f) {
					break;
				}
				cand[pick].taken = true;
				if (cand[pick].map < 0 || !Traced_here(set, set.maps[cand[pick].map], cx, cy)) {
					continue;
				}
				const Shaded_shadow_map&   map = set.maps[cand[pick].map];
				const Shaded_light_record& l   = lights[map.light];
				if (round < top_k) {
					cand[pick].value *= Screen_transmittance(buf, params, set, p, Shaded_shadow_target(l, p), own, l.object_id);
					cand[pick].screen = true;
					traces++;
				} else {
					cand[pick].value *= Cheap_transmittance(buf, params, set, p, Shaded_shadow_target(l, p), own, l.object_id);
					cheap++;
				}
			}
			for (int i = 0; i < count; i++) {
				if (cand[i].map < 0) {
					continue;
				}
				const Shaded_shadow_map& map = set.maps[cand[i].map];
				if (Traced_here(set, map, cx, cy)) {
					// Tg for every light.  Where the screen trace ran, low furniture is left to it (its
					// silhouette with a soft edge), not multiplied by the grid's hard tile box as well.
					if (ray_grid && cand[i].value > 0.0f) {
						const int li = cand[i].index;
						cand[i].value *= grid_transmittance(
								*ray_grid, lights[li], set.light_boxes[li], p, cand[i].screen ? shaded_ray_skip_low : 0);
					}
					set.map_data[map.offset + static_cast<size_t>(cy - map.y) * map.w + (cx - map.x)]
							= static_cast<uint8_t>(std::lround(std::clamp(cand[i].value, 0.0f, 1.0f) * 255.0f));
				}
			}
		}
	}
}

void Shaded_cpu::flash_shadow_rows(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_grid_volume* vol,
		const Shaded_light_record& flash, Shaded_shadow_set& set, const Shaded_rect& cells, int y0, int y1, long& traces) {
	if (set.maps.empty() || flash.z <= 0.0f) {
		return;
	}
	const Shaded_shadow_map& map = set.maps[0];
	for (int cy = y0; cy < y1; cy++) {
		uint8_t* out = set.map_data.data() + map.offset + static_cast<size_t>(cy - map.y) * map.w;
		for (int cx = cells.x; cx < cells.x + cells.w; cx++) {
			const int idx = Cell_pixel(buf, set, cx, cy);
			if ((buf.facing_map[idx] & shaded_face_mask) == shaded_face_none) {
				out[cx - map.x] = 255;
				continue;
			}
			const int          row = (idx - buf.origin) / buf.stride;
			const int          col = idx - buf.origin - row * buf.stride;
			const Shaded_point p   = Pixel_world(buf, params, col, row);
			float              t   = 1.0f;
			if (p.z < shaded_flash_top) {
				// Along the flash's direction up to the top of the grid.
				const float        s = (shaded_flash_top - p.z) / flash.z;
				const Shaded_point target{p.x + flash.x * s, p.y + flash.y * s, shaded_flash_top};
				t = Screen_transmittance(buf, params, set, p, target, buf.object_ids[idx], 0);
				traces++;
				if (vol && t > 0.0f) {
					t *= flash_grid_transmittance(*vol, p, target);
				}
			}
			out[cx - map.x] = static_cast<uint8_t>(std::lround(std::clamp(t, 0.0f, 1.0f) * 255.0f));
		}
	}
}

void Shaded_cpu::blur_shadow_rows(
		const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, const Shaded_shadow_map& map, int y0, int y1, uint8_t* out) {
	const uint8_t* in = set.map_data.data() + map.offset;
	out += map.offset;
	for (int j = y0; j < y1; j++) {
		for (int i = 0; i < map.w; i++) {
			const size_t at  = static_cast<size_t>(j) * map.w + i;
			const int    idx = Cell_pixel(buf, set, map.x + i, map.y + j);
			if ((buf.facing_map[idx] & shaded_face_mask) == shaded_face_none) {
				out[at] = in[at];
				continue;
			}
			// 1-2-1 weights, neighbours more than a lift away left out.
			const int h0   = buf.height_map[idx];
			int       wsum = 0;
			int       vsum = 0;
			for (int dj = -1; dj <= 1; dj++) {
				for (int di = -1; di <= 1; di++) {
					const int ni = i + di;
					const int nj = j + dj;
					if (ni < 0 || nj < 0 || ni >= map.w || nj >= map.h) {
						continue;
					}
					const int nidx = Cell_pixel(buf, set, map.x + ni, map.y + nj);
					if ((buf.facing_map[nidx] & shaded_face_mask) == shaded_face_none
						|| std::abs(buf.height_map[nidx] - h0) > shaded_height_units_per_lift) {
						continue;
					}
					const int w = (di ? 1 : 2) * (dj ? 1 : 2);
					wsum += w;
					vsum += w * in[static_cast<size_t>(nj) * map.w + ni];
				}
			}
			out[at] = static_cast<uint8_t>(wsum > 0 ? (vsum + wsum / 2) / wsum : in[at]);
		}
	}
}

float Shaded_cpu::shadow_screen_at(
		const Shaded_scene_buffers& buf, const Shaded_shadow_set& set, const Shaded_shadow_map& map, int x, int y, int height) {
	const int      res  = set.resolution;
	const int      nx   = x - res / 2;
	const int      ny   = y - res / 2;
	const int      i0   = Floor_div(nx, res);
	const int      j0   = Floor_div(ny, res);
	const float    fx   = static_cast<float>(nx - i0 * res) / static_cast<float>(res);
	const float    fy   = static_cast<float>(ny - j0 * res) / static_cast<float>(res);
	const uint8_t* data = set.map_data.data() + map.offset;
	float          wsum = 0.0f;
	float          vsum = 0.0f;
	for (int dj = 0; dj < 2; dj++) {
		for (int di = 0; di < 2; di++) {
			float w = (di ? fx : 1.0f - fx) * (dj ? fy : 1.0f - fy);
			if (w <= 0.0f) {
				continue;
			}
			const int ci = std::clamp(i0 + di, map.x, map.x + map.w - 1);
			const int cj = std::clamp(j0 + dj, map.y, map.y + map.h - 1);
			// Joint bilateral: cells on another surface count little.
			if (std::abs(buf.height_map[Cell_pixel(buf, set, ci, cj)] - height) > shaded_height_units_per_lift) {
				w *= 0.05f;
			}
			wsum += w;
			vsum += w * static_cast<float>(data[static_cast<size_t>(cj - map.y) * map.w + (ci - map.x)]);
		}
	}
	return wsum > 0.0f ? vsum / (wsum * 255.0f) : 1.0f;
}

float Shaded_cpu::shadow_grid_at(const Shaded_shadow_set& set, const Shaded_shadow_field& field, const Shaded_point& p) {
	const float u = std::clamp(
			Shaded_wrap_delta(p.x - static_cast<float>(set.grid_tx)) - static_cast<float>(field.x) - 0.5f, 0.0f,
			static_cast<float>(field.w - 1));
	const float v = std::clamp(
			Shaded_wrap_delta(p.y - static_cast<float>(set.grid_ty)) - static_cast<float>(field.y) - 0.5f, 0.0f,
			static_cast<float>(field.h - 1));
	const float    w    = std::clamp(p.z - static_cast<float>(field.z) - 0.5f, 0.0f, static_cast<float>(field.d - 1));
	const int      i0   = static_cast<int>(u);
	const int      j0   = static_cast<int>(v);
	const int      k0   = static_cast<int>(w);
	const int      i1   = std::min(i0 + 1, field.w - 1);
	const int      j1   = std::min(j0 + 1, field.h - 1);
	const int      k1   = std::min(k0 + 1, field.d - 1);
	const uint8_t* data = set.field_data.data() + field.offset;
	auto           at   = [&](int i, int j, int k) {
        return data[(static_cast<size_t>(k) * field.h + j) * field.w + i];
	};
	const uint8_t corners[8] = {at(i0, j0, k0), at(i1, j0, k0), at(i0, j1, k0), at(i1, j1, k0),
								at(i0, j0, k1), at(i1, j0, k1), at(i0, j1, k1), at(i1, j1, k1)};
	return Shaded_solid_trilinear(corners, u - static_cast<float>(i0), v - static_cast<float>(j0), w - static_cast<float>(k0));
}

template <bool Write_sun>
void Shaded_cpu::light_rows_t(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
		const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_rect& r, int y0, int y1, uint8_t* levels,
		const Shaded_shadow_set* shadows, uint8_t* shadow_out, const Shaded_weather_set* weather, const Shaded_weather_out* wout,
		uint32_t* tint_out, const uint16_t* covers) {
	if (params.bins_x <= 0 || params.bins_y <= 0) {
		return;
	}
	const int      top_level = std::max(params.level_count - 1, 1);
	const auto     tiles     = static_cast<float>(c_num_tiles);
	const float    ambient   = params.ambient_level;
	const float    inv_tile  = 1.0f / params.pixels_per_tile;
	const float    inv_units = 1.0f / params.height_units_per_lift;
	const float    lift_tile = params.pixels_per_lift * inv_tile;    // Tiles per lift of screen shift.
	const float    inv_soft  = 1.0f / std::max(params.softness, 0.01f);
	const float    facing    = params.facing_min;
	uint8_t*       sky_out   = weather && wout ? wout->sky : nullptr;
	uint8_t*       fog_out   = weather && wout ? wout->fog : nullptr;                 // Codes 0 without fog.
	uint8_t*       fog_amt   = fog_out ? wout->fog_amt : nullptr;                     // Amount 0..255, for the colour pass.
	uint8_t*       fog_lit   = fog_out ? wout->fog_lit : nullptr;                     // Light on it 0..255.
	uint8_t* const sun_out   = Write_sun && weather && wout ? wout->sun : nullptr;    // Share of the sun's light 0..255.
	uint8_t*       flash_out = weather && wout ? wout->flash : nullptr;               // Levels 0 without a flash.
	// A lightning flash: its shadow map and unit direction in tiles.
	const Shaded_shadow_map* flash_map = weather && params.flash > 0.0f && weather->flash_map >= 0
														 && static_cast<size_t>(weather->flash_map) < weather->flash.maps.size()
												 ? &weather->flash.maps[static_cast<size_t>(weather->flash_map)]
												 : nullptr;
	// Rain and snow painted over the frame (1 per marked pixel).
	const uint8_t* particles = weather && params.precipitation ? weather->particles : nullptr;
	// The sun and the daylight let into covered places.
	const bool sun = weather && params.sun_active && weather->sun_on;
	// The moons: only while one is up and the option is on (the weather set then carries their pass).
	const Shaded_moon_pass* moon_pass  = weather ? weather->moon : nullptr;
	const bool              moon_on    = moon_pass && moon_pass->on;
	float                   flash_l[3] = {params.flash_x, params.flash_y, params.flash_z * params.tiles_per_lift};
	if (const float len = std::sqrt(flash_l[0] * flash_l[0] + flash_l[1] * flash_l[1] + flash_l[2] * flash_l[2]); len > 0.0f) {
		for (float& c : flash_l) {
			c /= len;
		}
	}
	// Shortest way round the wrapped world.
	auto wrap = [tiles](float d) {
		if (d > tiles * 0.5f) {
			d -= tiles;
		} else if (d < -tiles * 0.5f) {
			d += tiles;
		}
		return d;
	};
	// Level for light l, dithered against world pixels so it does not crawl.
	auto quantise = [&](float l, int x, int y) {
		const float threshold = params.dither ? Shaded_bayer4(x + params.scroll_px, y + params.scroll_py) : 0.5f;
		const int   q         = static_cast<int>(std::floor(l * static_cast<float>(top_level) + threshold));
		return static_cast<uint8_t>(std::clamp(q, 0, top_level));
	};
	// v (0..7) to a whole 0..7, dithered at its own phase (x, y).
	auto quantise7 = [&](float v, int x, int y) {
		const float threshold = params.dither ? Shaded_bayer4(x + params.scroll_px, y + params.scroll_py) : 0.5f;
		return std::clamp(static_cast<int>(std::floor(v + threshold)), 0, 7);
	};
	// The fog's 8-bit codes are dithered with interleaved gradient noise
	// (Jimenez), not the 4x4 Bayer matrix: no regular pattern for the scaler
	// to magnify.  It is fixed to world pixels, so it does not crawl.
	auto quantise7_noise = [&](float v, int x, int y) {
		const float u         = static_cast<float>(x + params.scroll_px);
		const float w         = static_cast<float>(y + params.scroll_py);
		const float f         = 0.06711056f * u + 0.00583715f * w;
		const float g         = 52.9829189f * (f - std::floor(f));
		const float threshold = params.dither ? g - std::floor(g) : 0.5f;
		return std::clamp(static_cast<int>(std::floor(v + threshold)), 0, 7);
	};
	// Height under the fog at pixel (x, y), smoothed over a few pixels so the
	// fog thins with height as a soft ramp, not a step along every object's edge.
	auto fog_height_at = [&](int x, int y) {
		// Clamp to the buffers' game-area bounds (they start at -origin, not 0).
		constexpr int d     = 4;
		const auto    bb    = buf.bounds();
		const int     xs[3] = {std::max(x - d, bb.x), x, std::min(x + d, bb.x + bb.w - 1)};
		const int     ys[3] = {std::max(y - d, bb.y), y, std::min(y + d, bb.y + bb.h - 1)};
		float         sum   = 0.0f;
		for (const int yy : ys) {
			for (const int xx : xs) {
				sum += static_cast<float>(buf.height_map[buf.index(xx, yy)]);
			}
		}
		return sum * (1.0f / 9.0f) * inv_units;
	};
	// The light of bin's lights at a point, as the fog scatters it: point
	// lights by 3D distance, area lights over their band, the light's own
	// object in full; no facing and no shadows.
	auto scatter_sum = [&](int bin, int id, float px, float py, float wz) {
		float s = 0.0f;
		for (uint32_t k = bin_offsets[bin]; k < bin_offsets[bin + 1]; k++) {
			const Shaded_light_record& l = lights[bin_lights[k]];
			if (l.flags & (shaded_light_off | shaded_light_directional)) {
				continue;
			}
			if (id != shaded_id_none && l.object_id == id) {
				s += l.intensity;
				continue;
			}
			const float radius = l.radius * params.radius_scale;
			const float r2     = radius * radius;
			const float dx     = wrap(l.x - px);
			const float dy     = wrap(l.y - py);
			const float h2     = dx * dx + dy * dy;
			if (h2 >= r2) {
				continue;
			}
			if (l.flags & shaded_light_area) {
				if (wz >= l.z - 1.0f && wz <= l.z + params.area_height) {
					s += l.intensity * Shaded_light_falloff(l, h2 / r2);
				}
				continue;
			}
			const float dz = (l.z - wz) * params.tiles_per_lift;
			const float d2 = h2 + dz * dz;
			if (d2 < r2) {
				s += l.intensity * Shaded_light_falloff(l, d2 / r2);
			}
		}
		return s;
	};
	for (int y = y0; y < y1; y++) {
		const int   row   = buf.index(0, y);
		const int   bin_y = std::clamp(y / params.bin_size, 0, params.bins_y - 1);
		const float base_x
				= static_cast<float>(params.scroll_tx) + static_cast<float>(r.x + params.scroll_px) * inv_tile + 0.5f * inv_tile;
		const float base_y = static_cast<float>(params.scroll_ty) + (static_cast<float>(y + params.scroll_py) + 0.5f) * inv_tile;
		// The light bin of the column: x / bin_size, stepped along the row (for x >= 0).
		int bin_col = r.x >= 0 ? std::min(r.x / params.bin_size, params.bins_x - 1) : 0;
		int bin_end = r.x >= 0 ? (r.x / params.bin_size + 1) * params.bin_size : 0;
		for (int x = r.x; x < r.x + r.w; x++) {
			if (r.x >= 0) {
				if (x >= bin_end) {
					bin_col = std::min(bin_col + 1, params.bins_x - 1);
					bin_end += params.bin_size;
				}
			} else {
				bin_col = std::clamp(x / params.bin_size, 0, params.bins_x - 1);
			}
			const int     idx  = row + x;
			const uint8_t face = buf.facing_map[idx] & shaded_face_mask;
			if (face == shaded_face_none) {
				levels[idx] = quantise(ambient, x, y);
				if (shadow_out) {
					shadow_out[idx] = 255;
				}
				if (tint_out) {
					tint_out[idx] = shaded_default_tint;
				}
				if (sky_out) {
					sky_out[idx] = 255;
				}
				if (sun_out) {
					sun_out[idx] = 255;
				}
				if (fog_out) {
					fog_out[idx] = 0;
					if (fog_amt && fog_lit) {
						fog_amt[idx] = 0;
						fog_lit[idx] = 0;
					}
				}
				if (flash_out) {
					flash_out[idx] = 0;
				}
				continue;
			}
			// World position as in Shaded_light::world_position, unwrapped.
			const float          wz       = static_cast<float>(buf.height_map[idx]) * inv_units;
			const float          px       = base_x + static_cast<float>(x - r.x) * inv_tile + wz * lift_tile;
			const float          py       = base_y + wz * lift_tile;
			const Shaded_normalf n        = Shaded_pixel_normal(buf, idx, face);
			const int            id       = buf.object_ids[idx];
			const bool           roof_px  = Is_roof_pixel(buf, id);
			const int            bin      = bin_y * params.bins_x + bin_col;
			float                sum      = 0.0f;
			float                full     = 0.0f;                  // Unshadowed sum, with shadows.
			float                tint[3]  = {0.0f, 0.0f, 0.0f};    // Colour-weighted sum.
			auto                 add_tint = [&](const Shaded_light_record& l, float w) {
                if (tint_out) {
                    tint[0] += w * l.red;
                    tint[1] += w * l.green;
                    tint[2] += w * l.blue;
                }
			};
			if (sun_out) {
				sun_out[idx] = 255;    // In the sun, unless the sun term says otherwise.
			}
			float ambient_p = ambient;    // The sky term, after the weather.
			float o         = 1.0f;       // Open to the sky.
			float cloud_s   = 1.0f;       // The sky light's cloud term, for the moons.
			float lamp_k    = 1.0f;       // Lamps' share: off by day in the open.
			// The pixel's grid column; the moons' set shares the weather set's grid, so it is theirs too.
			Shaded_column_ref ref;
			if (weather) {
				// Clouds take their share of the sky light where it is open.
				const Shaded_point p{px, py, wz};
				ref           = Shaded_column_for(*weather, p, n);
				o             = Shaded_weather_open(*weather, p, ref);
				const float c = o > 0.0f ? Shaded_cloud_cover(*weather, p) : 0.0f;
				const float s = 1.0f - params.cloud_shadows * o * c;
				ambient_p     = ambient * s;
				cloud_s       = s;
				if (sun) {
					// The sun's shade, as far as the clouds leave it.
					const Shaded_sun_result sr = Shaded_sun_term(params, *weather, p, n, s, ref);
					ambient_p *= sr.level;
					lamp_k = sr.lamp;
					if (sun_out) {
						// 1 in the sun, 0 where the shade or the indoors takes the most light.
						const float depth
								= std::max(std::max(params.sun_shade * params.sun_k, params.sun_indoor * params.sun_fade), 0.01f);
						sun_out[idx] = static_cast<uint8_t>(
								std::lround(std::clamp((sr.level - (1.0f - depth)) / depth, 0.0f, 1.0f) * 255.0f));
					}
				}
				if (sky_out) {
					sky_out[idx] = o <= 0.0f ? 0 : static_cast<uint8_t>(1 + std::lround(std::clamp(s, 0.0f, 1.0f) * 254.0f));
				}
			}
			// Light let through: 1 - strength * (1 - Ts * Tg).  With strength
			// 0 it is exactly 1, and the sums below are those without shadows.
			Screen_taps taps;
			bool        taps_ready    = false;
			auto        shadow_factor = [&](int li) {
                float     t = 1.0f;
                const int m = shadows->light_map[li];
                if (m >= 0) {
                    const Shaded_shadow_map& map = shadows->maps[m];
                    if (!taps_ready) {
                        taps       = Screen_taps_at(buf, *shadows, x, y, buf.height_map[idx]);
                        taps_ready = true;
                    }
                    t = Taps_inside(taps, map) ? Taps_sample(taps, *shadows, map)
													  : shadow_screen_at(buf, *shadows, map, x, y, buf.height_map[idx]);
                }
                const int f = shadows->light_field[li];
                if (f >= 0) {
                    t *= shadow_grid_at(*shadows, shadows->fields[f], Shaded_point{px, py, wz});
                }
                return 1.0f - shadows->strength * (1.0f - t);
			};
			for (uint32_t k = bin_offsets[bin]; k < bin_offsets[bin + 1]; k++) {
				const Shaded_light_record& l = lights[bin_lights[k]];
				if (id != shaded_id_none && l.object_id == id) {
					sum += l.intensity;    // The light's own object.
					full += l.intensity;
					add_tint(l, l.intensity);
					continue;
				}
				if (roof_px && (l.flags & shaded_light_covered)) {
					continue;    // Under this roof: it stays dark from outside.
				}
				if (covers && id != shaded_id_none) {
					const uint16_t* c = covers + static_cast<size_t>(bin_lights[k]) * shaded_light_covers;
					if (std::find(c, c + shaded_light_covers, id) != c + shaded_light_covers) {
						continue;    // Drawn over the bearer: its face is turned away.
					}
				}
				const float radius = l.radius * params.radius_scale;
				const float r2     = radius * radius;
				const float dx     = wrap(l.x - px);
				const float dy     = wrap(l.y - py);
				const float h2     = dx * dx + dy * dy;
				if (h2 >= r2) {
					continue;
				}
				if (l.flags & shaded_light_area) {
					if (wz >= l.z - 1.0f && wz <= l.z + params.area_height) {
						if (!shadows) {
							sum += l.intensity * Shaded_light_falloff(l, h2 / r2);
							add_tint(l, l.intensity * Shaded_light_falloff(l, h2 / r2));
							continue;
						}
						const float f = shadow_factor(bin_lights[k]);
						full += l.intensity * Shaded_light_falloff(l, h2 / r2);
						sum += l.intensity * f * Shaded_light_falloff(l, h2 / r2);
						add_tint(l, l.intensity * f * Shaded_light_falloff(l, h2 / r2));
					}
					continue;
				}
				const float dz = (l.z - wz) * params.tiles_per_lift;
				const float d2 = h2 + dz * dz;
				if (d2 >= r2) {
					continue;
				}
				const float dot   = n.x * dx + n.y * dy + n.z * dz;
				const float ndotl = d2 > 1e-6f ? dot / std::sqrt(d2) : 1.0f;
				if (ndotl <= 0.0f) {
					continue;
				}
				if (!shadows) {
					sum += l.intensity * Shaded_light_falloff(l, d2 / r2) * (facing + (1.0f - facing) * ndotl);
					add_tint(l, l.intensity * Shaded_light_falloff(l, d2 / r2) * (facing + (1.0f - facing) * ndotl));
					continue;
				}
				const float f = shadow_factor(bin_lights[k]);
				full += l.intensity * Shaded_light_falloff(l, d2 / r2) * (facing + (1.0f - facing) * ndotl);
				sum += l.intensity * f * Shaded_light_falloff(l, d2 / r2) * (facing + (1.0f - facing) * ndotl);
				add_tint(l, l.intensity * f * Shaded_light_falloff(l, d2 / r2) * (facing + (1.0f - facing) * ndotl));
			}
			float moon_sum = 0.0f;    // Moonlight: lamp-like, but not turned off by day.
			if (moon_on) {
				const Shaded_moon_pass& m = *moon_pass;
				// The brighter moon: traced like the sun (1 where it reaches the pixel, 0 in shadow or under a roof).
				float bright = 0.0f;
				if (m.k_bright > 0.0f) {
					if (m.trace) {
						const Shaded_point p{px, py, wz};
						bright = Shaded_sun_term(m.view, m.set, p, n, 1.0f, ref).level;
					} else {
						const Shaded_normalf l  = Shaded_sun_direction(m.view);
						const float          nl = std::clamp((n.x * l.x + n.y * l.y + n.z * l.z) / std::max(l.z, 0.2f), 0.0f, 1.0f);
						bright                  = o > 0.0f ? 1.0f - m.view.sun_face * (1.0f - nl) : 0.0f;
					}
				}
				// The dimmer moon: its face and the open sky, no trace.
				float fill = 0.0f;
				if (m.k_fill > 0.0f && o > 0.0f) {
					const float nl
							= std::clamp((n.x * m.fill_x + n.y * m.fill_y + n.z * m.fill_z) / std::max(m.fill_z, 0.2f), 0.0f, 1.0f);
					fill = o * (1.0f - m.view.sun_face * (1.0f - nl));
				}
				const float wb = m.k_bright * bright * cloud_s;
				const float wf = m.k_fill * fill * cloud_s;
				if (wb > 0.0f || wf > 0.0f) {
					moon_sum = wb + wf;
					sum += moon_sum;
					full += moon_sum;
					if (tint_out) {
						for (int c = 0; c < 3; c++) {
							tint[c] += wb * m.bright_rgb[c] + wf * m.fill_rgb[c];
						}
					}
				}
			}
			const float lit_sum = moon_on ? (sum - moon_sum) * lamp_k + moon_sum : sum * lamp_k;
			// With no light on it the lamps' term is exactly 0 (exp(-0) is 1): the level is the sky's.
			float level = lit_sum == 0.0f
								  ? ambient_p
								  : ambient_p + (1.0f - ambient_p) * (1.0f - std::exp(-lit_sum * params.brightness * inv_soft));
			if (flash_map) {
				// The flash lifts faces turned to it as far as its shadows
				// let it through; a trace through a penumbra's last 1/32 is
				// left out, so every pixel it lifts has a flash level.
				float       f     = 0.0f;
				const float ndotl = n.x * flash_l[0] + n.y * flash_l[1] + n.z * flash_l[2];
				if (ndotl > 0.0f) {
					const float t = shadow_screen_at(buf, weather->flash, *flash_map, x, y, buf.height_map[idx]);
					f             = std::min(params.flash * t * (facing + (1.0f - facing) * ndotl), 1.0f);
					f             = f < 1.0f / 32.0f ? 0.0f : f;
				}
				level += (1.0f - level) * f;
				if (flash_out) {
					flash_out[idx] = static_cast<uint8_t>(f > 0.0f ? std::max(quantise7(f * 7.0f, x + 3, y + 2), 1) : 0);
				}
			} else if (flash_out) {
				flash_out[idx] = 0;
			}
			if (particles && particles[idx] && o > 0.0f) {
				// A drop or flake in the open takes the light where it is:
				// the sky and the lamps' light without the surface's facing
				// or shadows, and the flash as far as its shadows let it.
				const float scatter   = scatter_sum(bin, id, px, py, wz);
				float       scattered = ambient_p + (1.0f - ambient_p) * (1.0f - std::exp(-scatter * params.brightness * inv_soft));
				if (flash_map) {
					const float t = shadow_screen_at(buf, weather->flash, *flash_map, x, y, buf.height_map[idx]);
					const float f = std::min(params.flash * t, 1.0f);
					scattered += f < 1.0f / 32.0f ? 0.0f : (1.0f - scattered) * f;
				}
				level = Shaded_particle_level(level, scattered, o);
			}
			levels[idx] = quantise(level, x, y);
			if (tint_out) {
				uint32_t t = shaded_default_tint;
				if (sum > 1e-6f) {
					t = 0;
					for (int k = 0; k < 3; k++) {
						const int c = std::clamp(static_cast<int>(std::lround(tint[k] / sum * 255.0f)), 0, 255);
						t |= static_cast<uint32_t>(c) << (16 - 8 * k);
					}
				}
				tint_out[idx] = t;
			}
			if (fog_out) {
				// Fog in front of the pixel, lit by the sky and by the lamps
				// whose light it scatters (no facing, no shadows).  The fog is
				// a layer over the ground: its patches and distance are read at
				// the pixel's ground position, and its thinning with height at
				// the smoothed height, so no edge of any object shows in it.
				float   m    = 0.0f;
				float   lit  = 0.0f;
				uint8_t code = 0;
				if (params.fog) {
					const float gx = px - wz * lift_tile;
					const float gy = py - wz * lift_tile;
					m              = Shaded_fog_factor(params, Shaded_point{gx, gy, fog_height_at(x, y)}, o);
				}
				if (m > 0.0f) {
					const float scatter = scatter_sum(bin, id, px, py, wz);
					const float glow    = 1.0f - std::exp(-scatter * params.brightness * params.fog_scatter * inv_soft);
					// A lamp lights the fog round it and makes it read a little
					// thicker there.  The light on the fog eases in (glow squared)
					// and tops out well short of white: a soft glow, not a disc.
					m            = std::min(m * (1.0f + params.fog_halo * glow * glow), 7.0f / 8.0f);
					lit          = ambient_p + (1.0f - ambient_p) * 0.6f * glow * glow;
					const int fk = quantise7_noise(m * 8.0f, x + 2, y + 1);
					if (fk > 0) {
						code = static_cast<uint8_t>(fk + 8 * quantise7_noise(lit * 7.0f, x + 1, y + 3));
					}
				}
				fog_out[idx] = code;
				if (fog_amt && fog_lit) {
					fog_amt[idx] = static_cast<uint8_t>(std::lround(std::clamp(m, 0.0f, 1.0f) * 255.0f));
					fog_lit[idx] = static_cast<uint8_t>(std::lround(std::clamp(lit, 0.0f, 1.0f) * 255.0f));
				}
			}
			if (shadow_out) {
				shadow_out[idx]
						= full > 0.0f ? static_cast<uint8_t>(std::lround(std::clamp(sum / full, 0.0f, 1.0f) * 255.0f)) : 255;
			}
		}
	}
}

void Shaded_cpu::light_rows(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_light_record* lights,
		const uint32_t* bin_offsets, const uint16_t* bin_lights, const Shaded_rect& r, int y0, int y1, uint8_t* levels,
		const Shaded_shadow_set* shadows, uint8_t* shadow_out, const Shaded_weather_set* weather, const Shaded_weather_out* wout,
		uint32_t* tint_out, const uint16_t* covers) {
	if (weather && wout && wout->sun) {
		light_rows_t<true>(
				buf, params, lights, bin_offsets, bin_lights, r, y0, y1, levels, shadows, shadow_out, weather, wout, tint_out,
				covers);
	} else {
		light_rows_t<false>(
				buf, params, lights, bin_offsets, bin_lights, r, y0, y1, levels, shadows, shadow_out, weather, wout, tint_out,
				covers);
	}
}

void Shaded_cpu::apply_light_rows(
		const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels, const uint8_t* remap,
		unsigned char* frame) {
	for (int y = y0; y < y1; y++) {
		const int idx = buf.index(r.x, y);
		for (int i = idx; i < idx + r.w; i++) {
			frame[i] = remap[levels[i] * 256 + frame[i]];
		}
	}
}

void Shaded_cpu::apply_weather_rows(
		const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels, const uint8_t* remap,
		const uint8_t* fog_codes, const uint8_t* fog_table, const uint8_t* flash_levels, const uint8_t* flash_table,
		unsigned char* frame) {
	for (int y = y0; y < y1; y++) {
		const int idx = buf.index(r.x, y);
		for (int i = idx; i < idx + r.w; i++) {
			int pix = remap[levels[i] * 256 + frame[i]];
			if (flash_table && flash_levels && flash_levels[i]) {
				pix = flash_table[flash_levels[i] * 256 + pix];
			}
			if (fog_table && fog_codes && fog_codes[i]) {
				pix = fog_table[fog_codes[i] * 256 + pix];
			}
			frame[i] = static_cast<unsigned char>(pix);
		}
	}
}

void Shaded_cpu::apply_level_rows(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_rect& r, int y0, int y1, float level,
		const uint8_t* remap, unsigned char* frame) {
	const int top_level = std::max(params.level_count - 1, 1);
	for (int y = y0; y < y1; y++) {
		const int row = buf.index(0, y);
		for (int x = r.x; x < r.x + r.w; x++) {
			// As light_rows quantises the level of unlit pixels.
			const float threshold = params.dither ? Shaded_bayer4(x + params.scroll_px, y + params.scroll_py) : 0.5f;
			const int   q         = static_cast<int>(std::floor(level * static_cast<float>(top_level) + threshold));
			frame[row + x]        = remap[std::clamp(q, 0, top_level) * 256 + frame[row + x]];
		}
	}
}

float Shaded_cpu::palette_luminance(const uint8_t* pal768, const uint8_t* day768) {
	long sum = 0, day = 0;
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		sum += Shaded_luminance(pal768[3 * i], pal768[3 * i + 1], pal768[3 * i + 2]);
		day += Shaded_luminance(day768[3 * i], day768[3 * i + 1], day768[3 * i + 2]);
	}
	return day > 0 ? static_cast<float>(sum) / static_cast<float>(day) : 0.0f;
}

int Shaded_cpu::nearest_colour(const uint8_t* pal768, int r, int g, int b, int first, int last) {
	int best      = first;
	int best_dist = std::numeric_limits<int>::max();
	for (int i = first; i <= last; i++) {
		const int dr   = r - pal768[3 * i];
		const int dg   = g - pal768[3 * i + 1];
		const int db   = b - pal768[3 * i + 2];
		const int dist = dr * dr + dg * dg + db * db;
		if (dist < best_dist) {
			best      = i;
			best_dist = dist;
			if (dist == 0) {
				break;
			}
		}
	}
	return best;
}

void Shaded_cpu::colour_lab(int r, int g, int b, float lab[3]) {
	auto lin = [](int v) {
		const float c = static_cast<float>(v) / 63.0f;
		return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
	};
	const float lr = lin(r), lg = lin(g), lb = lin(b);
	const float x = (0.4124f * lr + 0.3576f * lg + 0.1805f * lb) / 0.95047f;
	const float y = 0.2126f * lr + 0.7152f * lg + 0.0722f * lb;
	const float z = (0.0193f * lr + 0.1192f * lg + 0.9505f * lb) / 1.08883f;
	auto        f = [](float t) {
        return t > 0.008856f ? std::cbrt(t) : 7.787f * t + 16.0f / 116.0f;
	};
	const float fx = f(x), fy = f(y), fz = f(z);
	lab[0] = 116.0f * fy - 16.0f;
	lab[1] = 500.0f * (fx - fy);
	lab[2] = 200.0f * (fy - fz);
}

int Shaded_cpu::nearest_colour_lab(const float (*pal_lab)[3], const float lab[3], int first, int last) {
	int   best      = first;
	float best_dist = std::numeric_limits<float>::max();
	for (int i = first; i <= last; i++) {
		const float dl = lab[0] - pal_lab[i][0];
		const float da = lab[1] - pal_lab[i][1];
		const float db = lab[2] - pal_lab[i][2];
		// Lightness weighted 4: hue stays close, and the ramp no more often
		// steps darker as the light rises than with RGB distance.
		const float dist = 4.0f * dl * dl + da * da + db * db;
		if (dist < best_dist) {
			best      = i;
			best_dist = dist;
			if (dist == 0.0f) {
				break;
			}
		}
	}
	return best;
}

// How much of the night tint applies for an ambient palette of luminance y
// (relative to DAY): full in the dark, none by dusk and dawn.
static float Night_tint_weight(float y, float tint) {
	if (tint <= 0.0f) {
		return 0.0f;
	}
	const float dark
			= std::clamp((shaded_night_tint_dusk_y - y) / (shaded_night_tint_dusk_y - shaded_night_tint_night_y), 0.0f, 1.0f);
	return std::min(tint, 1.0f) * dark;
}

// Colours i = 1..shaded_last_lit_index of in768 keep their luminance and lose
// (weight 0.5) or turn blue (weight 1) in their chroma; the rest copy through.
static void Apply_night_tint(const uint8_t* in768, float weight, uint8_t* out768) {
	std::memcpy(out768, in768, 768);
	// Cool blue gain per channel, scaled to keep luminance.
	constexpr float gain_r = 0.75f, gain_g = 0.93f, gain_b = 1.35f;
	constexpr float norm     = 0.299f * gain_r + 0.587f * gain_g + 0.114f * gain_b;
	const float     to_grey  = std::min(weight / 0.5f, 1.0f);
	const float     to_blue  = std::clamp((weight - 0.5f) / 0.5f, 0.0f, 1.0f);
	const float     gains[3] = {gain_r / norm, gain_g / norm, gain_b / norm};
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		const float rgb[3]
				= {static_cast<float>(in768[3 * i]), static_cast<float>(in768[3 * i + 1]), static_cast<float>(in768[3 * i + 2])};
		const float y = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
		for (int k = 0; k < 3; k++) {
			const float grey  = rgb[k] + (y - rgb[k]) * to_grey;
			const float blue  = grey * (1.0f + (gains[k] - 1.0f) * to_blue);
			out768[3 * i + k] = static_cast<uint8_t>(std::clamp(std::lround(blue), 0L, 63L));
		}
	}
}

// The least green (6-bit) a lamp-lit colour c of palette index i may have,
// read as gains over DAY: amber keeps green's gain at least blue's, at least
// halfway from blue's to red's (level with blue under a red gain is pink)
// and at least 0.8 of red's, and never above red's. A channel DAY barely
// has (under 6 of 63) says nothing about the light and is left out; with
// green or red missing there is no bound (returns c[1]).
static float Warm_green_need(const float c[3], const uint8_t* day768, int i) {
	constexpr int min_day = 6;
	const int     dr = day768[3 * i], dg = day768[3 * i + 1], db = day768[3 * i + 2];
	if (dg < min_day || dr < min_day) {
		return c[1];
	}
	const float gain_r = c[0] / static_cast<float>(dr);
	float       need   = 0.8f * gain_r;
	if (db >= min_day) {
		const float gain_b = c[2] / static_cast<float>(db);
		need               = std::max({need, gain_b, 0.5f * (gain_r + gain_b)});
	}
	return std::min(need, gain_r) * static_cast<float>(dg);
}

// A ramp colour c (6-bit) of index i between the night and a warmed light
// stop: where the light's gain over DAY is warm (red over blue), green is
// lifted to Warm_green_need, as warm_stop does for the stop itself. A night
// stop that is pink for a colour would otherwise carry pink into the
// falloff. lift (0..1) eases it in from the night.
static void Warm_ramp_green(float c[3], const uint8_t* day768, int i, float lift) {
	const int dr = day768[3 * i], db = day768[3 * i + 2];
	if (dr <= 0 || static_cast<float>(db) * c[0] <= static_cast<float>(dr) * c[2]) {
		return;    // Not warm: red's gain is not above blue's.
	}
	const int dg = day768[3 * i + 1];
	if (dg >= 6 && dr >= 6) {
		// Nor above red's gain: the mid-ramp lifts towards blue would turn a
		// red cloth orange.
		const float cap = c[0] * static_cast<float>(dg) / static_cast<float>(dr);
		if (c[1] > cap) {
			c[1] -= (c[1] - cap) * lift;
		}
	}
	const float need = Warm_green_need(c, day768, i);
	if (c[1] < need) {
		c[1] = std::min(c[1] + (need - c[1]) * lift, 63.0f);
	}
}

void Shaded_cpu::warm_stop(const uint8_t* stop768, const uint8_t* day768, float warmth, uint8_t* out768) {
	std::memcpy(out768, stop768, 768);
	if (warmth <= 0.0f) {
		return;
	}
	constexpr float gain[3] = {1.0f, 0.80f, 0.55f};    // Amber lamplight.
	// Every colour the light changes, the water too (the colour overlay
	// lights it; unwarmed, CANDLE turned lit water lilac).
	for (int i = 1; i < 256; i++) {
		if (!Shaded_relit_index(i)) {
			continue;
		}
		const float y = 0.299f * stop768[3 * i] + 0.587f * stop768[3 * i + 1] + 0.114f * stop768[3 * i + 2];
		float       w[3];
		for (int k = 0; k < 3; k++) {
			w[k] = static_cast<float>(day768[3 * i + k]) * gain[k];
		}
		const float yw    = 0.299f * w[0] + 0.587f * w[1] + 0.114f * w[2];
		const float scale = yw > 0.01f ? y / yw : 0.0f;
		float       mix[3];
		for (int k = 0; k < 3; k++) {
			const float warm = std::min(w[k] * scale, 63.0f);
			mix[k]           = static_cast<float>(stop768[3 * i + k]) + (warm - static_cast<float>(stop768[3 * i + k])) * warmth;
		}
		// Lamplight tints a colour the way amber does (Warm_green_need). SI's
		// CANDLE takes more green than blue from neutral stone, so half of it
		// (the default warmth) still left pink pools and a magenta falloff,
		// and redder than DAY brick (exult#1017, magenta2 report). Lift green
		// to the bound, then scale back to the stop's luminance.
		const float need_g = Warm_green_need(mix, day768, i);
		if (mix[1] < need_g) {
			mix[1]          = need_g;
			const float ym  = 0.299f * mix[0] + 0.587f * mix[1] + 0.114f * mix[2];
			const float fit = ym > 0.01f ? y / ym : 1.0f;
			for (float& v : mix) {
				v *= fit;
			}
		}
		for (int k = 0; k < 3; k++) {
			out768[3 * i + k] = static_cast<uint8_t>(std::clamp(std::lround(mix[k]), 0L, 63L));
		}
	}
}

/*
 *  The night palette lifts its brightest and bluest colours (the pure blue
 *  water 0x4b-0x50 keep 0.82 of DAY's luminance, pale stone and cliffs
 *  0.6, against 0.39 for the median colour), so they read as daylit
 *  beside everything else.  Each lit colour is held to the ambient level
 *  of its own DAY luminance, by night_cap (0 leaves the game's colours).
 */
static void Cap_night_highlights(const uint8_t* ambient768, const uint8_t* day768, float ambient, float cap, uint8_t* out768) {
	std::memcpy(out768, ambient768, 768);
	if (cap <= 0.0f) {
		return;
	}
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		const float ya = static_cast<float>(Shaded_luminance(ambient768[3 * i], ambient768[3 * i + 1], ambient768[3 * i + 2]));
		const float yd = static_cast<float>(Shaded_luminance(day768[3 * i], day768[3 * i + 1], day768[3 * i + 2]));
		if (ya <= 1.0f || ya <= ambient * yd) {
			continue;
		}
		const float s = 1.0f - cap * (1.0f - ambient * yd / ya);
		for (int k = 0; k < 3; k++) {
			out768[3 * i + k]
					= static_cast<uint8_t>(std::clamp(std::lround(static_cast<float>(ambient768[3 * i + k]) * s), 0L, 63L));
		}
	}
}

/*
 *  The water colours (0xe0-0xe7) as they show at night: the game's night
 *  palette keeps them a vivid blue while everything round them is dark
 *  (its blue is 3/4 of DAY's, the soil's is 0), so they take half their
 *  ambient colour scaled to the ambient level's luminance and half DAY's
 *  colour at that level.  At ambient 1 (day) they are the palette's own.
 */
static void Water_night_colours(const uint8_t* ambient768, const uint8_t* day768, float ambient, uint8_t* out768) {
	for (int i = 0xe0; i <= 0xe7; i++) {
		const float ya = static_cast<float>(Shaded_luminance(ambient768[3 * i], ambient768[3 * i + 1], ambient768[3 * i + 2]));
		const float yd = static_cast<float>(Shaded_luminance(day768[3 * i], day768[3 * i + 1], day768[3 * i + 2]));
		const float s  = ya > 1.0f ? std::min(1.0f, ambient * yd / ya) : 1.0f;
		for (int k = 0; k < 3; k++) {
			const float v
					= 0.5f * static_cast<float>(ambient768[3 * i + k]) * s + 0.5f * static_cast<float>(day768[3 * i + k]) * ambient;
			out768[3 * i + k] = static_cast<uint8_t>(std::clamp(std::lround(v), 0L, 63L));
		}
	}
}

void Shaded_cpu::build_remap(
		const uint8_t* ambient768, const uint8_t* const refs[4], Shaded_light_params& params, uint8_t* remap, uint8_t* displayed768,
		Shaded_ramp* ramp, float warmth) {
	const uint8_t* day = refs[0];
	// The light stops, warmed (a copy; the game's palettes are not changed).
	uint8_t warmed[4][768];
	for (int k = 1; k < 4; k++) {
		warm_stop(refs[k], day, warmth, warmed[k]);
	}
	// The stops: black, A at its (slider scaled) luminance, then the brighter
	// reference palettes by luminance, DAY last at 1.
	const float    ambient = std::clamp(palette_luminance(ambient768, day) * params.ambient, 0.0f, 1.0f);
	Shaded_ramp    stops;
	const uint8_t* colours[6];
	auto           add_stop = [&](int palette, float level, const uint8_t* pal) {
        stops.palette[stops.count] = palette;
        stops.level[stops.count]   = level;
        colours[stops.count]       = pal;
        stops.count++;
	};
	add_stop(Shaded_ramp::black, 0.0f, nullptr);
	// The night tint recolours the ambient stop only (same luminance per
	// colour), so lamp and fire light keep their own colours.
	uint8_t        tinted[768];
	const uint8_t* ambient_colours = ambient768;
	{
		const float weight = Night_tint_weight(palette_luminance(ambient768, day), params.night_tint);
		if (weight > 0.0f) {
			Apply_night_tint(ambient768, weight, tinted);
			ambient_colours = tinted;
		}
	}
	uint8_t capped[768];
	Cap_night_highlights(ambient_colours, day, ambient, params.night_cap, capped);
	ambient_colours = capped;
	add_stop(Shaded_ramp::ambient, ambient, ambient_colours);
	std::pair<float, int> brighter[3];
	int                   nbrighter = 0;
	for (int k = 1; k < 4; k++) {
		const float y = palette_luminance(refs[k], day);
		if (y > ambient + 0.02f && y < 0.98f) {
			brighter[nbrighter++] = std::make_pair(y, k);
		}
	}
	std::sort(brighter, brighter + nbrighter);
	for (int k = 0; k < nbrighter; k++) {
		add_stop(shaded_ref_palettes[brighter[k].second], brighter[k].first, warmed[brighter[k].second]);
	}
	add_stop(shaded_ref_palettes[0], 1.0f, day);
	// Ramp colours are matched to DAY in CIELAB, lightness weighted 4: plain
	// RGB distance turned DUSK/NIGHT olives and sea-greens and lit reds into
	// DAY's greens and yellow-greens (green-tint.md).
	float day_lab[shaded_last_lit_index + 1][3] = {};
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		colour_lab(day[3 * i], day[3 * i + 1], day[3 * i + 2], day_lab[i]);
	}
	const int top = std::max(params.level_count - 1, 1);
	for (int q = 0; q < shaded_light_levels; q++) {
		const float l   = std::min(static_cast<float>(q) / static_cast<float>(top), 1.0f);
		int         seg = 0;    // Stops seg and seg + 1 bracket l.
		while (seg + 2 < stops.count && l > stops.level[seg + 1]) {
			seg++;
		}
		const float span = stops.level[seg + 1] - stops.level[seg];
		const float t    = span > 1e-6f ? std::clamp((l - stops.level[seg]) / span, 0.0f, 1.0f) : 1.0f;
		uint8_t*    row  = remap + q * 256;
		for (int i = 0; i < 256; i++) {
			row[i] = static_cast<uint8_t>(i);
		}
		for (int i = 1; i <= shaded_last_lit_index; i++) {
			int c[3];
			for (int k = 0; k < 3; k++) {
				const float lo = colours[seg] ? colours[seg][3 * i + k] : 0.0f;
				const float hi = colours[seg + 1] ? colours[seg + 1][3 * i + k] : 0.0f;
				c[k]           = static_cast<int>(std::lround(lo + (hi - lo) * t));
			}
			// Warm mid-ramp: between a cool ambient and a warm light stop the
			// green must not fall below either end, nor below blue where the
			// light is warm (red above blue), or the middle turns magenta.
			const float lo_g    = colours[seg] ? colours[seg][3 * i + 1] : 0.0f;
			const float hi_g    = colours[seg + 1] ? colours[seg + 1][3 * i + 1] : 0.0f;
			const bool  warm_hi = colours[seg + 1] && colours[seg + 1][3 * i] >= colours[seg + 1][3 * i + 2];
			int         green   = std::max(c[1], static_cast<int>(std::lround(std::min(lo_g, hi_g))));
			if (warm_hi && green < c[2]) {
				// Strongest mid-segment, none at the stops themselves.
				green += static_cast<int>(std::lround(static_cast<float>(c[2] - green) * 4.0f * t * (1.0f - t)));
			}
			c[1] = std::min(green, 63);
			if (warmth > 0.0f && seg >= 1 && t > 0.0f) {
				float cf[3] = {static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])};
				Warm_ramp_green(cf, day, i, std::min(3.0f * t, 1.0f));
				c[1] = static_cast<int>(std::lround(cf[1]));
			}
			float lab[3];
			colour_lab(c[0], c[1], c[2], lab);
			// Nearest DAY colour, not letting the snap lose the green again.
			int   best      = 1;
			float best_dist = std::numeric_limits<float>::max();
			for (int j = 1; j <= shaded_last_lit_index; j++) {
				const float dl      = lab[0] - day_lab[j][0];
				const float da      = lab[1] - day_lab[j][1];
				const float db      = lab[2] - day_lab[j][2];
				const float short_g = std::max(0.0f, static_cast<float>(c[1] - day[3 * j + 1]) - 1.0f);
				// Nor pick a colour more pink or magenta (green under the
				// mean of red and blue) than wanted: warm light on blue cloth
				// snapped to purple, on warm grey stone to dusky pink.
				auto magenta = [](int r, int g, int b) {
					return 0.5f * static_cast<float>(r + b) - static_cast<float>(g);
				};
				const float to_mag = std::max(
						0.0f, magenta(day[3 * j], day[3 * j + 1], day[3 * j + 2]) - std::max(magenta(c[0], c[1], c[2]), 0.0f));
				const float dist = 4.0f * dl * dl + da * da + db * db + 24.0f * short_g * short_g + 24.0f * to_mag * to_mag;
				if (dist < best_dist) {
					best      = j;
					best_dist = dist;
					if (dist == 0.0f) {
						break;
					}
				}
			}
			row[i] = static_cast<uint8_t>(best);
		}
	}
	// B': DAY for the relit indices, A's own cycling colours, DAY's 0xff.
	// The flame ranges take the first stop above ambient instead (CANDLE at
	// night; DAY when no light palette is brighter than A), as the light
	// palette Exult shows at night with a flame in view.
	const uint8_t* glow = colours[2];
	std::memcpy(displayed768, day, 768);
	for (int i = shaded_last_lit_index + 1; i < 0xff; i++) {
		std::memcpy(displayed768 + 3 * i, (Shaded_glow_index(i) ? glow : ambient768) + 3 * i, 3);
	}
	Water_night_colours(ambient_colours, day, ambient, displayed768);
	params.ambient_level = ambient;
	if (ramp) {
		*ramp = stops;
	}
}

void Shaded_cpu::build_colour_ramp(
		const uint8_t* ambient768, const uint8_t* const refs[4], const Shaded_light_params& params, float pool, float warmth,
		const uint8_t* remap, uint32_t* mul, uint32_t* add) {
	const uint8_t* day = refs[0];
	uint8_t        candle[768];
	warm_stop(refs[1], day, warmth, candle);
	const float    ambient = std::clamp(palette_luminance(ambient768, day) * params.ambient, 0.0f, 1.0f);
	uint8_t        tinted[768];
	const uint8_t* ambient_colours = ambient768;
	{
		const float weight = Night_tint_weight(palette_luminance(ambient768, day), params.night_tint);
		if (weight > 0.0f) {
			Apply_night_tint(ambient768, weight, tinted);
			ambient_colours = tinted;
		}
	}
	uint8_t capped[768];
	Cap_night_highlights(ambient_colours, day, ambient, params.night_cap, capped);
	ambient_colours = capped;
	// Our night: the remap's ambient row as shown (DAY colours), with 45 %
	// of the ambient palette's own hue.
	const int top_q = std::max(params.level_count - 1, 1);
	const int amb_q = std::clamp(static_cast<int>(std::lround(ambient * static_cast<float>(top_q))), 0, top_q);
	uint8_t   night[768];
	std::memcpy(night, ambient_colours, 768);
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		const int shown = remap[amb_q * 256 + i];
		for (int k = 0; k < 3; k++) {
			night[3 * i + k] = static_cast<uint8_t>(std::lround(
					0.55f * static_cast<float>(day[3 * shown + k]) + 0.45f * static_cast<float>(ambient_colours[3 * i + k])));
		}
	}
	// The water, as the displayed palette shows it (see build_remap).
	uint8_t water[768];
	std::memcpy(water, ambient768, 768);
	Water_night_colours(ambient_colours, day, ambient, water);
	std::memcpy(night + 3 * 0xe0, water + 3 * 0xe0, 3 * 8);
	ambient_colours = night;
	// Stops: black, our night, the CANDLE colours in the pool, DAY.
	float          level[4];
	const uint8_t* colours[4];
	int            count    = 0;
	auto           add_stop = [&](float l, const uint8_t* pal) {
        level[count]   = l;
        colours[count] = pal;
        count++;
	};
	add_stop(0.0f, nullptr);
	add_stop(ambient, ambient_colours);
	const float candle_y = palette_luminance(refs[1], day);
	if (candle_y > ambient + 0.02f && candle_y < 0.98f) {
		add_stop(ambient + std::clamp(pool, 0.05f, 0.95f) * (1.0f - ambient), candle);
	}
	add_stop(1.0f, day);
	const int top = std::max(params.level_count - 1, 1);
	// 6-bit colour to 0..255.
	auto to8 = [](float v) {
		return std::clamp(v * 255.0f / 63.0f, 0.0f, 255.0f);
	};
	for (int q = 0; q < shaded_light_levels; q++) {
		const float l   = std::min(static_cast<float>(q) / static_cast<float>(top), 1.0f);
		int         seg = 0;
		while (seg + 2 < count && l > level[seg + 1]) {
			seg++;
		}
		const float span = level[seg + 1] - level[seg];
		const float t    = span > 1e-6f ? std::clamp((l - level[seg]) / span, 0.0f, 1.0f) : 1.0f;
		for (int i = 0; i < 256; i++) {
			const size_t at = static_cast<size_t>(q) * 256 + i;
			mul[at]         = 0xff808080u;    // 128: unchanged.
			add[at]         = 0xff000000u;
			if (!Shaded_relit_index(i)) {
				continue;
			}
			float c[3];
			for (int k = 0; k < 3; k++) {
				const float lo = colours[seg] ? colours[seg][3 * i + k] : 0.0f;
				const float hi = colours[seg + 1] ? colours[seg + 1][3 * i + k] : 0.0f;
				c[k]           = lo + (hi - lo) * t;
			}
			// Warm mid-ramp, as build_remap: green never below both ends, nor
			// below blue under a warm light, or the middle turns magenta.
			const float lo_g = colours[seg] ? colours[seg][3 * i + 1] : 0.0f;
			const float hi_g = colours[seg + 1] ? colours[seg + 1][3 * i + 1] : 0.0f;
			c[1]             = std::max(c[1], std::min(lo_g, hi_g));
			if (colours[seg + 1] && colours[seg + 1][3 * i] >= colours[seg + 1][3 * i + 2] && c[1] < c[2]) {
				c[1] += (c[2] - c[1]) * 4.0f * t * (1.0f - t);
			}
			if (warmth > 0.0f && seg >= 1 && t > 0.0f) {
				Warm_ramp_green(c, day, i, std::min(3.0f * t, 1.0f));
			}
			uint32_t m = 0xff000000u, a = 0xff000000u;
			for (int k = 0; k < 3; k++) {
				const float want = to8(c[k]);
				// What the scene shows: DAY's colour, or the water's night one.
				const float have = to8(static_cast<float>(Shaded_water_index(i) ? water[3 * i + k] : day[3 * i + k]));
				int         mk, ak;
				if (have < 0.5f) {
					mk = 0;
					ak = static_cast<int>(std::lround(want));
				} else {
					// The multiply only darkens (at most 128, unchanged), so the
					// plain-multiply fallback gives the same; the add brightens.
					mk = std::clamp(static_cast<int>(std::lround(std::min(want / have, 1.0f) * 128.0f)), 0, 128);
					ak = std::clamp(static_cast<int>(std::lround(want - 2.0f * have * static_cast<float>(mk) / 255.0f)), 0, 255);
				}
				m |= static_cast<uint32_t>(mk) << (16 - 8 * k);
				a |= static_cast<uint32_t>(ak) << (16 - 8 * k);
			}
			mul[at] = m;
			add[at] = a;
		}
	}
}

long Shaded_cpu::colour_rows(
		const Shaded_scene_buffers& buf, const Shaded_rect& r, int y0, int y1, const uint8_t* levels, const unsigned char* frame,
		const uint32_t* mul_tab, const uint32_t* add_tab, const uint32_t* tint, int amb_q, const uint8_t* day768,
		const uint8_t* fog_codes, const uint8_t* fog_amt, const uint8_t* fog_lit, const int* fog_rgb, int gw, uint32_t* out_mul,
		uint32_t* out_add, uint8_t* world, const uint8_t* sun, const int* sun_gain, const Lut_core::Table* lut, int lut_strength) {
	// What a texel pair gives over DAY's colour c (0..255) of one channel.
	auto shown = [](uint32_t m, uint32_t a, int sh, int c) {
		return std::min(255, (2 * c * static_cast<int>((m >> sh) & 0xff) + 127) / 255 + static_cast<int>((a >> sh) & 0xff));
	};
	// Default lamp colour, per channel.
	constexpr int def[3] = {0xff, 0xd6, 0xaa};

	// The colour look's results by (texel pair, index): neighbouring pixels mostly repeat a few of them, so a
	// direct-mapped cache of results saves most lookups.  Only used (and filled) with a look.  A result depends on
	// nothing but the texel pair, the index, the table, the strength and DAY's colours, so for a loaded table
	// (nonzero serial) each thread keeps its cache from call to call and from frame to frame, and starts it again
	// when one of those changes.  A hand-made table (serial 0) gets a cache of this call only.
	struct Graded {
		uint32_t m, a, om, oa;
		int      pix;
	};

	constexpr static int graded_slots = 4096;

	struct Grade_keep {
		std::unique_ptr<Graded[]> slots;
		uint64_t                  serial   = 0;
		int                       strength = -1;
		uint64_t                  palette  = 0;
	};

	static thread_local Grade_keep kept;
	std::unique_ptr<Graded[]>      local;
	Graded*                        cache = nullptr;
	if (lut) {
		auto clear = [](Graded* g) {
			for (int k = 0; k < graded_slots; k++) {
				g[k].pix = -1;
			}
		};
		if (lut->serial != 0) {
			uint64_t pal = 1469598103934665603ull;    // FNV-1a over DAY's colours.
			for (int k = 0; k < 768; k++) {
				pal = (pal ^ day768[k]) * 1099511628211ull;
			}
			if (!kept.slots) {
				kept.slots  = std::make_unique<Graded[]>(graded_slots);
				kept.serial = 0;
			}
			if (kept.serial != lut->serial || kept.strength != lut_strength || kept.palette != pal) {
				clear(kept.slots.get());
				kept.serial   = lut->serial;
				kept.strength = lut_strength;
				kept.palette  = pal;
			}
			cache = kept.slots.get();
		} else {
			local = std::make_unique<Graded[]>(graded_slots);
			clear(local.get());
			cache = local.get();
		}
	}
	long graded = 0;
	for (int y = y0; y < y1; y++) {
		const int idx = buf.index(r.x, y);
		const int out = y * gw + r.x;
		for (int n = 0; n < r.w; n++) {
			const int i    = idx + n;
			const int pix  = frame[i];
			const int t    = levels[i] * 256 + pix;
			uint32_t  m    = mul_tab[t];
			uint32_t  a    = add_tab[t];
			world[out + n] = static_cast<uint8_t>(pix);
			if (tint && tint[i] != shaded_default_tint && pix >= 1 && pix <= shaded_last_lit_index && levels[i] > amb_q) {
				// The lamps' share above the night takes their own colour.
				const uint32_t am = mul_tab[amb_q * 256 + pix];
				const uint32_t aa = add_tab[amb_q * 256 + pix];
				uint32_t       nm = 0xff000000u, na = 0xff000000u;
				for (int k = 0; k < 3; k++) {
					const int   sh   = 16 - 8 * k;
					const int   have = day768[3 * pix + k] * 255 / 63;
					const int   lit  = shown(m, a, sh, have);
					const int   base = shown(am, aa, sh, have);
					const float gain = static_cast<float>((tint[i] >> sh) & 0xff) / static_cast<float>(def[k]);
					const float want = std::clamp(static_cast<float>(base) + static_cast<float>(lit - base) * gain, 0.0f, 255.0f);
					int         mk, ak;
					if (have <= 0) {
						mk = 0;
						ak = static_cast<int>(std::lround(want));
					} else {
						mk = std::clamp(
								static_cast<int>(std::lround(std::min(want / static_cast<float>(have), 1.0f) * 128.0f)), 0, 128);
						ak = std::clamp(
								static_cast<int>(
										std::lround(want - 2.0f * static_cast<float>(have) * static_cast<float>(mk) / 255.0f)),
								0, 255);
					}
					nm |= static_cast<uint32_t>(mk) << sh;
					na |= static_cast<uint32_t>(ak) << sh;
				}
				m = nm;
				a = na;
			}
			if (sun_gain && pix >= 1 && pix <= shaded_last_lit_index) {
				// The sun's colour: warm where the sun reaches, cool in its shade, as far as the pixel is in each.
				uint32_t nm = 0xff000000u, na = 0xff000000u;
				for (int k = 0; k < 3; k++) {
					// The texel pair scaled by the gain: the multiply up to its cap (128), the rest of it added.
					const int sh   = 16 - 8 * k;
					const int lit  = sun ? sun[i] : 255;    // No weather pass: all in the sun.
					const int gain = (sun_gain[k] * lit + sun_gain[3 + k] * (255 - lit) + 127) / 255;
					const int mg   = (static_cast<int>((m >> sh) & 0xff) * gain + 128) / 256;
					const int mk   = std::min(mg, 128);
					const int have = day768[3 * pix + k] * 255 / 63;
					const int ak   = std::min(
                            255, (static_cast<int>((a >> sh) & 0xff) * gain + 128) / 256 + (2 * have * (mg - mk) + 127) / 255);
					nm |= static_cast<uint32_t>(mk) << sh;
					na |= static_cast<uint32_t>(ak) << sh;
				}
				m = nm;
				a = na;
			}
			// The fine amount and light (0..255) where there are some; else the
			// 3-bit codes.
			const bool fine = fog_amt && fog_lit;
			const int  fc   = fog_codes && Shaded_relit_index(pix) ? (fine ? fog_amt[i] : fog_codes[i]) : 0;
			if (fc) {
				// Fog in front: lit * (1 - amount) + fog colour * light * amount.
				const int fk = fine ? fc : fc & 7;
				const int fl = fine ? fog_lit[i] : fc >> 3;
				const int fd = fine ? 255 : 8;    // The amount's full scale.
				uint32_t  nm = 0xff000000u, na = 0xff000000u;
				// Lamp light in the fog takes the lamps' colour, as far as the
				// lamps make up the light there.
				const bool lamp  = tint && levels[i] > amb_q;
				const int  share = lamp ? (levels[i] - amb_q) * 256 / levels[i] : 0;
				int        top   = 1;
				if (lamp) {
					for (int k = 0; k < 3; k++) {
						top = std::max(top, static_cast<int>((tint[i] >> (16 - 8 * k)) & 0xff));
					}
				}
				for (int k = 0; k < 3; k++) {
					const int sh   = 16 - 8 * k;
					const int mk   = static_cast<int>((m >> sh) & 0xff) * (fd - fk) / fd;
					int       veil = fog_rgb[k];
					if (lamp) {
						const int gain = static_cast<int>((tint[i] >> sh) & 0xff) * 256 / top;    // 0..256
						const int warm
								= gain * (gain + 256) / 512;    // The lamp's hue, a little sharpened: fog reads warm round a flame.
						veil = veil * (256 - share * (256 - warm) / 256) / 256;
					}
					const int ak = static_cast<int>((a >> sh) & 0xff) * (fd - fk) / fd
								   + (fine ? veil * fl * fk / (255 * 255) : veil * fl * fk / (7 * 8));
					nm |= static_cast<uint32_t>(mk) << sh;
					na |= static_cast<uint32_t>(std::min(ak, 255)) << sh;
				}
				m = nm;
				a = na;
			}
			if (lut && Shaded_relit_index(pix)) {
				// The colour look: what the pixel shows (the texel pair over DAY's colour) goes through the table, and
				// the result is encoded as a texel pair again, as for the lamp colour above.  Other indices are drawn
				// from the displayed palette and stay as they are.
				graded++;
				const uint32_t h    = (m * 0x9e3779b1u) ^ (a * 0x85ebca77u) ^ (static_cast<uint32_t>(pix) * 0xc2b2ae3du);
				Graded&        slot = cache[(h >> 16) & (graded_slots - 1)];
				if (slot.pix != pix || slot.m != m || slot.a != a) {
					int shown_rgb[3], graded_rgb[3], have[3];
					for (int k = 0; k < 3; k++) {
						have[k]      = day768[3 * pix + k] * 255 / 63;
						shown_rgb[k] = shown(m, a, 16 - 8 * k, have[k]);
					}
					Lut_core::Grade(*lut, lut_strength, shown_rgb, graded_rgb);
					uint32_t nm = 0xff000000u, na = 0xff000000u;
					for (int k = 0; k < 3; k++) {
						const float want = static_cast<float>(graded_rgb[k]);
						int         mk, ak;
						if (have[k] <= 0) {
							mk = 0;
							ak = graded_rgb[k];
						} else {
							const auto hv = static_cast<float>(have[k]);
							mk            = std::clamp(static_cast<int>(std::lround(std::min(want / hv, 1.0f) * 128.0f)), 0, 128);
							ak            = std::clamp(
                                    static_cast<int>(std::lround(want - 2.0f * hv * static_cast<float>(mk) / 255.0f)), 0, 255);
						}
						nm |= static_cast<uint32_t>(mk) << (16 - 8 * k);
						na |= static_cast<uint32_t>(ak) << (16 - 8 * k);
					}
					slot = Graded{m, a, nm, na, pix};
				}
				m = slot.om;
				a = slot.oa;
			}
			out_mul[out + n] = m;
			out_add[out + n] = a;
		}
	}
	return graded;
}

void Shaded_cpu::resolve_view(
		const Shaded_scene_buffers& buf, const Shaded_light_params& params, const Shaded_rect& r, const uint8_t* lut,
		unsigned char* frame) {
	for (int y = r.y; y < r.y + r.h; y++) {
		const int idx = buf.index(r.x, y);
		for (int i = idx; i < idx + r.w; i++) {
			frame[i] = lut[view_code(buf, params, i)];
		}
	}
}

Shaded_light* Shaded_light::active = nullptr;

Shaded_light& Shaded_light::get() {
	static Shaded_light instance;
	return instance;
}

Shaded_light::Shaded_light()
		: weather_input(std::make_unique<Shaded_weather_input>()), weather_set(std::make_unique<Shaded_weather_set>()) {
	read_config();
	if (const char* hour = std::getenv("EXULT_SHADED_HOUR"); hour && *hour) {
		pending_hour = std::clamp(std::atoi(hour), 0, 23);
	}
	if (const char* day = std::getenv("EXULT_SHADED_DAY"); day && *day) {
		pending_day = std::max(std::atoi(day), 0);
	}
	if (const char* minute = std::getenv("EXULT_SHADED_MINUTE"); minute && *minute) {
		pending_minute = std::clamp(std::atoi(minute), 0, 59);
	}
	if (const char* tele = std::getenv("EXULT_SHADED_TELEPORT"); tele && *tele) {
		pending_teleport = std::sscanf(tele, "%d,%d,%d", &teleport_to[0], &teleport_to[1], &teleport_to[2]) == 3;
		if (!pending_teleport) {
			std::cout << "SHADED: EXULT_SHADED_TELEPORT wants x,y,z, not " << tele << std::endl;
		}
	}
	if (const char* spawn = std::getenv("EXULT_SHADED_SPAWN"); spawn && *spawn) {
		pending_spawn = std::clamp(std::atoi(spawn), 0, 12);
	}
	if (const char* scr = std::getenv("EXULT_SHADED_DUMP_SCREEN"); scr && *scr) {
		screen_dumps = *scr != '0';
	}
	if (const char* every = std::getenv("EXULT_SHADED_SCREEN_EVERY"); every && *every) {
		screen_every = std::max(std::atoi(every), 0);
	}
	if (const char* dir = std::getenv("EXULT_SHADED_DUMP"); dir && *dir) {
		dump_dir = dir;
		std::error_code ec;
		std::filesystem::create_directories(dump_dir, ec);
		if (ec) {
			std::cout << "SHADED: could not create dump folder " << dump_dir << ": " << ec.message() << std::endl;
			dump_dir.clear();
		} else {
			lighting_on = true;    // Unless EXULT_SHADED_LIGHT=0.
		}
	}
	// EXULT_SHADED_LIGHT=0|1 overrides the option, for comparison runs.
	if (const char* light = std::getenv("EXULT_SHADED_LIGHT"); light && *light) {
		lighting_on = *light != '0';
	}
	const bool        enabled = lighting_on || !dump_dir.empty();
	const char*       at      = std::getenv("EXULT_SHADED_DUMP_AT");
	std::stringstream times(at && *at ? at : "6000");
	std::string       item;
	while (std::getline(times, item, ',')) {
		dump_at.push_back(std::atoi(item.c_str()));
	}
	std::sort(dump_at.begin(), dump_at.end());
	if (const char* view = std::getenv("EXULT_SHADED_VIEW")) {
		for (int v = 0; v < static_cast<int>(Shaded_view::count); v++) {
			if (std::string(view) == view_name(static_cast<Shaded_view>(v))) {
				params.view = v;
			}
		}
		if (std::string(view) == "lit") {    // The lit frame is the normal view.
			params.view = static_cast<int32_t>(Shaded_view::normal);
		}
	}
	if (const char* mount = std::getenv("EXULT_SHADED_WALL_MOUNT"); mount && *mount) {
		wall_mount = *mount != '0';
	}
	// Light pass threads: config or EXULT_SHADED_THREADS, 0 = auto.
	if (const char* thr = std::getenv("EXULT_SHADED_THREADS"); thr && *thr) {
		params.threads = std::max(std::atoi(thr), 0);
	}
	if (params.threads <= 0) {
		params.threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 8);
	}
	// Shadow overrides for comparison and timing runs.
	if (const char* sh = std::getenv("EXULT_SHADED_SHADOWS"); sh && *sh) {
		params.shadows = *sh != '0' ? 1 : 0;
	}
	if (const char* res = std::getenv("EXULT_SHADED_SHADOW_RES"); res && *res) {
		params.shadow_resolution = Shadow_resolution(std::atoi(res));
	}
	if (const char* sl = std::getenv("EXULT_SHADED_SHADOW_LIGHTS"); sl && *sl) {
		params.shadow_lights = std::clamp(std::atoi(sl), 1, 16);
	}
	if (const char* ch = std::getenv("EXULT_SHADED_SHADOW_CHEAP"); ch && *ch) {
		params.shadow_cheap = std::clamp(std::atoi(ch), 0, 64);
	}
	if (const char* cache = std::getenv("EXULT_SHADED_SHADOW_CACHE"); cache && *cache) {
		shadow_cache = *cache != '0';
	}
	if (const char* parts = std::getenv("EXULT_SHADED_SHADOW_PARTS"); parts && *parts) {
		const std::string p(parts);
		shadow_parts
				= p == "screen" ? shaded_shadow_parts_screen : (p == "grid" ? shaded_shadow_parts_grid : shaded_shadow_parts_both);
	}
	if (const char* grid = std::getenv("EXULT_SHADED_SHADOW_GRID"); grid && *grid) {
		shadow_grid_ray = std::string(grid) == "ray";
	}
	// Rounded volume overrides, for the twins (EXULT_SHADED_ROUNDED=0 is the
	// box-only look of the stage 3 renderer).
	if (const char* rnd = std::getenv("EXULT_SHADED_ROUNDED"); rnd && *rnd) {
		params.rounded = *rnd != '0' ? 1 : 0;
	}
	if (const char* seams = std::getenv("EXULT_SHADED_ROOF_SEAMS"); seams && *seams) {
		params.roof_seams = *seams != '0' ? 1 : 0;
	}
	if (const char* cover = std::getenv("EXULT_SHADED_ROOF_COVER"); cover && *cover) {
		params.roof_cover = *cover != '0' ? 1 : 0;
	}
	// Weather overrides, for the twins (EXULT_SHADED_WEATHER=0 is the look
	// without weather lighting); percentages as in the config.
	auto env_percent = [](const char* name, float& value) {
		if (const char* v = std::getenv(name); v && *v) {
			value = static_cast<float>(std::max(std::atoi(v), 0)) / 100.0f;
		}
	};
	auto env_switch = [](const char* name, int32_t& value) {
		if (const char* v = std::getenv(name); v && *v) {
			value = *v != '0' ? 1 : 0;
		}
	};
	env_percent("EXULT_SHADED_NIGHT_TINT", params.night_tint);
	params.night_tint = std::min(params.night_tint, 1.0f);
	env_switch("EXULT_SHADED_WEATHER", params.weather);
	env_percent("EXULT_SHADED_CLOUD_SHADOWS", params.cloud_shadows);
	if (const char* step = std::getenv("EXULT_SHADED_CLOUD_STEP"); step && *step) {
		cloud_step_ms = std::clamp(std::atoi(step), 0, 5000);
	}
	if (const char* cell = std::getenv("EXULT_SHADED_CLOUD_CELL"); cell && *cell) {
		cloud_cell = std::clamp(std::atoi(cell), 0, 32);
	}
	params.cloud_shadows = std::min(params.cloud_shadows, 1.0f);
	env_percent("EXULT_SHADED_OVERCAST_SOFTEN", params.overcast_soften);
	params.overcast_soften = std::min(params.overcast_soften, 1.0f);
	env_percent("EXULT_SHADED_FOG", params.fog_density);
	env_switch("EXULT_SHADED_LIGHTNING_SHADOWS", params.lightning_shadows);
	env_switch("EXULT_SHADED_PRECIPITATION", params.precipitation);
	// Sun overrides (percentages; EXULT_SHADED_SUN=0 is the look without the
	// sun and daylight).
	env_switch("EXULT_SHADED_SUN", params.sun);
	env_percent("EXULT_SHADED_SUN_SHADE", params.sun_shade);
	env_percent("EXULT_SHADED_SUN_INDOOR", params.sun_indoor);
	env_percent("EXULT_SHADED_SUN_FACE", params.sun_face);
	env_percent("EXULT_SHADED_SUN_BEAMS", params.sun_beams);
	if (const char* v = std::getenv("EXULT_SHADED_SUN_REACH"); v && *v) {
		params.day_reach = static_cast<float>(std::clamp(std::atoi(v), 0, 12));
	}
	params.sun_shade  = std::min(params.sun_shade, 1.0f);
	params.sun_indoor = std::min(params.sun_indoor, 1.0f);
	params.sun_face   = std::min(params.sun_face, 1.0f);
	params.sun_beams  = std::min(params.sun_beams, 1.0f);
	if (const char* flash = std::getenv("EXULT_SHADED_DUMP_FLASH"); flash && *flash) {
		flash_dumps_left = std::max(std::atoi(flash), 0);
	}
	if (const char* test = std::getenv("EXULT_SHADED_WEATHER_TEST"); test && *test && *test != '0') {
		weather_test = true;
	}
	const char* tim = std::getenv("EXULT_SHADED_TIMING");
	timing          = tim && *tim && *tim != '0';
	// Light the whole game area afresh after each lit paint and compare.
	const char* ver = std::getenv("EXULT_SHADED_VERIFY");
	verify_on       = ver && *ver && *ver != '0';
	if (verify_on) {
		// A debug check left in the environment makes every lit frame 5 to 45 times slower.
		std::cout << "SHADED: EXULT_SHADED_VERIFY is set: every lit paint is checked against a full relight (debug only, slow)"
				  << std::endl;
	}
	if (const char* reps = std::getenv("EXULT_SHADED_LIGHTBENCH"); reps && *reps) {
		lightbench_reps = std::clamp(std::atoi(reps), 0, 1000);
	}
	if (const char* fast = std::getenv("EXULT_SHADED_FAST"); fast && *fast == '0') {
		fast_paths = false;
	}
	record_on      = enabled;
	params.enabled = enabled ? 1 : 0;
	if (record_on) {
		std::cout << "SHADED: scene record on" << (dump_dir.empty() ? "" : ", dumps in ") << dump_dir << std::endl;
	}
}

Shaded_light::~Shaded_light() {
	if (timing) {
		report_timing();
	}
}

Shaded_backend Shaded_light::backend() {
	switch (static_cast<Shaded_backend>(params.backend)) {
	case Shaded_backend::gpu:
		if (!warned_backend) {
			std::cout << "SHADED: GPU backend not built yet; using CPU" << std::endl;
			warned_backend = true;
		}
		params.backend = static_cast<int32_t>(Shaded_backend::cpu);
		break;
	case Shaded_backend::cpu:
		break;
	}
	return Shaded_backend::cpu;
}

const char* Shaded_light::view_name(Shaded_view view) {
	switch (view) {
	case Shaded_view::height:
		return "height";
	case Shaded_view::facing:
		return "facing";
	case Shaded_view::object_id:
		return "id";
	case Shaded_view::light:
		return "light";
	case Shaded_view::unlit:
		return "unlit";
	case Shaded_view::shadow:
		return "shadow";
	case Shaded_view::normals:
		return "normals";
	case Shaded_view::weather:
		return "weather";
	case Shaded_view::normal:
	case Shaded_view::count:
		break;
	}
	return "normal";
}

Shaded_view Shaded_light::cycle_view() {
	if (!record_on) {
		return Shaded_view::normal;
	}
	params.view = (params.view + 1) % static_cast<int>(Shaded_view::count);
	return static_cast<Shaded_view>(params.view);
}

/*
 *  Read config/video/shaded_light/...; percentages become fractions.
 */

void Shaded_light::read_config() {
	if (!config) {
		return;
	}
	const std::string base = "config/video/shaded_light/";
	bool              enabled;
	bool              old_enabled;    // Stage 1 form: config/video/shaded_light = yes.
	config->value(base + "enabled", enabled, false);
	config->value("config/video/shaded_light", old_enabled, false);
	lighting_on = enabled || old_enabled;
	int threads;
	config->value(base + "threads", threads, 0);
	params.threads = std::max(threads, 0);    // 0 = auto, resolved later.
	read_sliders();
}

/*
 *  The sliders and shadow settings of config/video/shaded_light/...
 */

void Shaded_light::read_sliders() {
	if (!config) {
		return;
	}
	const std::string base    = "config/video/shaded_light/";
	auto              percent = [&](const char* key, int def) {
        int value;
        config->value(base + key, value, def);
        return static_cast<float>(std::max(value, 0)) / 100.0f;
	};
	params.brightness   = percent("brightness", 100);
	params.radius_scale = percent("radius", 100);
	params.ambient      = percent("ambient", 100);
	params.softness     = std::max(percent("softness", 100), 0.01f);
	params.facing_min   = std::min(percent("facing", 50), 1.0f);
	bool dither;
	config->value(base + "dither", dither, true);
	params.dither = dither ? 1 : 0;
	bool shadows;
	config->value(base + "shadows", shadows, true);
	params.shadows         = shadows ? 1 : 0;
	params.shadow_strength = std::min(percent("shadow_strength", 100), 1.0f);
	params.shadow_softness = percent("shadow_softness", 100);
	shadow_strength_config = params.shadow_strength;
	shadow_softness_config = params.shadow_softness;
	int shadow_lights;
	config->value(base + "shadow_lights", shadow_lights, 4);
	params.shadow_lights = std::clamp(shadow_lights, 1, 16);
	int shadow_cheap;
	config->value(base + "shadow_cheap", shadow_cheap, 8);
	params.shadow_cheap = std::clamp(shadow_cheap, 0, 64);
	int resolution;
	config->value(base + "shadow_resolution", resolution, 2);
	params.shadow_resolution = Shadow_resolution(resolution);
	bool rounded;
	config->value(base + "rounded", rounded, true);
	params.rounded = rounded ? 1 : 0;
	bool roof_seams;
	config->value(base + "roof_seams", roof_seams, true);
	params.roof_seams = roof_seams ? 1 : 0;
	bool roof_cover;
	config->value(base + "roof_cover", roof_cover, true);
	params.roof_cover = roof_cover ? 1 : 0;
	params.night_tint = std::min(percent("night_tint", 0), 1.0f);
	// Full colour: the light drawn as a multiply and an add over the scene
	// (needs a renderer; the 8-bit remap shows it otherwise).
	config->value(base + "colour", colour_option, true);
	config->value("config/video/relit/enabled", relit_option, false);
	colour_pool   = std::clamp(percent("colour_pool", 55), 0.05f, 0.95f);
	colour_warmth = std::clamp(percent("colour_warmth", 50), 0.0f, 1.0f);
	if (const char* warm = std::getenv("EXULT_SHADED_WARMTH"); warm && *warm) {
		colour_warmth = std::clamp(static_cast<float>(std::atoi(warm)) / 100.0f, 0.0f, 1.0f);
	}
	if (const char* col = std::getenv("EXULT_SHADED_COLOUR"); col && *col) {
		colour_env = std::string(col) == "force" ? 2 : (*col != '0' ? 1 : 0);
	}
	// Weather.
	bool weather;
	config->value(base + "weather/enabled", weather, true);
	params.weather         = weather ? 1 : 0;
	params.cloud_shadows   = std::min(percent("weather/cloud_shadows", 40), 1.0f);
	params.overcast_soften = std::min(percent("weather/overcast_soften", 50), 1.0f);
	params.fog_density     = percent("weather/fog", 100);
	params.fog_scatter     = percent("weather/fog_scatter", 100);
	params.fog_variation   = std::min(percent("weather/fog_variation", 25), 1.0f);
	params.fog_depth       = std::min(percent("weather/fog_depth", 35), 1.0f);
	params.fog_halo        = std::min(percent("weather/fog_halo", 40), 2.0f);
	params.fog_near        = std::min(percent("weather/fog_near", 30), 1.0f);
	params.night_cap       = std::min(percent("night_cap", 100), 1.0f);
	fog_drift_speed        = std::min(percent("weather/fog_drift", 100), 4.0f) * 0.2f;
	int value;
	config->value(base + "weather/cloud_softness", value, 6);
	params.cloud_softness = static_cast<float>(std::clamp(value, 0, 32));
	// The coarse cloud cover map: off (the per-pixel cover) or coarse, with
	// the grid spacing in world pixels (read at start-up).
	std::string cloud_map_mode;
	config->value(base + "weather/cloud_map", cloud_map_mode, "off");
	config->value(base + "weather/cloud_cell", value, 4);
	if (const char* env = std::getenv("EXULT_SHADED_CLOUD_CELL"); !env || !*env) {
		cloud_cell = cloud_map_mode == "coarse" ? std::clamp(value, 1, 32) : 0;
	}
	config->value(base + "weather/fog_height", value, 4);
	params.fog_height = static_cast<float>(std::clamp(value, 1, 16));
	config->value(base + "weather/fog_distance", value, 6);
	params.fog_distance = static_cast<float>(std::clamp(value, 1, 64));
	config->value(base + "weather/fog_fade", value, 3);
	params.fog_fade = static_cast<float>(std::clamp(value, 0, 16));
	bool lightning_shadows;
	config->value(base + "weather/lightning_shadows", lightning_shadows, true);
	params.lightning_shadows = lightning_shadows ? 1 : 0;
	bool precipitation;
	config->value(base + "weather/precipitation", precipitation, true);
	params.precipitation = precipitation ? 1 : 0;
	// Sun and daylight.
	bool sun;
	config->value(base + "sun/enabled", sun, true);
	params.sun        = sun ? 1 : 0;
	params.sun_shade  = std::min(percent("sun/shade", 22), 1.0f);
	params.sun_indoor = std::min(percent("sun/indoor", 18), 1.0f);
	params.sun_face   = std::min(percent("sun/face", 50), 1.0f);
	params.sun_beams  = std::min(percent("sun/beams", 100), 1.0f);
	sun_soft_config   = 0.5f * percent("sun/softness", 100);
	params.sun_soft   = sun_soft_config;
	config->value(base + "sun/reach", value, 5);
	params.day_reach = static_cast<float>(std::clamp(value, 0, 12));
}

void Shaded_light::reload_sliders() {
	moons_loaded           = false;    // The moon options are read again at the next paint.
	const int   old_cover  = params.roof_cover;
	const bool  old_colour = colour_option;
	const bool  old_relit  = relit_option;
	const float old_warm   = colour_warmth;
	const int   old_cell   = cloud_cell;
	read_sliders();
	if (old_cover != params.roof_cover || old_colour != colour_option || old_relit != relit_option || old_warm != colour_warmth
		|| old_cell != cloud_cell) {
		need_full = true;    // These are not in slider_values(): paint everything again.
	}
	if (!lighting_on) {
		return;
	}
	// A new ambient slider needs the remap built again, which happens when
	// the palette is shown; the other sliders force a full paint through
	// lit_sliders.
	Game_window* gwin = Game_window::get_instance();
	Palette*     pal  = gwin->get_pal();
	if (pal && !pal->is_faded_out()) {
		pal->apply(false);
	}
	gwin->set_all_dirty();
}

/*
 *  Headless debug hooks, once each.  The flags are cleared first, as both
 *  can paint again from inside.
 */

void Shaded_light::run_debug_hooks() {
	Game_window* gwin = Game_window::get_instance();
	if (pending_hour >= 0) {
		const int hour    = pending_hour;
		pending_hour      = -1;
		Game_clock* clock = gwin->get_clock();
		if (pending_day >= 0) {
			clock->set_day(pending_day);    // Test only: the moons' phases follow the day.
			pending_day = -1;
		}
		clock->set_hour(hour);
		clock->set_minute(pending_minute);
		clock->set_ticks(0);
		clock->reset_palette();
		gwin->set_all_dirty();
		std::cout << "SHADED: hour set to " << hour << std::endl;
	}
	if (pending_teleport) {
		pending_teleport = false;
		gwin->teleport_party(Tile_coord(teleport_to[0], teleport_to[1], teleport_to[2]));
		std::cout << "SHADED: teleported to " << teleport_to[0] << "," << teleport_to[1] << "," << teleport_to[2] << std::endl;
	}
	if (pending_spawn > 0) {    // Test only (EXULT_SHADED_SPAWN=n): n shape-528 hostiles beside the Avatar, fighting.
		const Tile_coord av = gwin->get_main_actor()->get_tile();
		for (int i = 0; i < pending_spawn; i++) {
			const Tile_coord at(av.tx + 5 + (i % 3) * 2, av.ty - 2 + (i / 3) * 2, av.tz);
			Monster_actor::create(528, at, Schedule::combat, Actor::evil, true, true);
		}
		gwin->set_all_dirty();
		std::cout << "SHADED: spawned " << pending_spawn << " hostiles"
				  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
		pending_spawn = 0;
	}
}

/*
 *  Read shaded_light.txt (bundled, then the patch folder's) when the game
 *  or mod has changed.  Without a file only the formula is used.
 */

void Shaded_light::load_table() {
	const Exult_Game  game = Game::get_game_type();
	const std::string key  = Game_key();
	if (table_loaded && key == table_game) {
		return;
	}
	table_loaded = true;
	table_game   = key;
	silhouettes.clear();    // Shape frames may be other ones now.
	light_table.clear();
	glow_table.clear();
	glow_shapes.clear();
	hidden_shapes.clear();
	volume_table.clear();
	for (int kind = 0; kind < shaded_magic_kinds; kind++) {
		magic_table[kind] = Shaded_default_magic(kind);    // As without a magic section.
	}
	int resource = -1;
	if (game == BLACK_GATE) {
		resource = EXULT_BG_FLX_SHADED_LIGHT_TXT;
	} else if (game == SERPENT_ISLE) {
		resource = EXULT_SI_FLX_SHADED_LIGHT_TXT;
	}
	std::array<std::string_view, 4> sections{"lights", "volumes", "magic", "glows"};
	std::array                      readers = make_unique_array<Base_reader>(
            std::make_unique<Shaded_light_reader>(light_table), std::make_unique<Shaded_volume_reader>(volume_table),
            std::make_unique<Shaded_magic_reader>(magic_table), std::make_unique<Shaded_light_reader>(glow_table, true));
	static_assert(sections.size() == readers.size());
	try {
		Read_text_data_file("shaded_light", readers, sections, false, game, resource);
	} catch (const file_open_exception& e) {
		std::cout << "SHADED: no light table (" << e.what() << "), using the default formula" << std::endl;
	}
	table_radius = 0;
	for (const auto& [id, entry] : light_table) {
		table_radius = std::max(table_radius, entry.radius);
	}
	for (const Shaded_light_entry& entry : magic_table) {
		table_radius = std::max(table_radius, entry.radius);
	}
	for (const auto& [id, entry] : glow_table) {
		table_radius = std::max(table_radius, entry.radius == shaded_light_inherit ? Shaded_default_glow().radius : entry.radius);
		if (id.first >= 0) {
			glow_shapes.resize(std::max(glow_shapes.size(), static_cast<size_t>(id.first) + 1), 0);
			glow_shapes[static_cast<size_t>(id.first)] = 1;
		}
	}
	for (const auto* rows : {&light_table, &glow_table}) {
		for (const auto& [id, entry] : *rows) {
			if (id.first >= 0 && entry.flags != shaded_light_inherit && (entry.flags & shaded_row_hidden)) {
				hidden_shapes.resize(std::max(hidden_shapes.size(), static_cast<size_t>(id.first) + 1), 0);
				hidden_shapes[static_cast<size_t>(id.first)] = 1;
			}
		}
	}
	std::cout << "SHADED: light table has " << light_table.size() << " rows" << std::endl;
	std::cout << "SHADED: glow rows " << glow_table.size() << std::endl;
	if (const char* audit = std::getenv("EXULT_SHADED_TABLE_AUDIT"); audit && *audit) {
		// Each row as the game resolves it for the light_data brightness of
		// its shape and frame, and the formula for that brightness.
		Shapes_vga_file& shapes = Shape_manager::get_instance()->get_shapes();
		for (const auto& [id, entry] : light_table) {
			const int         frames = shapes.get_num_frames(id.first);
			const int         frame  = id.second < 0 ? 0 : id.second;
			const Shape_info& info   = shapes.get_info(id.first);
			int               b      = info.get_object_light(frame);
			if (id.second < 0) {
				// A wildcard row: the brightness of every frame it covers.
				for (int f = 0; f < std::max(frames, 1); f++) {
					if (light_table.count(std::make_pair(id.first, f & 31)) == 0) {
						const int fb = info.get_object_light(f);
						if (fb != b) {
							b = b > 0 ? -2 : fb;    // -2: frames differ.
						}
					}
				}
			}
			auto out = [](int v) {
				return v == shaded_light_inherit ? std::string() : std::to_string(v);
			};
			std::cout << "SHADED-TABLE: " << id.first << "/" << id.second << " b " << b << " row " << out(entry.radius) << "/"
					  << out(entry.brightness) << "/" << out(entry.red) << "/" << out(entry.green) << "/" << out(entry.blue) << "/"
					  << out(entry.height) << "/" << out(entry.flags) << std::endl;
		}
	}
	std::cout << "SHADED: magic light rows " << shaded_magic_kinds << " (radius " << magic_table[0].radius << " and "
			  << magic_table[1].radius << " tiles)" << std::endl;
	std::cout << "SHADED: volume rows " << volume_table.size() << " (rounded " << (params.rounded ? "on" : "off") << ", roof seams "
			  << (params.rounded && params.roof_seams ? "on" : "off") << ")" << std::endl;
}

/*
 *  The volume an object's pixels get: its exact (shape, frame & 31) row,
 *  then its (shape, -1) row, else figure for actors and box for the rest.
 *  Always box with rounded volumes off.
 */

Shaded_volume Shaded_light::volume_for(const Game_object& obj) const {
	if (!params.rounded) {
		return Shaded_volume::box;
	}
	const int shape = obj.get_shapenum();
	auto      it    = volume_table.find(std::make_pair(shape, obj.get_framenum() & 31));
	if (it == volume_table.end()) {
		it = volume_table.find(std::make_pair(shape, -1));
	}
	if (it != volume_table.end()) {
		return static_cast<Shaded_volume>(it->second);
	}
	return obj.as_actor() ? Shaded_volume::figure : Shaded_volume::box;
}

/*
 *  The row for a light: exact (shape, frame & 31), then (shape, -1), else
 *  the formula from its light_data brightness; a row's blank fields come
 *  from the formula too.
 */

Shaded_light_entry Shaded_light::find_row(int shape, int frame, int brightness, Shaded_light_row& row) const {
	auto it = light_table.find(std::make_pair(shape, frame & 31));
	if (it != light_table.end()) {
		row = Shaded_light_row::exact;
		return Shaded_resolve_light(it->second, brightness);
	}
	it = light_table.find(std::make_pair(shape, -1));
	if (it != light_table.end()) {
		row = Shaded_light_row::wildcard;
		return Shaded_resolve_light(it->second, brightness);
	}
	row = Shaded_light_row::formula;
	return Shaded_default_light(brightness);
}

/*
 *  A lights or glows row for the shape and frame (exact, then frame -1)
 *  sets shaded_row_hidden.
 */
bool Shaded_light::hidden_row(int shape, int frame) const {
	for (const auto* rows : {&light_table, &glow_table}) {
		auto it = rows->find(std::make_pair(shape, frame & 31));
		if (it == rows->end()) {
			it = rows->find(std::make_pair(shape, -1));
		}
		if (it != rows->end()) {
			return it->second.flags != shaded_light_inherit && (it->second.flags & shaded_row_hidden) != 0;
		}
	}
	return false;
}

bool Shaded_light::hides(const Game_object& obj) const {
	const int shape = obj.get_shapenum();
	return lit_active && shape >= 0 && static_cast<size_t>(shape) < hidden_shapes.size()
		   && hidden_shapes[static_cast<size_t>(shape)] && hidden_row(shape, obj.get_framenum());
}

/*
 *  The glow row of an object that is not a light source: exact (shape,
 *  frame & 31), then (shape, -1); blank fields from Shaded_default_glow.
 */
bool Shaded_light::find_glow(int shape, int frame, Shaded_light_entry& entry, Shaded_light_row& row) const {
	if (shape < 0 || static_cast<size_t>(shape) >= glow_shapes.size() || !glow_shapes[static_cast<size_t>(shape)]) {
		return false;
	}
	auto it = glow_table.find(std::make_pair(shape, frame & 31));
	row     = Shaded_light_row::exact;
	if (it == glow_table.end()) {
		it  = glow_table.find(std::make_pair(shape, -1));
		row = Shaded_light_row::wildcard;
	}
	if (it == glow_table.end()) {
		return false;
	}
	entry = Shaded_resolve_light(it->second, Shaded_default_glow());
	return true;
}

/*
 *  Add a light from source (the light object) placed on owner (the same
 *  object, or the party member carrying it).
 */

void Shaded_light::add_light(
		const Game_object& source, const Game_object& owner, const Shaded_light_entry& entry, Shaded_light_row row, bool carried) {
	if (lights.size() >= static_cast<size_t>(shaded_max_lights)) {
		if (!warned_lights) {
			warned_lights = true;
			std::cout << "SHADED: over " << shaded_max_lights << " lights in view, the rest are left out" << std::endl;
		}
		return;
	}
	Game_window* gwin = Game_window::get_instance();
	int          ox, oy;
	gwin->get_shape_location(&owner, ox, oy);
	const Tile_coord  t     = owner.get_tile();
	const Shape_info& info  = owner.get_info();
	const int         frame = owner.get_framenum();
	// (ox, oy) is the pixel up and left of the box's SE bottom corner, with
	// the smooth-scroll and barge offsets the painter used; undoing
	// Get_shape_location gives the corner exactly (tile tx + 1, ty + 1).
	const float lift_px  = static_cast<float>(t.tz) * params.pixels_per_lift;
	const float corner_x = static_cast<float>(gwin->get_scrolltx())
						   + (static_cast<float>(ox + gwin->get_scrolltx_lo() + 1) + lift_px) / params.pixels_per_tile;
	const float corner_y = static_cast<float>(gwin->get_scrollty())
						   + (static_cast<float>(oy + gwin->get_scrollty_lo() + 1) + lift_px) / params.pixels_per_tile;
	const auto          tiles  = static_cast<float>(c_num_tiles);
	const auto          ztiles = static_cast<float>(info.get_3d_height());
	Shaded_light_record rec;
	rec.x = std::fmod(corner_x - static_cast<float>(info.get_3d_xtiles(frame)) * 0.5f + tiles, tiles);
	rec.y = std::fmod(corner_y - static_cast<float>(info.get_3d_ytiles(frame)) * 0.5f + tiles, tiles);
	if (carried) {    // About hand height.
		rec.z = static_cast<float>(t.tz) + 0.75f * ztiles;
	} else {
		rec.z = static_cast<float>(t.tz) + (entry.height >= 0 ? static_cast<float>(entry.height) : ztiles);
	}
	rec.radius    = static_cast<float>(entry.radius);
	rec.red       = static_cast<float>(entry.red) / 255.0f;
	rec.green     = static_cast<float>(entry.green) / 255.0f;
	rec.blue      = static_cast<float>(entry.blue) / 255.0f;
	rec.intensity = static_cast<float>(entry.brightness) / 100.0f;
	rec.flags = (entry.flags & (shaded_light_area | shaded_light_off)) | ((entry.flags & shaded_row_glow) ? shaded_light_glow : 0)
				| ((entry.flags & shaded_row_soft) ? shaded_light_soft : 0) | (carried ? shaded_light_carried : 0);
	rec.object_id = shaded_id_none;    // Resolved once the paint has recorded it.
	rec.shape     = source.get_shapenum();
	rec.frame     = source.get_framenum();
	lights.push_back(rec);
	light_objects.push_back(&owner);
	light_sources.push_back(&source);
	light_rows.push_back(row);
}

/*
 *  The objects drawn over each carried light's bearer, which that light
 *  does not light (light_covers).  Where a mountain's art is drawn over a
 *  figure at its foot, the art's pixels are recorded on the mountain's 3D
 *  box, whose faces turn towards the bearer: the bearer's light lit the art
 *  in front of it as if from in front, a pale wedge with the box's edges.
 *  What is drawn over the bearer is between it and the viewer, so the face
 *  shown is turned away from its light.  An object counts when its pixels
 *  are recorded over the bearer's figure (it was painted after the bearer:
 *  Game_object::lt can say otherwise for a mountain, whose box is not its
 *  art) and its top is above the light; a bush or a fence in front, lower
 *  than the light, still takes it on its top.  The ground and objects
 *  beside the bearer are lit as before.  Fixed lights, and people drawn over
 *  the bearer, are left alone.
 */
void Shaded_light::find_covers() {
	light_covers.assign(lights.size() * shaded_light_covers, shaded_id_none);
	uint64_t     hash  = 14695981039346656037ull;
	Game_window* gwin  = Game_window::get_instance();
	Game_map*    map   = gwin->get_map();
	const auto   count = static_cast<int>(std::min(buffers.objects.size(), object_owners.size()));
	// The object an id was recorded for, if it is still in its chunk (an id
	// read from the record can be from an earlier paint).
	auto object_of = [&](int id) -> Game_object* {
		const Shaded_object_record& rec   = buffers.objects[static_cast<size_t>(id) - 1];
		const Game_object*          owner = object_owners[static_cast<size_t>(id) - 1];
		Map_chunk*                  chunk = map->get_chunk_unsafe(rec.tx / c_tiles_per_chunk, rec.ty / c_tiles_per_chunk);
		if (!chunk || !owner) {
			return nullptr;
		}
		Object_iterator next(chunk->get_objects());
		while (Game_object* obj = next.get_next()) {
			if (obj == owner) {
				return obj;
			}
		}
		return nullptr;
	};
	const Shaded_rect bounds = buffers.bounds();
	for (size_t i = 0; i < lights.size(); i++) {
		const Shaded_light_record& l = lights[i];
		if (!(l.flags & shaded_light_carried) || !light_objects[i]) {
			continue;
		}
		auto*              bearer = const_cast<Game_object*>(light_objects[i]);
		const Shape_frame* frame  = bearer->get_shape();
		if (!frame) {
			continue;
		}
		int ox, oy;
		gwin->get_shape_location(bearer, ox, oy);
		const Shaded_rect art = Intersect(
				Shaded_rect{ox - frame->get_xleft(), oy - frame->get_yabove(), frame->get_width(), frame->get_height()}, bounds);
		uint16_t*        out = light_covers.data() + i * shaded_light_covers;
		int              n   = 0;
		std::vector<int> seen;
		for (int y = art.y; y < art.y + art.h && n < shaded_light_covers; y++) {
			for (int x = art.x; x < art.x + art.w && n < shaded_light_covers; x++) {
				if (!frame->has_point(x - ox, y - oy)) {
					continue;    // Not the bearer's figure.
				}
				const int id = buffers.object_ids[buffers.index(x, y)];
				if (id == shaded_id_none || id == shaded_id_overflow || id > count || id == l.object_id
					|| std::find(seen.begin(), seen.end(), id) != seen.end()) {
					continue;
				}
				seen.push_back(id);
				Game_object* obj = object_of(id);
				// Taller than the light: what it shows of itself faces away.
				const Shaded_object_record& rec = buffers.objects[static_cast<size_t>(id) - 1];
				if (obj && obj != bearer && !obj->as_actor() && static_cast<float>(rec.tz + rec.ztiles) > l.z) {
					out[n++] = static_cast<uint16_t>(id);
					Hash_add(hash, static_cast<int32_t>(i));
					Hash_add(hash, id);
				}
			}
		}
	}
	covers_hash = hash;
}

/*
 *  The lights of this paint: lights in the chunks on screen and as far
 *  around as the largest radius reaches, then the party's carried lights.
 */

void Shaded_light::gather_lights() {
	Game_window* gwin = Game_window::get_instance();
	Game_map*    map  = gwin->get_map();
	lights.clear();
	light_objects.clear();
	light_sources.clear();
	light_rows.clear();
	const float max_radius = static_cast<float>(std::max(table_radius, Shaded_default_light(8).radius)) * params.radius_scale;
	const int   reach      = std::min(static_cast<int>(std::ceil(max_radius)), 32);
	const int   margin     = (reach + c_tiles_per_chunk - 1) / c_tiles_per_chunk;
	// Chunks as Game_render::paint_map walks them, widened by margin.
	auto range = [margin](int scroll, int pixels, int& start, int& count) {
		start          = (scroll - 1 + c_num_tiles) / c_tiles_per_chunk - c_num_chunks - margin;
		const int stop = 2 + (scroll + (pixels + c_tilesize - 2) / c_tilesize + c_tiles_per_chunk / 2) / c_tiles_per_chunk + margin;
		count          = std::min(stop - start, c_num_chunks);
	};
	int start_x, count_x, start_y, count_y;
	range(gwin->get_scrolltx(), gwin->get_width(), start_x, count_x);
	range(gwin->get_scrollty(), gwin->get_height(), start_y, count_y);
	auto wrap = [](int c) {
		return ((c % c_num_chunks) + c_num_chunks) % c_num_chunks;
	};
	const bool dungeon   = gwin->is_in_dungeon() != 0;
	const int  skip_lift = gwin->get_render_skip_lift();
	for (int j = 0; j < count_y; j++) {
		for (int i = 0; i < count_x; i++) {
			// Never creates chunks: one not yet read has no lights.
			const Map_chunk* chunk = map->get_chunk_unsafe(wrap(start_x + i), wrap(start_y + j));
			if (!chunk) {
				continue;
			}
			const auto& set = dungeon ? chunk->get_dungeon_lights() : chunk->get_non_dungeon_lights();
			for (const Game_object* obj : set) {
				const int frame = obj->get_framenum();
				const int b     = obj->get_info().get_object_light(frame);
				if (b <= 0 || obj->get_lift() >= skip_lift) {
					continue;
				}
				Shaded_light_row         row;
				const Shaded_light_entry entry = find_row(obj->get_shapenum(), frame, b, row);
				if (!(entry.flags & shaded_light_off)) {
					add_light(*obj, *obj, entry, row, false);
				}
			}
		}
	}
	// Glows: objects with a row in the glows section that the game does not
	// count as light sources (those are in the lists above, and keep their
	// lights row).  Found by shape, in the chunks as the lists were.
	if (!glow_shapes.empty()) {
		for (int j = 0; j < count_y; j++) {
			for (int i = 0; i < count_x; i++) {
				Map_chunk* chunk = map->get_chunk_unsafe(wrap(start_x + i), wrap(start_y + j));
				if (!chunk) {
					continue;
				}
				const bool      dungeons = chunk->has_dungeon();
				Object_iterator next(chunk->get_objects());
				while (Game_object* obj = next.get_next()) {
					const int shape = obj->get_shapenum();
					if (shape < 0 || static_cast<size_t>(shape) >= glow_shapes.size() || !glow_shapes[static_cast<size_t>(shape)]
						|| obj->get_lift() >= skip_lift) {
						continue;
					}
					const int frame = obj->get_framenum();
					if (obj->get_info().get_object_light(frame) > 0
						|| (dungeons && chunk->is_dungeon(obj->get_tx(), obj->get_ty()) != 0) != dungeon) {
						continue;
					}
					Shaded_light_entry entry;
					Shaded_light_row   row;
					if (find_glow(shape, frame, entry, row) && !(entry.flags & shaded_light_off)) {
						add_light(*obj, *obj, entry, row, false);
					}
				}
			}
		}
	}
	// Carried lights: each readied light Actor::refigure_gear counts, at
	// the bearer; a formula light if none is found.
	static const Ready_type_Exult spots[]
			= {head, belt, lhand, lfinger, legs, feet, rfinger, rhand, torso, amulet, earrings, cloak, gloves};
	Actor*    party[9];
	const int count = gwin->get_party(party, 1);
	for (int p = 0; p < count; p++) {
		const Actor* actor = party[p];
		if (!actor || actor->get_light_source() <= 0 || actor->get_lift() >= skip_lift) {
			continue;
		}
		bool found = false;
		for (const auto spot : spots) {
			const Game_object* worn = actor->get_readied(spot);
			if (!worn) {
				continue;
			}
			const Shape_info& info  = worn->get_info();
			const int         rdy   = info.get_ready_type();
			const int         frame = worn->get_framenum();
			const int         b     = info.get_object_light(frame);
			if (!info.is_light_source() || b <= 0 || (spot == belt && (rdy == lhand || rdy == rhand || rdy == both_hands))) {
				continue;
			}
			found = true;
			Shaded_light_row         row;
			const Shaded_light_entry entry = find_row(worn->get_shapenum(), frame, b, row);
			if (!(entry.flags & shaded_light_off)) {
				add_light(*worn, *actor, entry, row, true);
			}
		}
		if (!found) {
			add_light(*actor, *actor, Shaded_default_light(actor->get_light_source()), Shaded_light_row::formula, true);
		}
	}
	// The light spells: a light at the Avatar instead of the spell palette
	// (the clock keeps its ambient).  Great Light over Light, one light only;
	// it is carried, so it sits at hand height and the shadows block it.
	const Actor* avatar = gwin->get_main_actor();
	const int    tier   = gwin->get_special_light_tier();
	if (avatar && tier > 0 && avatar->get_lift() < skip_lift) {
		const Shaded_light_entry& entry = magic_table[tier - 1];
		if (!(entry.flags & shaded_light_off)) {
			add_light(*avatar, *avatar, entry, Shaded_light_row::formula, true);
		}
	}
	// A light mounted on a wall that stands in its own tile (Exult puts the
	// lights of east and south facing walls there; the north and west ones sit
	// in the room's tile) would trace from inside the solid wall cell: the grid
	// then lets it through to the outside and sees the room only through a slot.
	// Such a light is moved just out of the wall on the open side.
	if (wall_mount) {
		if (Shaded_grid* grid = Shaded_grid::active) {
			grid->sync();
			const Shaded_grid_volume& vol = grid->get_volume();
			for (Shaded_light_record& rec : lights) {
				if (vol.size_x <= 0 || (rec.flags & (shaded_light_carried | shaded_light_glow))) {
					continue;
				}
				Shaded_cpu::mount_on_open_side(vol, rec);
			}
		}
	}
	// A light under a roof that is drawn does not light the roof from
	// outside (the roof pixels are those of its own building).  The grid's
	// sky map holds 1 + the lift of the highest cover; the cover is drawn
	// while it lies under the render skip lift (a party inside a building
	// does not draw its roof).
	if (Shaded_grid* grid = params.roof_cover ? Shaded_grid::active : nullptr) {
		grid->sync();
		const Shaded_grid_volume& vol = grid->get_volume();
		for (Shaded_light_record& rec : lights) {
			int lx = 0;
			int ly = 0;
			if (vol.size_x > 0 && vol.local(static_cast<int>(rec.x), static_cast<int>(rec.y), lx, ly)) {
				const int sky = vol.sky[static_cast<size_t>(ly) * static_cast<size_t>(vol.size_x) + static_cast<size_t>(lx)];
				if (sky > 0 && rec.z < static_cast<float>(sky) && sky - 1 < skip_lift) {
					rec.flags |= shaded_light_covered;
				}
			}
		}
	}
	// By day the lamps in the open, and those under a roof that is drawn,
	// give no light (the sun's pass lights them off).  Lamps indoors with
	// the roof hidden, and carried lights, stay.  It also leaves them out
	// of the shadow pass, which is most of what daylight costs otherwise.
	if (params.sun_active && params.sun_fade >= 0.9f) {
		if (Shaded_grid* grid = Shaded_grid::active) {
			grid->sync();
			const Shaded_grid_volume& vol  = grid->get_volume();
			size_t                    kept = 0;
			for (size_t i = 0; i < lights.size(); i++) {
				const Shaded_light_record& rec  = lights[i];
				bool                       keep = (rec.flags & shaded_light_carried) != 0;
				int                        lx   = 0;
				int                        ly   = 0;
				if (!keep && vol.size_x > 0 && vol.local(static_cast<int>(rec.x), static_cast<int>(rec.y), lx, ly)) {
					const int sky = vol.sky[static_cast<size_t>(ly) * static_cast<size_t>(vol.size_x) + static_cast<size_t>(lx)];
					keep          = sky > 0 && rec.z < static_cast<float>(sky) && sky - 1 >= skip_lift;
				}
				if (keep) {
					lights[kept]        = lights[i];
					light_objects[kept] = light_objects[i];
					light_sources[kept] = light_sources[i];
					light_rows[kept]    = light_rows[i];
					kept++;
				}
			}
			lights.resize(kept);
			light_objects.resize(kept);
			light_sources.resize(kept);
			light_rows.resize(kept);
		}
	}
	// Hash of what the lighting depends on, positions to 1/16 tile.
	uint64_t hash = 14695981039346656037ull;
	for (const Shaded_light_record& rec : lights) {
		Hash_add(hash, static_cast<int32_t>(std::lround(rec.x * 16.0f)));
		Hash_add(hash, static_cast<int32_t>(std::lround(rec.y * 16.0f)));
		Hash_add(hash, static_cast<int32_t>(std::lround(rec.z * 16.0f)));
		Hash_add(hash, static_cast<int32_t>(std::lround(rec.radius * 16.0f)));
		Hash_add(hash, static_cast<int32_t>(std::lround(rec.intensity * 256.0f)));
		Hash_add(hash, rec.flags);
	}
	Hash_add(hash, static_cast<int32_t>(lights.size()));
	light_hash = hash;
}

/*
 *  The sliders a lit frame depends on, stage 3's first, then the weather's.
 */

std::array<float, 48> Shaded_light::slider_values() const {
	return {params.ambient,
			params.brightness,
			params.radius_scale,
			params.softness,
			static_cast<float>(params.shadows),
			params.shadow_strength,
			params.shadow_softness,
			static_cast<float>(params.shadow_lights),
			static_cast<float>(params.shadow_cheap),
			static_cast<float>(params.shadow_resolution),
			static_cast<float>(params.rounded),
			static_cast<float>(params.roof_seams),
			static_cast<float>(params.weather),
			params.cloud_shadows,
			params.cloud_softness,
			params.overcast_soften,
			params.overcast,
			params.fog_density,
			params.fog_height,
			params.fog_distance,
			params.fog_fade,
			params.fog_scatter,
			static_cast<float>(params.lightning_shadows),
			static_cast<float>(params.precipitation),
			static_cast<float>(params.sun),
			static_cast<float>(params.sun_active),
			params.sun_shade,
			params.sun_indoor,
			params.sun_face,
			params.sun_beams,
			params.sun_x,
			params.sun_y,
			params.sun_z,
			params.sun_k,
			params.sun_fade,
			params.sun_slope,
			params.sun_soft,
			params.day_reach,
			params.fog_variation,
			params.fog_depth,
			params.fog_halo,
			params.fog_near,
			params.night_cap,
			moon_k_bright,
			moon_k_fill,
			moon_k_bright > 0.0f ? moon_dir[0] : 0.0f,
			moon_k_bright > 0.0f ? moon_dir[1] : 0.0f,
			static_cast<float>(moon_bright)};
}

bool Shaded_light::prepare_paint() {
	if (!record_on && !lighting_on) {
		return false;
	}
	if (screen_dump >= 0) {
		// The dumped frame has been shown: read back what the renderer drew
		// (the scene, the light overlay and the layers) for the dump.
		dump_screen(screen_dump);
		screen_dump = -1;
	}
	if (shadows_wanted() || weather_wanted() || sun_wanted()) {
		Shaded_grid::get();    // Turns itself on for the shadows, the weather and the sun.
	}
	// The self-test needs the game's palettes for its fog table checks.
	if (weather_test && !weather_test_done && load_weather_refs()) {
		weather_test_done = true;
		Shaded_weather_selftest(ref_pals[0].data(), weather_pals[0].data(), weather_pals[1].data());
	}
	run_debug_hooks();
	load_table();
	update_sun_clock();
	update_moons();
	gather_lights();
	Game_window* gwin = Game_window::get_instance();
	// A game loaded at night set its palette before there was a main actor,
	// so apply it once more to let lighting take over.
	Palette* pal = gwin->get_pal();
	if (lighting_on && !seen_world_palette && !applied_palette && pal && !pal->is_faded_out()) {
		applied_palette = true;
		pal->apply(false);
	}
	if (const unsigned lut_key = Lut_look::get().get_key(); lut_key != lut_seen_key) {
		// A new look or strength: every texel is made again, and the clock's palette is chosen again, as by day
		// the look alone decides whether the world is lit.
		lut_seen_key = lut_key;
		if (lit_active) {
			need_full = true;
			gwin->set_all_dirty();
		}
		if (lighting_on && pal && !pal->is_faded_out()) {
			pal->apply(false);
		}
	}
	update_colour_mode();
	const bool weather_changed = prepare_weather();
	// The lighting of a partial paint must match the frame around it, so
	// any change of what it depends on paints the whole game area.
	const std::array<float, 48> sliders = slider_values();
	const bool lights_changed           = lit_active && (light_hash != lit_hash || sliders != lit_sliders || weather_changed);
	// A change of the occlusion grid (a door opened) relights more than
	// its own rectangle.
	bool grid_changed = false;
	if (lit_active && (shadows_wanted() || weather_wanted() || sun_wanted()) && Shaded_grid::active) {
		const Clock::time_point sync_start = timing ? Clock::now() : Clock::time_point();
		Shaded_grid::active->sync();
		if (timing) {
			prepare_sync_us += std::chrono::duration<double, std::micro>(Clock::now() - sync_start).count();
		}
		grid_changed = Shaded_grid::active->get_params().generation != lit_grid;
	}
	widened_shadow += grid_changed ? 1 : 0;
	// A dump that is due is taken on a full paint, so its checks cover the
	// whole game area.
	bool dump_due = false;
	if (clock_started && dump_next < dump_at.size()) {
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - first_paint).count();
		dump_due      = ms >= dump_at[dump_next];
	}
	// A record made at a smooth-scroll pixel offset cannot be shifted by
	// whole tiles.
	const bool scrolled = (gwin->get_scrolltx() != params.scroll_tx || gwin->get_scrollty() != params.scroll_ty)
						  && (params.scroll_px != 0 || params.scroll_py != 0 || gwin->is_lerping_enabled());
	widened_need += need_full ? 1 : 0;
	widened_lights += lights_changed ? 1 : 0;
	widened_scroll += scrolled ? 1 : 0;
	return need_full || lights_changed || scrolled || grid_changed || dump_due;
}

void Shaded_light::widen_paint(int& x, int& y, int& w, int& h) {
	if (!lit_active || !shadows_wanted() || lights.empty()) {
		return;
	}
	Game_window* gwin = Game_window::get_instance();
	const int    gw   = gwin->get_width();
	const int    gh   = gwin->get_height();
	if (x <= 0 && y <= 0 && x + w >= gw && y + h >= gh) {
		return;    // Already the whole game area.
	}
	// The light rectangles at the scroll position about to be painted.
	Shaded_light_params at = params;
	at.scroll_tx           = gwin->get_scrolltx();
	at.scroll_ty           = gwin->get_scrollty();
	at.scroll_px           = gwin->get_scrolltx_lo();
	at.scroll_py           = gwin->get_scrollty_lo();
	const Shaded_rect paint{x, y, w, h};
	const long long   area_before = static_cast<long long>(w) * h;
	int               x0 = x, y0 = y, x1 = x + w, y1 = y + h;
	// What changed in the paint shades only receivers on its far side from
	// each light (Far_side).  The margin covers the map cells around a
	// changed one (the blur and the upsampling read one cell on each side)
	// and the rounding of the trace samples.
	const int margin = 3 * params.shadow_resolution + 2;
	for (const Shaded_light_record& l : lights) {
		const Shaded_rect lr = Shaded_cpu::light_screen_rect(at, l, gw, gh);
		if (lr.w <= 0 || Intersect(lr, paint).w <= 0) {
			continue;
		}
		float lx, ly;
		Light_pixel(at, l, lx, ly);
		Far_side(lx, x, x + w, lr.x, lr.x + lr.w, margin, x0, x1);
		Far_side(ly, y, y + h, lr.y, lr.y + lr.h, margin, y0, y1);
	}
	// Within the game area, and never smaller than the paint.
	x0 = std::min(x, std::max(x0, 0));
	y0 = std::min(y, std::max(y0, 0));
	x1 = std::max(x + w, std::min(x1, gw));
	y1 = std::max(y + h, std::min(y1, gh));
	if (timing) {
		widen_calls++;
		widen_px_before += static_cast<double>(area_before);
		widen_px_after += static_cast<double>(x1 - x0) * (y1 - y0);
		widen_grew += (x0 != x || y0 != y || x1 != x + w || y1 != y + h) ? 1 : 0;
	}
	if (x0 != x || y0 != y || x1 != x + w || y1 != y + h) {
		widened_shadow++;
		x = x0;
		y = y0;
		w = x1 - x0;
		h = y1 - y0;
	}
}

/*
 *  Gather the weather from the effects for this paint: whether there is
 *  any (DAY is lightable while there is), the overcast softening of the
 *  shadows and the clouds.  True if a lit frame must be painted again in
 *  full.
 */

bool Shaded_light::prepare_weather() {
	Game_window*          gwin = Game_window::get_instance();
	Shaded_weather_input& in   = *weather_input;
	Shaded_weather_set&   set  = *weather_set;
	in.clouds.clear();
	in.clouds_effect = false;
	in.fog           = false;
	in.rain          = false;
	in.snow          = false;
	if (weather_wanted() && gwin->get_effects()) {
		gwin->get_effects()->get_shaded_weather(in);
	}
	weather_present = weather_wanted() && (in.clouds_effect || in.fog || flash_on);
	bool changed    = false;
	if (weather_present != last_weather_present) {
		// DAY became lightable, or stopped being so: filter the palette again.
		last_weather_present = weather_present;
		changed              = true;
		need_full            = true;
		Palette* pal         = gwin->get_pal();
		if (pal && !pal->is_faded_out()) {
			pal->apply(false);
		}
	}
	// Overcast weakens and softens the shadows; without it (or without
	// weather lighting) they are the configured ones exactly.
	params.overcast        = weather_wanted() ? overcast_target : 0.0f;
	const float soften     = params.overcast_soften * params.overcast;
	params.shadow_strength = shadow_strength_config * (1.0f - soften);
	params.shadow_softness = shadow_softness_config * (1.0f + 2.0f * soften);
	// The clouds, with their masks by frame.
	const int         blur = static_cast<int>(std::lround(params.cloud_softness));
	const std::string key  = Game_key();
	if (blur != cloud_mask_blur || key != cloud_mask_game) {
		cloud_mask_cache.clear();
		set.masks.clear();
		set.mask_data.clear();
		cloud_mask_blur = blur;
		cloud_mask_game = key;
	}
	set.clouds.clear();
	uint64_t hash = 14695981039346656037ull;
	if (cloud_shadows_shown()) {
		const Clock::time_point start = Clock::now();
		// Lit positions: those of the last step, until cloud_step_ms has
		// passed or the clouds are not the same ones.
		bool same = in.lit_clouds.size() == in.clouds.size();
		for (size_t i = 0; same && i < in.clouds.size(); i++) {
			same = in.lit_clouds[i].frame == in.clouds[i].frame;
		}
		if (!same || start - cloud_latch_at >= std::chrono::milliseconds(cloud_step_ms)) {
			in.lit_clouds  = in.clouds;
			cloud_latch_at = start;
		}
		for (const Shaded_cloud_source& c : in.lit_clouds) {
			if (!c.frame || !c.frame->is_rle()) {
				continue;
			}
			const auto [it, inserted] = cloud_mask_cache.try_emplace(c.frame, static_cast<int32_t>(set.masks.size()));
			if (inserted) {
				Shaded_cloud_mask mask;
				Shaded_cpu::build_cloud_mask(
						c.frame->get_data(), c.frame->get_xleft(), c.frame->get_yabove(), c.frame->get_width(),
						c.frame->get_height(), blur, set.mask_data, mask);
				set.masks.push_back(mask);
			}
			set.clouds.push_back(Shaded_cloud{static_cast<float>(c.wx), static_cast<float>(c.wy), it->second, 0});
			const auto frame = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(c.frame));
			Hash_add(hash, static_cast<int32_t>(c.wx));
			Hash_add(hash, static_cast<int32_t>(c.wy));
			Hash_add(hash, static_cast<int32_t>(frame & 0xffffffffu));
			Hash_add(hash, static_cast<int32_t>(frame >> 32));
		}
		weather_prep_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	}
	Hash_add(hash, static_cast<int32_t>(set.clouds.size()));
	cloud_hash         = hash;
	params.cloud_count = static_cast<int32_t>(set.clouds.size());
	set.sun_fast       = fast_paths;
	if (fast_paths) {
		Shaded_build_cloud_cells(set);
	} else {
		set.cloud_cells.valid = false;
	}
	// Fog round the Avatar, through the tables fitted to FOG.
	params.fog     = weather_wanted() && in.fog && params.fog_density > 0.0f && load_weather_refs() ? 1 : 0;
	params.fog_mix = params.fog ? fog_fit_mix : 0.0f;
	if (params.fog) {
		const Actor* avatar = gwin->get_main_actor();
		if (avatar) {
			const Tile_coord t = avatar->get_tile();
			params.avatar_x    = static_cast<float>(t.tx) + 0.5f;
			params.avatar_y    = static_cast<float>(t.ty) + 0.5f;
			params.avatar_z    = static_cast<float>(t.tz);
			fog_track          = {t.tx, t.ty, t.tz, gwin->get_scrolltx(), gwin->get_scrollty(), 0};
		}
		// The patches drift slowly, in quarter-tile steps (a relight per step,
		// not per frame); EXULT_SHADED_FOG_TIME=seconds freezes them.
		static const Clock::time_point drift_start = Clock::now();
		double                         secs        = std::chrono::duration<double>(Clock::now() - drift_start).count();
		if (const char* fixed = std::getenv("EXULT_SHADED_FOG_TIME"); fixed && *fixed) {
			secs = std::atof(fixed);
		}
		const int step     = static_cast<int>(std::floor(secs * static_cast<double>(fog_drift_speed) / 0.125));
		fog_track[5]       = step;
		params.fog_drift_x = static_cast<float>(step) * 0.125f * 0.92f;
		params.fog_drift_y = static_cast<float>(step) * 0.125f * 0.39f;
	}
	// The fog follows the Avatar: a step or a scroll changes every pixel,
	// as does the fog setting in or lifting.
	const bool fog_moved = lit_active && (params.fog ? fog_track : std::array<int, 6>{-1, -1, -1, -1, -1, -1}) != lit_fog_track;
	// Lightning: a sky light from the flash's direction.
	const bool flash = weather_wanted() && flash_on;
	params.flash     = flash ? 1.0f : 0.0f;
	params.flash_x   = flash ? flash_dir[0] : 0.0f;
	params.flash_y   = flash ? flash_dir[1] : 0.0f;
	params.flash_z   = flash ? flash_dir[2] : 0.0f;
	// Rain and snow are relit as they are painted.
	const bool particles = params.precipitation && (in.rain || in.snow);
	const bool terms     = !set.clouds.empty() || params.overcast > 0.0f || params.fog || flash || particles;
	finish_sun_params();
	finish_moon_params();
	params.weather_active = (weather_wanted() && terms) || params.sun_active || moon_active ? 1 : 0;
	// With only the moons in it the pass's terms are fixed for a game minute (the key below has them), so its levels can be
	// kept where nothing changed, as without weather.
	moon_only = params.weather_active && !(weather_wanted() && terms) && !params.sun_active;
	return changed || fog_moved || (lit_active && cloud_hash != lit_cloud_hash);
}

namespace {
	// The sun's height 0..1 at a clock hour (fractional): a sine from 06:00 to 20:00, 0 outside.  The sun's own clock
	// and the moons' hand-over both read it, so dusk and dawn cannot drift apart.
	constexpr float sun_rise_hour = 6.0f;
	constexpr float sun_set_hour  = 20.0f;
	constexpr float sun_pi        = 3.14159265358979f;

	float Sun_angle_at(float hours) {
		return sun_pi * (hours - sun_rise_hour) / (sun_set_hour - sun_rise_hour);
	}

	float Sun_up_at(float hours) {
		return hours >= sun_rise_hour && hours <= sun_set_hour ? std::sin(Sun_angle_at(hours)) : 0.0f;
	}
}    // namespace

/*
 *  The sun for this paint, from the clock: up between 06:00 and 20:00 (the
 *  hours the clock shows the day palette), outside a dungeon.  Its
 *  direction and strength are worked out once per game minute: the sun
 *  rises in the east, is highest in the north at 13:00 (shadows fall
 *  towards the viewer) and sets in the west; its elevation follows its
 *  height (0.17 + 0.71 sin of the hour angle, in radians).  The idea
 *  of the direction model and of fading the shade in after dawn is
 *  XCAST3D's (Quest of the Companions), written afresh for the grid.
 */
void Shaded_light::update_sun_clock() {
	params.sun_active = 0;
	sun_lit           = false;
	if (sun_wanted()) {
		Game_window*      gwin  = Game_window::get_instance();
		const Game_clock* clock = gwin->get_clock();
		if (clock && gwin->get_main_actor() && !gwin->is_in_exult_menu() && !gwin->is_in_dungeon()) {
			const int hour   = clock->get_hour();
			const int minute = clock->get_minute();
			const int key    = hour * 60 + minute;
			if (key != sun_minute) {
				sun_minute    = key;
				sun_hour      = static_cast<float>(key) / 60.0f;
				const float a = Sun_angle_at(sun_hour);
				sun_up        = Sun_up_at(sun_hour);
				if (sun_up > 0.0f) {
					const float ux   = std::cos(a);
					const float uy   = -std::sin(a);
					const float e    = 0.17f + 0.71f * sun_up;
					params.sun_x     = std::cos(e) * ux;
					params.sun_y     = std::cos(e) * uy;
					params.sun_z     = std::sin(e) / params.tiles_per_lift;
					params.sun_slope = std::tan(e) / params.tiles_per_lift;
					params.sun_fade  = std::min(1.0f, sun_up * 4.0f);
				} else {
					params.sun_fade = 0.0f;
				}
			}
			sun_lit = sun_up > 0.04f;
		}
	}
	params.sun_active = sun_lit ? 1 : 0;
	if (sun_lit != last_sun_lit) {
		// DAY became lightable (or stopped being so): filter the palette
		// again and light the whole area afresh.
		last_sun_lit = sun_lit;
		need_full    = true;
		Palette* pal = Game_window::get_instance()->get_pal();
		if (pal && !pal->is_faded_out()) {
			pal->apply(false);
		}
	}
}

/*
 *  The sun's strength now: its fade by the hour, less what overcast and fog
 *  take (overcast_soften of it under the overcast palette; fog nearly all),
 *  and its penumbra, widened by overcast as the lamps' shadows are.
 */
void Shaded_light::finish_sun_params() {
	if (!params.sun_active) {
		params.sun_k = 0.0f;
		return;
	}
	const float soften = params.overcast_soften * overcast_target;
	float       k      = params.sun_fade * (1.0f - soften);
	if (params.fog) {
		k *= 0.15f;
	}
	params.sun_k    = k;
	params.sun_soft = sun_soft_config * (1.0f + 2.0f * soften);
}

/*
 *  Moonlight (Black Gate, config/video/moons/{enabled,shadows}).  Phase and position come from the game's day, hour
 *  and minute (moons_core.h), so nothing is saved.  Nothing is read, computed or allocated while the option is off or
 *  the game has no moons.txt (Serpent Isle).  The idea of moons as a second sky light is Britannia Relit's; the
 *  maths here is written afresh from the notes in docs/moons.md, and the trace is the sun's.
 */
namespace {
	// Light of a full moon high up (strength 100) in lamp units, and the share of a moon's light the untraced fill gives.
	constexpr float moon_gain       = 0.30f;
	constexpr float moon_fill_share = 0.5f;
}    // namespace

int Shaded_light::moon_phase_of(const std::string& name) const {
	for (size_t i = 0; i < moon_data.moons.size() && i < moon_states.size(); i++) {
		if (moon_data.moons[i].name == name) {
			return moon_states[i].phase;
		}
	}
	return -1;
}

void Shaded_light::update_moons() {
	moon_active     = false;
	moon_raw_bright = 0.0f;
	moon_raw_fill   = 0.0f;
	if (!lighting_on) {
		return;
	}
	if (!moons_loaded || moon_game != Game_key()) {
		moons_loaded = true;
		moon_game    = Game_key();
		moon_data    = Moons::Data();
		moon_states.clear();
		moon_light.clear();
		moon_key    = -1;
		moon_bright = -1;
		moon_dim    = -1;
		bool on     = false;
		config->value("config/video/moons/enabled", on, false);
		config->value("config/video/moons/shadows", moon_shadows, true);
		if (const char* env = std::getenv("EXULT_MOONS"); env && *env) {
			on = *env != '0';
		}
		if (const char* env = std::getenv("EXULT_MOONS_SHADOWS"); env && *env) {
			moon_shadows = *env != '0';
		}
		moon_test_weather.clear();
		if (const char* env = std::getenv("EXULT_MOONS_WEATHER"); env && *env) {
			moon_test_weather = env;
		}
		moon_enabled = on && Game::get_game_type() == BLACK_GATE;
		if (moon_enabled) {
			// <PATCH>/moons.txt first, then the table bundled with the game.
			std::string text;
			if (is_system_path_defined("<PATCH>") && U7exists(PATCH_MOONS)) {
				IFileDataSource in(PATCH_MOONS, true);
				if (in.good()) {
					in.read(text, in.getAvail());
				}
			}
			if (text.empty() && game) {
				const str_int_pair& resource = game->get_resource("files/moons");
				if (resource.str && *resource.str) {
					IExultDataSource in(resource.str, resource.num);
					if (in.good()) {
						in.read(text, in.getAvail());
					}
				}
			}
			std::string error;
			if (!Moons::Parse(text, moon_data, &error) && !error.empty()) {
				std::cout << error << std::endl;
			}
		}
	}
	if (moon_data.empty()) {
		return;
	}
	Game_window*      gwin  = Game_window::get_instance();
	const Game_clock* clock = gwin->get_clock();
	if (!clock || !gwin->get_main_actor() || gwin->is_in_exult_menu() || gwin->is_in_dungeon()) {
		return;
	}
	const int key = (clock->get_day() * 24 + clock->get_hour()) * 60 + clock->get_minute();
	if (key != moon_key) {
		// Once per game minute: where each moon is, and how much light it gives.  The sun's fade is the sun's own (up
		// between 06:00 and 20:00), so dusk and dawn hand over with no jump.
		moon_key           = key;
		moon_states        = Moons::States(moon_data, clock->get_day(), clock->get_hour(), clock->get_minute());
		const float hours  = static_cast<float>(clock->get_hour()) + static_cast<float>(clock->get_minute()) / 60.0f;
		const float sun_up = Sun_up_at(hours);
		const float night  = 1.0f - std::min(1.0f, sun_up * 4.0f);
		moon_light.assign(moon_states.size(), 0.0f);
		int best = -1;
		for (size_t i = 0; i < moon_states.size(); i++) {
			const Moons::Moon_state& s = moon_states[i];
			moon_light[i]              = moon_data.moons[i].strength / 100.0f * s.illum * s.up * night * moon_gain;
			if (moon_light[i] > 0.0f && (best < 0 || moon_light[i] > moon_light[static_cast<size_t>(best)])) {
				best = static_cast<int>(i);
			}
		}
		// The brighter moon is traced; it changes only when another is 10% brighter.
		if (best < 0) {
			moon_bright = -1;
		} else if (
				moon_bright < 0 || static_cast<size_t>(moon_bright) >= moon_light.size()
				|| moon_light[static_cast<size_t>(moon_bright)] * 1.1f < moon_light[static_cast<size_t>(best)]) {
			moon_bright = best;
		}
		moon_dim = -1;
		for (size_t i = 0; i < moon_light.size(); i++) {
			if (static_cast<int>(i) != moon_bright && moon_light[i] > 0.0f
				&& (moon_dim < 0 || moon_light[i] > moon_light[static_cast<size_t>(moon_dim)])) {
				moon_dim = static_cast<int>(i);
			}
		}
	}
	if (moon_bright >= 0) {
		moon_raw_bright = moon_light[static_cast<size_t>(moon_bright)];
	}
	if (moon_dim >= 0) {
		moon_raw_fill = moon_light[static_cast<size_t>(moon_dim)] * moon_fill_share;
	}
}

/*
 *  The weather's share of the moonlight: the overcast palette hides the moons, rain leaves 30% and fog 15%.  The cloud
 *  term of the sky light takes its share per pixel in the light pass.
 */
void Shaded_light::finish_moon_params() {
	moon_k_bright = 0.0f;
	moon_k_fill   = 0.0f;
	moon_dir[0] = moon_dir[1] = 0.0f;
	moon_active               = false;
	if (moon_raw_bright <= 0.0f && moon_raw_fill <= 0.0f) {
		return;
	}
	float scale = 1.0f - (moon_test_weather == "overcast" ? 1.0f : overcast_target);
	if (weather_input->rain || moon_test_weather == "rain") {
		scale *= 0.3f;
	}
	if (params.fog || moon_test_weather == "fog") {
		scale *= 0.15f;
	}
	moon_k_bright = moon_raw_bright * scale;
	moon_k_fill   = moon_raw_fill * scale;
	moon_active   = moon_k_bright + moon_k_fill > 0.005f;
	if (!moon_active) {
		moon_k_bright = moon_k_fill = 0.0f;
		return;
	}
	if (moon_bright >= 0 && moon_k_bright > 0.0f) {
		moon_dir[0] = moon_states[static_cast<size_t>(moon_bright)].dir_x;
		moon_dir[1] = moon_states[static_cast<size_t>(moon_bright)].dir_y;
	}
}

/*
 *  Before the light pass of a paint with a moon up: the pass the light pass reads (weather_set->moon).  The brighter moon
 *  gets the sun's parameters made 1 everywhere (so Shaded_sun_term gives 1 where it reaches and 0 in shadow or under
 *  a roof) and its own ceilings, rebuilt when the grid or its direction changed (once per game minute at most).
 */
void Shaded_light::prepare_moon_pass() {
	Shaded_weather_set& set = *weather_set;
	if (!moon_active) {
		return;
	}
	if (!moon_pass) {
		moon_pass = std::make_unique<Shaded_moon_pass>();
	}
	Shaded_moon_pass& m = *moon_pass;
	m.on                = true;
	m.k_bright          = moon_k_bright;
	m.k_fill            = moon_k_fill;
	auto rgb            = [&](int index, float out[3]) {
        const Moons::Moon_def& def = moon_data.moons[static_cast<size_t>(index)];
        out[0]                     = static_cast<float>(def.r) / 255.0f;
        out[1]                     = static_cast<float>(def.g) / 255.0f;
        out[2]                     = static_cast<float>(def.b) / 255.0f;
	};
	if (moon_bright >= 0) {
		rgb(moon_bright, m.bright_rgb);
	}
	if (moon_dim >= 0) {
		rgb(moon_dim, m.fill_rgb);
		const Moons::Moon_state& d = moon_states[static_cast<size_t>(moon_dim)];
		m.fill_x                   = std::cos(d.elevation) * d.dir_x;
		m.fill_y                   = std::cos(d.elevation) * d.dir_y;
		m.fill_z                   = std::sin(d.elevation);
	}
	m.trace = false;
	if (moon_bright >= 0 && moon_k_bright > 0.0f) {
		const Moons::Moon_state& b     = moon_states[static_cast<size_t>(moon_bright)];
		m.view                         = params;
		m.view.sun_active              = 1;
		m.view.sun_shade               = 1.0f;
		m.view.sun_k                   = 1.0f;
		m.view.sun_fade                = 1.0f;
		m.view.sun_indoor              = 1.0f;
		m.view.sun_beams               = 0.0f;
		m.view.sun_x                   = std::cos(b.elevation) * b.dir_x;
		m.view.sun_y                   = std::cos(b.elevation) * b.dir_y;
		m.view.sun_z                   = std::sin(b.elevation) / params.tiles_per_lift;
		m.view.sun_slope               = std::tan(b.elevation) / params.tiles_per_lift;
		m.view.sun_soft                = sun_soft_config;
		Shaded_grid*              grid = Shaded_grid::active;
		const Shaded_grid_volume* vol  = set.grid;
		if (moon_shadows && grid && vol && set.open_w > 0) {
			m.trace                = true;
			Shaded_weather_set& ms = m.set;
			ms.grid                = vol;
			ms.open_w              = set.open_w;
			ms.open_h              = set.open_h;
			ms.open_tx             = set.open_tx;
			ms.open_ty             = set.open_ty;
			ms.sun_on              = true;
			ms.sun_fast            = fast_paths;    // The sun's exact open-sky shortcut (sun_near below).
			const std::array<int, 9> built{
					vol->origin_tx,
					vol->origin_ty,
					vol->size_x,
					vol->size_y,
					grid->get_params().generation,
					static_cast<int>(std::lround(m.view.sun_x * 1000.0f)),
					static_cast<int>(std::lround(m.view.sun_y * 1000.0f)),
					static_cast<int>(std::lround(m.view.sun_slope * 1000.0f)),
					0};
			const size_t columns = static_cast<size_t>(vol->size_x) * static_cast<size_t>(vol->size_y);
			if (!moon_built_valid || built != moon_built || ms.sun_ceiling.size() != columns) {
				const Clock::time_point start = Clock::now();
				const float             len   = std::max(std::hypot(m.view.sun_x, m.view.sun_y), 1e-4f);
				Shaded_cpu::build_sun_ceiling(
						*vol, m.view.sun_x / len, m.view.sun_y / len, m.view.sun_slope, 40, ms.sun_ceiling, ms.sun_canopy,
						ms.sun_canopy_op);
				Shaded_cpu::build_sun_near(ms.open_w, ms.open_h, ms.sun_ceiling, ms.sun_canopy_op, ms.sun_near_max, ms.sun_near_op);
				moon_built       = built;
				moon_built_valid = true;
				moon_builds++;
				moon_prep_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
			}
		}
	}
	if (!m.trace && moon_built_valid) {
		m.set            = Shaded_weather_set();    // Not traced now: give the ceilings back.
		moon_built_valid = false;
	}
	set.moon = &m;
}

/*
 *  Before the light pass of a paint with weather terms: the grid and the
 *  sky map over it (rebuilt when the grid changed or moved).
 */

void Shaded_light::prepare_weather_pass() {
	Shaded_weather_set& set = *weather_set;
	weather_set_on          = false;
	set.moon                = nullptr;
	if (!params.weather_active) {
		return;
	}
	Shaded_grid* grid = Shaded_grid::active;
	if (grid) {
		grid->sync();
	}
	const Shaded_grid_volume* vol = grid && grid->get_volume().size_x > 0 ? &grid->get_volume() : nullptr;
	set.grid                      = vol;
	if (vol) {
		const int generation = grid->get_params().generation;
		if (generation != open_generation || vol->origin_tx != open_origin_tx || vol->origin_ty != open_origin_ty
			|| vol->size_x != open_size_x || vol->size_y != open_size_y || params.fog_fade != open_fade
			|| set.open.size() != static_cast<size_t>(vol->size_x) * static_cast<size_t>(vol->size_y)) {
			const Clock::time_point start = Clock::now();
			Shaded_cpu::build_sky_open(*vol, params.fog_fade, set.open);
			weather_prep_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
			open_generation = generation;
			open_origin_tx  = vol->origin_tx;
			open_origin_ty  = vol->origin_ty;
			open_size_x     = vol->size_x;
			open_size_y     = vol->size_y;
			open_fade       = params.fog_fade;
		}
		set.open_w  = vol->size_x;
		set.open_h  = vol->size_y;
		set.open_tx = vol->origin_tx;
		set.open_ty = vol->origin_ty;
	} else {
		set.open.clear();
		set.open_w      = 0;
		set.open_h      = 0;
		open_generation = -1;
	}
	// The sun's shadow ceilings and the daylight map, over the same
	// columns, again when the grid changed or the sun's direction did (once
	// per game minute).
	set.sun_on = false;
	if (params.sun_active && vol && set.open_w > 0) {
		const std::array<int, 9> built{
				vol->origin_tx,
				vol->origin_ty,
				vol->size_x,
				vol->size_y,
				grid->get_params().generation,
				static_cast<int>(std::lround(params.sun_x * 1000.0f)),
				static_cast<int>(std::lround(params.sun_y * 1000.0f)),
				static_cast<int>(std::lround(params.sun_slope * 1000.0f)),
				static_cast<int>(std::lround(params.day_reach * 100.0f))};
		const size_t columns = static_cast<size_t>(vol->size_x) * static_cast<size_t>(vol->size_y);
		if (!sun_built_valid || built != sun_built || set.sun_ceiling.size() != columns) {
			const Clock::time_point start = Clock::now();
			const float             len   = std::max(std::hypot(params.sun_x, params.sun_y), 1e-4f);
			Shaded_cpu::build_sun_ceiling(
					*vol, params.sun_x / len, params.sun_y / len, params.sun_slope, 40, set.sun_ceiling, set.sun_canopy,
					set.sun_canopy_op);
			Shaded_cpu::build_day_open(*vol, params.day_reach, 2.0f, set.day_open);
			Shaded_cpu::build_sun_near(
					set.open_w, set.open_h, set.sun_ceiling, set.sun_canopy_op, set.sun_near_max, set.sun_near_op);
			sun_built       = built;
			sun_built_valid = true;
			sun_builds++;
			sun_prep_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		}
		set.sun_on = true;
	} else {
		sun_built_valid = false;
	}
	prepare_moon_pass();
	// The drops and flakes painted this paint.
	set.particles  = params.precipitation ? buffers.particle_mask.data() : nullptr;
	weather_set_on = true;
}

/*
 *  A lightning flash starts (on) or ends.  Each flash comes from its own
 *  direction (golden-ratio steps round the compass) at a fixed elevation.
 */

bool Shaded_light::lightning(bool on) {
	if (on) {
		if (!weather_wanted() || !params.lightning_shadows || !lit_active) {
			return false;    // The LIGHTNING palette, as without shaded light.
		}
		flash_count++;
		constexpr double golden    = 0.618034;
		constexpr double two_pi    = 6.283185307179586;
		const double     turn      = static_cast<double>(flash_count) * golden;
		const double     azimuth   = two_pi * (turn - std::floor(turn));
		const double     elevation = static_cast<double>(shaded_flash_elevation) * two_pi / 360.0;
		flash_dir[0]               = static_cast<float>(std::cos(elevation) * std::cos(azimuth));
		flash_dir[1]               = static_cast<float>(std::cos(elevation) * std::sin(azimuth));
		flash_dir[2]               = static_cast<float>(std::sin(elevation)) / params.tiles_per_lift;
		flash_on                   = true;
		flash_shown                = false;
		relit_flash_start          = Clock::now();    // The Relit path's timed flash.
		relit_flash_live           = true;
		flash_end_pending          = false;
		need_full                  = true;
		Game_window::get_instance()->set_all_dirty();
		std::cout << "SHADED: flash " << flash_count << " dir " << flash_dir[0] << "," << flash_dir[1] << "," << flash_dir[2]
				  << std::endl;
		return true;
	}
	if (!flash_on) {
		return false;
	}
	if (flash_shown) {
		end_flash();
	} else {
		flash_end_pending = true;    // finish_paint ends it once painted.
	}
	return true;
}

/*
 *  The flash is over: the next paint is full and without it.  (From
 *  finish_paint the dirty area is cleared after the paint, so that paint
 *  comes with the next dirty area: the storm's clouds move every 100 ms.)
 */

void Shaded_light::end_flash() {
	flash_on          = false;
	flash_shown       = false;
	flash_end_pending = false;
	need_full         = true;
	Game_window::get_instance()->set_all_dirty();
}

/*
 *  Rain_effect's drops of a recorded paint, between end_paint and
 *  finish_paint: mark their pixels while weather lighting relights them.
 */

void Shaded_light::begin_particles(bool lamp_lit) {
	Image_window8* win = Game_window::get_instance()->get_win();
	if (!lamp_lit || !weather_wanted() || !params.precipitation || !lit_active || !params.weather_active || !win || !recorded
		|| win->get_ib8() != recorded || buffers.particle_mask.size() != buffers.height_map.size()) {
		return;
	}
	in_particles = true;
	Shape_manager::get_instance()->set_paint_listener(this);
}

void Shaded_light::end_particles() {
	if (!in_particles) {
		return;
	}
	Shape_manager::get_instance()->set_paint_listener(nullptr);
	in_particles = false;
}

/*
 *  The flash's screen map over rectangle r (grown for the upsampling):
 *  each receiver traced towards the flash in screen space and through the
 *  grid, in bands, then blurred as the lamps' maps are.
 */

void Shaded_light::flash_pass(const Shaded_rect& r) {
	Shaded_weather_set& ws  = *weather_set;
	Shaded_shadow_set&  set = ws.flash;
	ws.flash_map            = -1;
	flash_traces            = 0;
	flash_pass_us           = 0;
	if (params.flash <= 0.0f || r.w <= 0 || r.h <= 0) {
		return;
	}
	const Clock::time_point   start = Clock::now();
	Game_window*              gwin  = Game_window::get_instance();
	const int                 gw    = gwin->get_width();
	const int                 gh    = gwin->get_height();
	Shaded_grid*              grid  = Shaded_grid::active;
	const Shaded_grid_volume* vol   = grid && grid->get_volume().size_x > 0 ? &grid->get_volume() : nullptr;
	const int                 res   = params.shadow_resolution;
	set.resolution                  = res;
	set.area_w                      = gw;
	set.area_h                      = gh;
	set.grid_tx                     = vol ? vol->origin_tx : 0;
	set.grid_ty                     = vol ? vol->origin_ty : 0;
	set.screen                      = 1;
	set.ray_grid                    = vol ? 1 : 0;
	set.strength                    = 1.0f;
	set.light_boxes.clear();
	set.light_map.assign(1, 0);
	set.light_field.assign(1, -1);
	set.maps.clear();
	set.fields.clear();
	set.field_data.clear();
	const Shaded_rect need
			= Intersect(Shaded_rect{r.x - 2 * res, r.y - 2 * res, r.w + 4 * res, r.h + 4 * res}, Shaded_rect{0, 0, gw, gh});
	if (need.w <= 0 || need.h <= 0) {
		set.map_data.clear();
		return;
	}
	Shaded_shadow_map m;
	m.x     = Floor_div(need.x, res);
	m.y     = Floor_div(need.y, res);
	m.w     = Floor_div(need.x + need.w - 1, res) - m.x + 1;
	m.h     = Floor_div(need.y + need.h - 1, res) - m.y + 1;
	m.build = 1;
	set.maps.push_back(m);
	set.map_data.assign(static_cast<size_t>(m.w) * static_cast<size_t>(m.h), 255);
	// The flash as a directional light (towards it, tiles, tiles, lifts).
	Shaded_light_record flash{};
	flash.x     = params.flash_x;
	flash.y     = params.flash_y;
	flash.z     = params.flash_z;
	flash.flags = shaded_light_directional;
	const Shaded_rect cells{m.x, m.y, m.w, m.h};
	const int         bands = params.threads > 1 ? std::min(params.threads, m.h) : 1;
	std::vector<long> traces(static_cast<size_t>(std::max(bands, 1)), 0);
	run_bands(bands, [&](int b) {
		Shaded_cpu::flash_shadow_rows(
				buffers, params, vol, flash, set, cells, cells.y + cells.h * b / bands, cells.y + cells.h * (b + 1) / bands,
				traces[static_cast<size_t>(b)]);
	});
	for (const long n : traces) {
		flash_traces += n;
	}
	if (params.shadow_softness > 0.0f) {
		shadow_scratch.resize(set.map_data.size());
		run_bands(bands, [&](int b) {
			Shaded_cpu::blur_shadow_rows(buffers, set, m, m.h * b / bands, m.h * (b + 1) / bands, shadow_scratch.data());
		});
		std::copy_n(shadow_scratch.begin(), set.map_data.size(), set.map_data.begin());
	}
	ws.flash_map  = 0;
	flash_pass_us = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	flash_us += flash_pass_us;
}

bool Shaded_light::lut_wanted() const {
	return lighting_on && (colour_env == 0 ? false : (colour_env > 0 || colour_option)) && Lut_look::get().active();
}

bool Shaded_light::lightable_palette(int n) {
	if (n == PALETTE_DUSK || n == PALETTE_NIGHT || n == PALETTE_SPELL) {
		return true;
	}
	const Shaded_light& sl = get();
	if ((sl.sun_lit || sl.lut_wanted()) && (n == PALETTE_DAY || n == PALETTE_OVERCAST)) {
		return true;
	}
	return sl.weather_wanted() && (n == PALETTE_OVERCAST || (n == PALETTE_DAY && sl.weather_present));
}

/*
 *  Turn lighting on or off; either way every pixel must be painted again.
 */

void Shaded_light::set_lit(bool on) {
	if (on == lit_active) {
		return;
	}
	lit_active = on;
	need_full  = true;
	if (!on) {
		// No light overlay over what the game shows unlit (menus, fades).
		colour_mode    = false;
		colour_painted = false;
		overlay_sent   = false;
		if (Image_window8* w = Game_window::get_instance()->get_win()) {
			w->clear_light_overlay();
			w->set_pre_show(std::function<void()>());
		}
	}
	Game_window::get_instance()->set_all_dirty();
}

/*
 *  Read the reference palettes of the ramp (raw 6-bit colours) when the
 *  game or mod has changed.  False if palettes.flx is not there yet.
 */

bool Shaded_light::load_refs() {
	const std::string key = Game_key();
	if (ref_pals.size() == std::size(shaded_ref_palettes) && key == refs_game) {
		return true;
	}
	ref_pals.clear();
	refs_game.clear();
	try {
		for (const int n : shaded_ref_palettes) {
			Palette tmp;
			tmp.load(PALETTES_FLX, PATCH_PALETTES, n);
			std::vector<uint8_t> colours(768);
			for (int i = 0; i < 256; i++) {
				colours[3 * i]     = tmp.get_red(i);
				colours[3 * i + 1] = tmp.get_green(i);
				colours[3 * i + 2] = tmp.get_blue(i);
			}
			ref_pals.push_back(std::move(colours));
		}
	} catch (...) {
		ref_pals.clear();
		return false;
	}
	// An unreadable palette loads as black; without DAY there is no ramp.
	const uint8_t* day = ref_pals[0].data();
	if (std::all_of(day + 3, day + 3 * (shaded_last_lit_index + 1), [](uint8_t c) {
			return c == 0;
		})) {
		ref_pals.clear();
		return false;
	}
	refs_game = key;
	return true;
}

/*
 *  Read the weather palettes (FOG and LIGHTNING, raw 6-bit colours) and
 *  fit the fog tables to FOG and the flash tables to LIGHTNING, once per
 *  game or mod.  False if they (or the
 *  ramp's refs) cannot be read yet.
 */

bool Shaded_light::load_weather_refs() {
	if (!load_refs()) {
		return false;
	}
	const std::string key = Game_key();
	if (weather_pals.size() == 2 && key == weather_refs_game && fog_table.size() == shaded_fog_table_size
		&& flash_table.size() == shaded_flash_table_size) {
		return true;
	}
	weather_pals.clear();
	weather_refs_game.clear();
	fog_table.clear();
	flash_table.clear();
	try {
		for (const int n : {PALETTE_FOG, PALETTE_LIGHTNING}) {
			Palette tmp;
			tmp.load(PALETTES_FLX, PATCH_PALETTES, n);
			std::vector<uint8_t> colours(768);
			for (int i = 0; i < 256; i++) {
				colours[3 * i]     = tmp.get_red(i);
				colours[3 * i + 1] = tmp.get_green(i);
				colours[3 * i + 2] = tmp.get_blue(i);
			}
			weather_pals.push_back(std::move(colours));
		}
	} catch (...) {
		weather_pals.clear();
		return false;
	}
	const Clock::time_point start = Clock::now();
	fog_table.resize(shaded_fog_table_size);
	flash_table.resize(shaded_flash_table_size);
	switch (backend()) {
	case Shaded_backend::gpu:    // backend() falls back to CPU.
	case Shaded_backend::cpu:
		Shaded_cpu::build_fog_tables(ref_pals[0].data(), weather_pals[0].data(), fog_fit_mix, fog_colour, fog_table.data());
		Shaded_cpu::build_flash_table(ref_pals[0].data(), weather_pals[1].data(), flash_table.data());
		break;
	}
	weather_prep_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	weather_refs_game = key;
	return true;
}

/*
 *  The palette state machine: lighting takes over from the whole-screen
 *  light palettes while the clock shows a lightable palette (or a
 *  transition into or out of one) that is darker than day.
 */

bool Shaded_light::filter_palette(const unsigned char* in768, int palnum, bool world, bool transition, unsigned char* out768) {
	if (!lighting_on) {
		return false;
	}
	Game_window* gwin = Game_window::get_instance();
	if (!gwin->get_main_actor() || gwin->is_in_exult_menu()) {
		set_lit(false);
		return false;
	}
	if (world || transition) {
		seen_world_palette = true;
	}
	// Hit and lightning flashes show as they are over the lit frame.
	if (world && (palnum == PALETTE_RED || palnum == PALETTE_LIGHTNING)) {
		return false;
	}
	// The overcast softening follows the clock's palette (transitions
	// keep it as it was).
	if (world) {
		overcast_target = palnum == PALETTE_OVERCAST ? 1.0f : 0.0f;
	}
	// With weather lighting, overcast and weather by day are lit too, even
	// at full ambient (clouds dim the sky light).
	const bool weather_lit
			= weather_wanted()
			  && (palnum == PALETTE_OVERCAST || (palnum == PALETTE_DAY && weather_present) || (transition && weather_present));
	// Day, fog, overcast, invisibility and custom palettes stay as they are.
	if (!((world && lightable_palette(palnum)) || transition)) {
		set_lit(false);
		return false;
	}
	clock_palette           = world ? palnum : -1;
	const std::string key   = Game_key();
	const bool same_ambient = have_ambient && ambient_pal.size() == 768 && std::equal(in768, in768 + 768, ambient_pal.begin());
	if (!same_ambient || remap_slider != params.ambient || remap_tint != params.night_tint || remap_game != key
		|| colour_tab_pool != colour_pool || colour_tab_warmth != colour_warmth) {
		if (!load_refs()) {
			set_lit(false);
			return false;
		}
		ambient_pal.assign(in768, in768 + 768);
		have_ambient = true;
		remap.resize(shaded_remap_size);
		displayed_pal.resize(768);
		const uint8_t* refs[4] = {ref_pals[0].data(), ref_pals[1].data(), ref_pals[2].data(), ref_pals[3].data()};
		switch (backend()) {
		case Shaded_backend::gpu:    // backend() falls back to CPU.
		case Shaded_backend::cpu:
			Shaded_cpu::build_remap(ambient_pal.data(), refs, params, remap.data(), displayed_pal.data(), &ramp, colour_warmth);
			colour_mul_tab.resize(shaded_remap_size);
			colour_add_tab.resize(shaded_remap_size);
			Shaded_cpu::build_colour_ramp(
					ambient_pal.data(), refs, params, colour_pool, colour_warmth, remap.data(), colour_mul_tab.data(),
					colour_add_tab.data());
			colour_tab_pool   = colour_pool;
			colour_tab_warmth = colour_warmth;
			break;
		}
		ambient_y    = Shaded_cpu::palette_luminance(ambient_pal.data(), refs[0]);
		remap_slider = params.ambient;
		remap_tint   = params.night_tint;
		remap_game   = key;
		if (lit_active) {    // The lit frame no longer matches.
			need_full = true;
			gwin->set_all_dirty();
		}
	}
	// The sun's shade and daylight light DAY and OVERCAST too.
	const bool sun_day = (sun_lit || lut_wanted()) && (palnum == PALETTE_DAY || palnum == PALETTE_OVERCAST || transition);
	if (params.ambient_level >= 0.999f && !weather_lit && !sun_day) {
		set_lit(false);
		return false;
	}
	set_lit(true);
	std::memcpy(out768, displayed_pal.data(), 768);
	// The border entry is handled as without lighting.
	std::memcpy(out768 + 3 * 0xff, in768 + 3 * 0xff, 3);
	return true;
}

/*
 *  Match the buffers to the draw surface.  Returns false if the paint does
 *  not go into the draw surface (a redirected render target).
 */

bool Shaded_light::setup_buffers(Image_window8& win) {
	SDL_Surface*   surf = win.get_draw_surface();
	Image_buffer8* ib   = win.get_ib8();
	if (!surf || !surf->pixels || !ib || !ib->get_bits() || static_cast<int>(ib->get_line_width()) != surf->pitch) {
		return false;
	}
	const auto base = reinterpret_cast<uintptr_t>(surf->pixels);
	const auto bits = reinterpret_cast<uintptr_t>(ib->get_bits());
	const auto size = static_cast<uintptr_t>(surf->pitch) * static_cast<uintptr_t>(surf->h);
	if (bits < base || bits - base >= size) {
		return false;
	}
	const int origin = static_cast<int>(bits - base);
	if (buffers.width != surf->w || buffers.height != surf->h || buffers.stride != surf->pitch || buffers.origin != origin) {
		const auto count = static_cast<size_t>(size);
		buffers.width    = surf->w;
		buffers.height   = surf->h;
		buffers.stride   = surf->pitch;
		buffers.origin   = origin;
		buffers.height_map.assign(count, 0);
		buffers.facing_map.assign(count, shaded_face_none);
		buffers.object_ids.assign(count, shaded_id_none);
		buffers.light_levels.assign(count, 0);
		buffers.shadow_levels.assign(count, 255);
		buffers.sky_levels.assign(count, 255);
		buffers.fog_codes.assign(count, 0);
		buffers.fog_amount.assign(count, 0);
		buffers.fog_light.assign(count, 0);
		buffers.flash_levels.assign(count, 0);
		buffers.particle_mask.assign(count, 0);
		buffers.normal_map.assign(count, 0);
		buffers.light_tint.assign(count, shaded_default_tint);
		buffers.objects.clear();
		buffers.object_opacity.clear();
		buffers.object_volumes.clear();
		buffers.object_flags.clear();
		object_extents.clear();
		object_index.clear();
		object_owners.clear();
		object_keys.clear();
		object_key_stale.clear();
		main_actor_id        = shaded_id_none;
		need_full            = true;    // Nothing recorded outside this clip.
		record_dirty_all     = true;
		levels_valid         = false;
		params.buffer_width  = buffers.width;
		params.buffer_height = buffers.height;
		params.buffer_stride = buffers.stride;
		params.buffer_origin = buffers.origin;
		buffers.sun_levels.clear();    // Sized below, only while the sun colour reads it.
	}
	// The sun levels exist only while the sun colour is on: with it off the buffer costs no fill and no scroll.
	if (sun_colour_on) {
		if (buffers.sun_levels.size() != buffers.height_map.size()) {
			buffers.sun_levels.assign(buffers.height_map.size(), 255);
		}
	} else if (!buffers.sun_levels.empty()) {
		std::vector<uint8_t>().swap(buffers.sun_levels);
	}
	return true;
}

void Shaded_light::begin_paint(Image_window8& win, bool full) {
	if (!record_on && !timing) {
		return;
	}
	paint_record_us = 0;
	rounded_pixels  = 0;
	seam_pixels     = 0;
	// (Re)allocating the buffers is not part of the timed paint.
	const bool              ready = record_on && setup_buffers(win);
	const Clock::time_point start = Clock::now();
	paint_start                   = start;
	if (!ready) {
		return;
	}
	Game_window*   gwin = Game_window::get_instance();
	Image_buffer8* ib   = win.get_ib8();
	int            cx, cy, cw, ch;
	ib->get_clip(cx, cy, cw, ch);
	clip = Intersect(Shaded_rect{cx, cy, cw, ch}, buffers.bounds());
	// The record under the clip is painted again.
	if (record_dirty.w <= 0 || record_dirty.h <= 0) {
		record_dirty = clip;
	} else if (clip.w > 0 && clip.h > 0) {
		const int x1   = std::max(record_dirty.x + record_dirty.w, clip.x + clip.w);
		const int y1   = std::max(record_dirty.y + record_dirty.h, clip.y + clip.h);
		record_dirty.x = std::min(record_dirty.x, clip.x);
		record_dirty.y = std::min(record_dirty.y, clip.y);
		record_dirty.w = x1 - record_dirty.x;
		record_dirty.h = y1 - record_dirty.y;
	}
	if (full) {
		buffers.objects.clear();
		buffers.object_opacity.clear();
		buffers.object_volumes.clear();
		buffers.object_flags.clear();
		object_extents.clear();
		object_index.clear();
		object_owners.clear();
		object_keys.clear();
		object_key_stale.clear();
		main_actor_id = shaded_id_none;
		need_full     = false;
	} else if (gwin->get_scrolltx() != params.scroll_tx || gwin->get_scrollty() != params.scroll_ty) {
		// Scrolling copies the frame and paints only the new strip, so move
		// the record the same way.
		auto delta = [](int now, int before) {
			int d = (now - before) % c_num_tiles;
			if (d > c_num_tiles / 2) {
				d -= c_num_tiles;
			} else if (d < -c_num_tiles / 2) {
				d += c_num_tiles;
			}
			return d * c_tilesize;
		};
		shift(delta(gwin->get_scrolltx(), params.scroll_tx), delta(gwin->get_scrollty(), params.scroll_ty));
	}
	params.scroll_tx = gwin->get_scrolltx();
	params.scroll_ty = gwin->get_scrollty();
	params.scroll_px = gwin->get_scrolltx_lo();
	params.scroll_py = gwin->get_scrollty_lo();
	switch (backend()) {
	case Shaded_backend::gpu:    // backend() falls back to CPU.
	case Shaded_backend::cpu:
		Shaded_cpu::clear_rect(buffers, clip);
		for (int y = clip.y; y < clip.y + clip.h; y++) {
			std::fill_n(buffers.particle_mask.begin() + buffers.index(clip.x, y), clip.w, 0);
		}
		break;
	}
	target = ib;
	active = this;
	if (timing) {
		paint_record_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	}
}

/*
 *  Move the light overlay (game area, ov_w x ov_h) by (-dx, -dy) pixels
 *  with the frame; what comes into view is unlit until painted.
 */
void Shaded_light::shift_overlay(int dx, int dy) {
	if (ov_mul.empty() || (dx == 0 && dy == 0)) {
		return;
	}
	colour_resend = true;    // The window's texture holds the old position.
	relit_rebuild = relit_full = true;
	if (std::abs(dx) >= ov_w || std::abs(dy) >= ov_h) {
		std::fill(ov_mul.begin(), ov_mul.end(), 0xff808080u);
		std::fill(ov_add.begin(), ov_add.end(), 0xff000000u);
		std::fill(ov_world.begin(), ov_world.end(), 0);
		return;
	}
	const int w     = ov_w - std::abs(dx);
	const int src_x = std::max(dx, 0);
	const int dst_x = std::max(-dx, 0);
	const int rows  = ov_h - std::abs(dy);
	auto      row   = [&](int src_y, int dst_y) {
        const size_t from = static_cast<size_t>(src_y) * ov_w + src_x;
        const size_t to   = static_cast<size_t>(dst_y) * ov_w + dst_x;
        std::memmove(ov_mul.data() + to, ov_mul.data() + from, static_cast<size_t>(w) * sizeof(uint32_t));
        std::memmove(ov_add.data() + to, ov_add.data() + from, static_cast<size_t>(w) * sizeof(uint32_t));
        std::memmove(ov_world.data() + to, ov_world.data() + from, static_cast<size_t>(w));
	};
	if (dy > 0) {
		for (int r = 0; r < rows; r++) {
			row(r + dy, r);
		}
	} else if (dy < 0) {
		for (int r = rows - 1; r >= 0; r--) {
			row(r, r - dy);
		}
	} else {
		for (int r = 0; r < rows; r++) {
			row(r, r);    // memmove allows the overlap.
		}
	}
}

/*
 *  Move the record's game area by (-dx, -dy) pixels, as the frame was.
 */

void Shaded_light::shift(int dx, int dy) {
	const Shaded_rect area = buffers.bounds();
	record_dirty_all       = true;
	shift_overlay(dx, dy);
	if (std::abs(dx) >= area.w || std::abs(dy) >= area.h) {
		Shaded_cpu::clear_rect(buffers, area);
		return;
	}
	const int w     = area.w - std::abs(dx);
	const int src_x = area.x + std::max(dx, 0);
	const int dst_x = area.x + std::max(-dx, 0);
	// The weather outputs and the drop mask move like the light levels.
	// clang-format off
	std::vector<uint8_t>* weather_buffers[7]
			= {&buffers.sky_levels,    &buffers.fog_codes,  &buffers.flash_levels, &buffers.particle_mask,
			   &buffers.fog_amount, &buffers.fog_light, nullptr};
	// clang-format on
	size_t weather_count = 6;
	if (!buffers.sun_levels.empty()) {    // Only while the sun colour is on.
		weather_buffers[weather_count++] = &buffers.sun_levels;
	}
	auto move_row = [&](int src_y, int dst_y) {
		const int from = buffers.index(src_x, src_y);
		const int to   = buffers.index(dst_x, dst_y);
		std::copy_n(buffers.height_map.begin() + from, w, buffers.height_map.begin() + to);
		std::copy_n(buffers.facing_map.begin() + from, w, buffers.facing_map.begin() + to);
		std::copy_n(buffers.object_ids.begin() + from, w, buffers.object_ids.begin() + to);
		std::copy_n(buffers.light_levels.begin() + from, w, buffers.light_levels.begin() + to);
		std::copy_n(buffers.shadow_levels.begin() + from, w, buffers.shadow_levels.begin() + to);
		std::copy_n(buffers.normal_map.begin() + from, w, buffers.normal_map.begin() + to);
		std::copy_n(buffers.light_tint.begin() + from, w, buffers.light_tint.begin() + to);
		for (size_t wi = 0; wi < weather_count; wi++) {
			std::vector<uint8_t>* b = weather_buffers[wi];
			std::copy_n(b->begin() + from, w, b->begin() + to);
		}
	};
	const int rows = area.h - std::abs(dy);
	if (dy > 0 || (dy == 0 && dx > 0)) {    // Moving up or left: go forwards.
		for (int r = 0; r < rows; r++) {
			move_row(area.y + r + dy, area.y + r);
		}
	} else if (dy < 0) {
		for (int r = rows - 1; r >= 0; r--) {
			move_row(area.y + r, area.y + r - dy);
		}
	} else if (dx < 0) {    // Same row, moving right: copy_n can overlap.
		std::vector<uint16_t> h16(static_cast<size_t>(w));
		std::vector<uint8_t>  f8(static_cast<size_t>(w));
		std::vector<uint16_t> i16(static_cast<size_t>(w));
		std::vector<uint8_t>  l8(static_cast<size_t>(w));
		std::vector<uint8_t>  s8(static_cast<size_t>(w));
		std::vector<uint16_t> n16(static_cast<size_t>(w));
		std::vector<uint32_t> t32(static_cast<size_t>(w));
		for (int r = 0; r < rows; r++) {
			const int from = buffers.index(src_x, area.y + r);
			const int to   = buffers.index(dst_x, area.y + r);
			std::copy_n(buffers.height_map.begin() + from, w, h16.begin());
			std::copy_n(buffers.facing_map.begin() + from, w, f8.begin());
			std::copy_n(buffers.object_ids.begin() + from, w, i16.begin());
			std::copy_n(buffers.light_levels.begin() + from, w, l8.begin());
			std::copy_n(buffers.shadow_levels.begin() + from, w, s8.begin());
			std::copy_n(buffers.normal_map.begin() + from, w, n16.begin());
			std::copy(h16.begin(), h16.end(), buffers.height_map.begin() + to);
			std::copy(f8.begin(), f8.end(), buffers.facing_map.begin() + to);
			std::copy(i16.begin(), i16.end(), buffers.object_ids.begin() + to);
			std::copy(l8.begin(), l8.end(), buffers.light_levels.begin() + to);
			std::copy(s8.begin(), s8.end(), buffers.shadow_levels.begin() + to);
			std::copy(n16.begin(), n16.end(), buffers.normal_map.begin() + to);
			std::copy_n(buffers.light_tint.begin() + from, w, t32.begin());
			std::copy(t32.begin(), t32.end(), buffers.light_tint.begin() + to);
			for (size_t wi = 0; wi < weather_count; wi++) {
				std::vector<uint8_t>* b = weather_buffers[wi];
				std::copy_n(b->begin() + from, w, s8.begin());
				std::copy(s8.begin(), s8.end(), b->begin() + to);
			}
		}
	}
}

void Shaded_light::end_paint(Image_window8& win, bool full) {
	if (!record_on && !timing) {
		return;
	}
	const Clock::time_point stop       = Clock::now();
	const bool              was_active = active == this;
	recorded                           = was_active ? target : nullptr;    // For the drops.
	active                             = nullptr;
	target                             = nullptr;
	if (in_object) {
		end_object();
	}
	if (timing) {
		Image_buffer8* ib = win.get_ib8();
		int            cx, cy, cw, ch;
		ib->get_clip(cx, cy, cw, ch);
		const double us = std::chrono::duration<double, std::micro>(stop - paint_start).count();
		paints++;
		paint_pixels += static_cast<double>(cw) * ch;
		all_paint_us += us;
		all_record_us += paint_record_us;
		if (full) {
			game_width  = Game_window::get_instance()->get_width();
			game_height = Game_window::get_instance()->get_height();
			full_paints++;
			paint_map_us += us;
			record_us += paint_record_us;
		}
		// Every 5 s: Exult may quit without running static destructors.
		if (paints == 1) {
			last_report = stop;
		} else if (stop - last_report >= std::chrono::seconds(5)) {
			last_report = stop;
			report_timing();
		}
	}
	if (!was_active) {
		return;
	}
	if (params.rounded && params.roof_seams) {
		switch (backend()) {
		case Shaded_backend::gpu:    // backend() falls back to CPU.
		case Shaded_backend::cpu: {
			// Decided on the record as painted, in bands of rows, then written.
			const int bands
					= params.threads > 1 && clip.h >= 64 && clip.w * clip.h >= 4096 ? std::min(params.threads * 2, clip.h / 8) : 1;
			if (bands <= 1) {
				Shaded_cpu::merge_roof_seams(buffers, clip, seam_pixels);
			} else {
				std::vector<std::vector<std::pair<int, uint16_t>>> found(static_cast<size_t>(bands));
				run_bands(bands, [&](int b) {
					Shaded_cpu::find_roof_seams(
							buffers, clip, clip.y + clip.h * b / bands, clip.y + clip.h * (b + 1) / bands,
							found[static_cast<size_t>(b)]);
				});
				if (verify_on) {
					// The bands' seams, in order, are the whole area's.
					std::vector<std::pair<int, uint16_t>> whole, joined;
					Shaded_cpu::find_roof_seams(buffers, clip, clip.y, clip.y + clip.h, whole);
					for (const auto& f : found) {
						joined.insert(joined.end(), f.begin(), f.end());
					}
					verify_seam_paints++;
					verify_seam_bad += whole == joined ? 0 : 1;
				}
				for (const auto& f : found) {
					Shaded_cpu::write_roof_seams(buffers, f);
					seam_pixels += static_cast<long>(f.size());
				}
			}
			break;
		}
		}
	}
	params.object_count = static_cast<int32_t>(buffers.objects.size());
	finish_due          = true;
}

/*
 *  The coarse cloud cover map for this paint's view (main thread, before
 *  the workers read it).  Rebuilt only when the clouds, the blur or the cell
 *  change or the view leaves the mapped rectangle; not at all with no cloud
 *  shown or the map off.  Positions outside it use the per-pixel cover.
 */
void Shaded_light::prepare_cloud_map() {
	Shaded_weather_set& set = *weather_set;
	set.cloud_map           = nullptr;
	if (cloud_map_suspend || cloud_cell <= 0 || set.clouds.empty() || !cloud_shadows_shown() || params.pixels_per_tile <= 0.0f) {
		return;
	}
	if (!cloud_map) {
		cloud_map = std::make_unique<Shaded_cloud_map>();
	}
	// The game area in world pixels (unwrapped, as light_rows has it).
	Game_window*    gwin = Game_window::get_instance();
	constexpr float tile = static_cast<float>(c_tilesize);
	const float wx0 = (static_cast<float>(params.scroll_tx) + static_cast<float>(params.scroll_px) / params.pixels_per_tile) * tile;
	const float wy0 = (static_cast<float>(params.scroll_ty) + static_cast<float>(params.scroll_py) / params.pixels_per_tile) * tile;
	const int   vx0 = static_cast<int>(std::floor(wx0));
	const int   vy0 = static_cast<int>(std::floor(wy0));
	const int   vw  = static_cast<int>(std::ceil(static_cast<float>(gwin->get_width()) * tile / params.pixels_per_tile)) + 1;
	const int   vh  = static_cast<int>(std::ceil(static_cast<float>(gwin->get_height()) * tile / params.pixels_per_tile)) + 1;
	// Lifted pixels are looked up shifted up to the margin; a rebuild adds twice
	// the inner margin, so scrolling by a screen edge's margin does not rebuild.
	constexpr int     inner = 64;
	const int         blur  = static_cast<int>(std::lround(params.cloud_softness));
	Shaded_cloud_map& map   = *cloud_map;
	const bool fits = cloud_map_valid && cloud_map_hash == cloud_hash && cloud_map_blur == blur && cloud_map_cell == cloud_cell
					  && vx0 >= map.x0 + inner && vy0 >= map.y0 + inner && vx0 + vw <= map.x0 + map.w - inner
					  && vy0 + vh <= map.y0 + map.h - inner;
	if (!fits) {
		const Clock::time_point start = Clock::now();
		Shaded_cpu::build_cloud_map(set, vx0 - 2 * inner, vy0 - 2 * inner, vw + 4 * inner, vh + 4 * inner, cloud_cell, map);
		cloud_map_valid = true;
		cloud_map_hash  = cloud_hash;
		cloud_map_blur  = blur;
		cloud_map_cell  = cloud_cell;
		cloud_map_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
		cloud_map_builds++;
	}
	set.cloud_map = &map;
}

/*
 *  Light the rows of r into levels, in bands on the workers if threaded
 *  and r is big enough, then relight frame's pixels if it is not null.
 *  Returns the number of bands.
 */

int Shaded_light::light_pass(
		const Shaded_rect& r, uint8_t* levels, bool threaded, unsigned char* frame, const Shaded_shadow_set* shadows,
		uint8_t* shadow_out, const Shaded_weather_set* weather, const Shaded_weather_out* wout, const uint8_t* fresh) {
	if (r.w <= 0 || r.h <= 0) {
		return 0;
	}
	if (weather && weather == weather_set.get()) {
		prepare_cloud_map();
	}
	const bool fog_on = params.fog && fog_table.size() == shaded_fog_table_size;
	const int  cols   = (record_blocks_w + shaded_record_block - 1) / shaded_record_block;
	auto       band   = [&](int b, int bands) {
        const int y0 = r.y + r.h * b / bands;
        const int y1 = r.y + r.h * (b + 1) / bands;
        if (!fresh) {
            Shaded_cpu::light_rows(
                    buffers, params, lights.data(), buffers.bin_offsets.data(), buffers.bin_lights.data(), r, y0, y1, levels,
                    shadows, shadow_out, weather, wout, tint_target, light_covers.empty() ? nullptr : light_covers.data());
        }
        // With fresh, only its blocks are lit; the others keep their levels.
        for (int y = y0; fresh && y < y1;) {
            const int      by   = y / shaded_record_block;
            const int      yend = std::min(y1, (by + 1) * shaded_record_block);
            const int      last = (r.x + r.w - 1) / shaded_record_block;
            const uint8_t* row  = fresh + static_cast<size_t>(by) * cols;
            for (int bx = r.x / shaded_record_block; bx <= last;) {
                if (!row[bx]) {
                    bx++;
                    continue;
                }
                int end = bx;
                while (end < last && row[end + 1]) {
                    end++;
                }
                const int x0 = std::max(r.x, bx * shaded_record_block);
                const int x1 = std::min(r.x + r.w, (end + 1) * shaded_record_block);
                Shaded_cpu::light_rows(
                        buffers, params, lights.data(), buffers.bin_offsets.data(), buffers.bin_lights.data(),
                        Shaded_rect{x0, r.y, x1 - x0, r.h}, y, yend, levels, shadows, shadow_out, weather, wout, tint_target,
                        light_covers.empty() ? nullptr : light_covers.data());
                bx = end + 1;
            }
            y = yend;
        }
        if (frame && weather) {
            // The fog table only while there is fog.  A flash is the traced
            // level lift alone: the flash table is not applied, as BG's
            // LIGHTNING palette sends lit browns to DAY's magentas (0x5a).
            Shaded_cpu::apply_weather_rows(
                    buffers, r, y0, y1, levels, remap.data(), wout ? wout->fog : nullptr, fog_on ? fog_table.data() : nullptr,
                    nullptr, nullptr, frame);
        } else if (frame) {
            Shaded_cpu::apply_light_rows(buffers, r, y0, y1, levels, remap.data(), frame);
        }
        if (const Colour_target* ct = colour_target) {
            // The paint's clip can reach past the game area (the scaler's
            // border pixels): the overlay arrays are ov_w x ov_h, so keep to them.
            const Shaded_rect cr = Intersect(r, Shaded_rect{0, 0, ov_w, ov_h});
            if (cr.w > 0 && cr.h > 0 && std::max(y0, cr.y) < std::min(y1, cr.y + cr.h)) {
                const long graded = Shaded_cpu::colour_rows(
                        buffers, cr, std::max(y0, cr.y), std::min(y1, cr.y + cr.h), levels, ct->frame, colour_mul_tab.data(),
                        colour_add_tab.data(), buffers.light_tint.data(), colour_amb_q, ref_pals[0].data(),
                        ct->fog && wout ? wout->fog : nullptr, ct->fog && wout ? wout->fog_amt : nullptr,
                        ct->fog && wout ? wout->fog_lit : nullptr, ct->fog_rgb, ov_w, ov_mul.data(), ov_add.data(), ov_world.data(),
                        wout ? wout->sun : nullptr, ct->sun_gain, ct->lut, ct->lut_strength);
                if (graded > 0) {
                    Lut_look::get().add_pixels(graded);
                }
            }
        }
	};
	// Bands are taken as the workers come free: more bands than threads
	// even out a machine's faster and slower cores.
	const int bands
			= threaded && params.threads > 1 && r.w * r.h >= 4096 ? std::min(params.threads * shaded_bands_per_thread, r.h) : 1;
	if (bands <= 1) {
		band(0, 1);
		return 1;
	}
	if (!workers || workers->size() != params.threads) {
		workers = std::make_unique<Shaded_workers>(params.threads);
	}
	workers->run(bands, [&](int b) {
		band(b, bands);
	});
	return bands;
}

void Shaded_light::run_bands(int bands, const std::function<void(int)>& job) {
	if (bands <= 1) {
		job(0);
		return;
	}
	if (!workers || workers->size() != params.threads) {
		workers = std::make_unique<Shaded_workers>(params.threads);
	}
	workers->run(bands, job);
}

/*
 *  Hash the record blocks under the paints since the last update (all of
 *  them after a scroll, a new buffer or a new game area size).
 */

void Shaded_light::update_record_blocks(int gw, int gh, bool threaded) {
	const int cols = (gw + shaded_record_block - 1) / shaded_record_block;
	const int rows = (gh + shaded_record_block - 1) / shaded_record_block;
	if (gw != record_blocks_w || gh != record_blocks_h) {
		record_blocks.assign(static_cast<size_t>(cols) * rows, 0);
		record_blocks_w  = gw;
		record_blocks_h  = gh;
		record_dirty_all = true;
	}
	Shaded_rect dirty = record_dirty_all ? Shaded_rect{0, 0, gw, gh} : Intersect(record_dirty, Shaded_rect{0, 0, gw, gh});
	record_dirty      = Shaded_rect{};
	record_dirty_all  = false;
	if (dirty.w <= 0 || dirty.h <= 0) {
		return;
	}
	// The objects by what the traces read of them, not by their ids, which
	// a full paint numbers afresh in paint order.
	const size_t count = buffers.objects.size();
	object_keys.resize(count);
	object_key_stale.resize(count, 1);
	for (size_t i = 0; i < count; i++) {
		if (!object_key_stale[i]) {
			continue;
		}
		object_key_stale[i] = 0;
		uint64_t   key      = 14695981039346656037ull;
		const auto own      = reinterpret_cast<uintptr_t>(i < object_owners.size() ? object_owners[i] : nullptr);
		Hash_add(key, static_cast<int32_t>(static_cast<uint64_t>(own) & 0xffffffffu));
		Hash_add(key, static_cast<int32_t>(static_cast<uint64_t>(own) >> 32));
		int32_t words[(sizeof(Shaded_object_record) + sizeof(Shaded_object_volume)) / 4];
		std::memcpy(words, &buffers.objects[i], sizeof(Shaded_object_record));
		std::memcpy(words + sizeof(Shaded_object_record) / 4, &buffers.object_volumes[i], sizeof(Shaded_object_volume));
		for (const int32_t w : words) {
			Hash_add(key, w);
		}
		Hash_add(key, buffers.object_opacity[i] | buffers.object_flags[i] << 8);
		object_keys[i] = key;
	}
	const int bx0 = dirty.x / shaded_record_block;
	const int by0 = dirty.y / shaded_record_block;
	const int bx1 = (dirty.x + dirty.w - 1) / shaded_record_block;
	const int by1 = (dirty.y + dirty.h - 1) / shaded_record_block;
	auto      row = [&](int by) {
        const int y0 = by * shaded_record_block;
        const int y1 = std::min(y0 + shaded_record_block, gh);
        for (int bx = bx0; bx <= bx1; bx++) {
            const int x0   = bx * shaded_record_block;
            const int n    = std::min(x0 + shaded_record_block, gw) - x0;
            uint64_t  hash = 14695981039346656037ull;
            for (int y = y0; y < y1; y++) {
                const int idx = buffers.index(x0, y);
                for (int k = idx; k < idx + n; k++) {
                    const uint16_t id  = buffers.object_ids[k];
                    const uint64_t obj = id == shaded_id_none ? 0 : (id > count ? 1 : object_keys[id - 1]);
                    hash               = (hash
                            ^ (static_cast<uint64_t>(buffers.height_map[k]) | static_cast<uint64_t>(buffers.normal_map[k]) << 16))
                           * 1099511628211ull;
                    hash = (hash ^ obj) * 1099511628211ull;
                }
            }
            record_blocks[static_cast<size_t>(by) * cols + bx] = hash;
        }
	};
	const int block_rows = by1 - by0 + 1;
	const int bands      = threaded && params.threads > 1 && block_rows > 1 ? std::min(params.threads, block_rows) : 1;
	run_bands(bands, [&](int b) {
		for (int by = by0 + block_rows * b / bands; by < by0 + block_rows * (b + 1) / bands; by++) {
			row(by);
		}
	});
}

/*
 *  Hash of the record under r (game pixels, within the area the blocks
 *  cover): the blocks it touches, so it changes whenever the record under
 *  r does.
 */

std::vector<uint64_t> Shaded_light::record_blocks_under(const Shaded_rect& r) const {
	const int             cols = (record_blocks_w + shaded_record_block - 1) / shaded_record_block;
	const int             bx0  = r.x / shaded_record_block;
	const int             by0  = r.y / shaded_record_block;
	const int             bx1  = (r.x + r.w - 1) / shaded_record_block;
	const int             by1  = (r.y + r.h - 1) / shaded_record_block;
	std::vector<uint64_t> out;
	out.reserve(static_cast<size_t>(bx1 - bx0 + 1) * (by1 - by0 + 1));
	for (int by = by0; by <= by1; by++) {
		out.insert(
				out.end(), record_blocks.begin() + static_cast<ptrdiff_t>(by) * cols + bx0,
				record_blocks.begin() + static_cast<ptrdiff_t>(by) * cols + bx1 + 1);
	}
	return out;
}

/*
 *  A light's own part of its shadow cache keys.
 */

Shaded_light::Shadow_key Shaded_light::light_key(const Shaded_light_record& l) const {
	auto q16 = [](float v) {
		return static_cast<int64_t>(std::lround(v * 16.0f));
	};
	return Shadow_key{l.shape,          l.frame, q16(l.x), q16(l.y), q16(l.z), q16(l.radius * params.radius_scale),
					  q16(l.intensity), l.flags};
}

/*
 *  What the light levels of a paint depend on besides the record and the
 *  screen maps: the lights, the grid (the fields) and every parameter but
 *  the ones that do not enter them (the object count, the lit flag, the
 *  Avatar's place, used by the fog only).
 */

uint64_t Shaded_light::levels_key() const {
	Shaded_light_params p = params;
	p.object_count        = 0;
	p.lit                 = 0;
	p.avatar_x = p.avatar_y = p.avatar_z = 0.0f;
	int32_t words[sizeof(Shaded_light_params) / 4];
	std::memcpy(words, &p, sizeof(words));
	uint64_t key = light_hash;
	for (const int32_t w : words) {
		Hash_add(key, w);
	}
	Hash_add(key, shadow_set_on ? 1 : 0);
	Hash_add(key, weather_set_on ? 1 : 0);
	if (weather_set_on && moon_active) {
		// The moons' terms: where they are and their phases (the game minute), how strong after the weather, which casts.
		auto bits = [](float v) {
			int32_t b;
			std::memcpy(&b, &v, sizeof(b));
			return b;
		};
		Hash_add(key, moon_key);
		Hash_add(key, bits(moon_k_bright));
		Hash_add(key, bits(moon_k_fill));
		Hash_add(key, moon_bright);
		Hash_add(key, moon_dim);
		Hash_add(key, moon_shadows ? 1 : 0);
	}
	Hash_add(key, static_cast<int32_t>(Lut_look::get().get_key()));
	Hash_add(key, Shaded_grid::active ? Shaded_grid::active->get_params().generation : -1);    // The fields.
	Hash_add(key, static_cast<int32_t>(covers_hash & 0xffffffffu));
	Hash_add(key, static_cast<int32_t>(covers_hash >> 32));
	return key;
}

/*
 *  Before the light pass of a paint: whether its levels can be kept where
 *  nothing they depend on changed since the last lit paint, and if so
 *  which blocks (shaded_record_block pixels) to light afresh: those whose
 *  record changed, and those that read a cell of a light's map that
 *  differs from the map that light had then (2 cells on, for the
 *  upsampling).  The levels outside a paint's clip are what a full pass
 *  gives (EXULT_SHADED_VERIFY checks it), so the kept ones are too.
 */

bool Shaded_light::plan_relight(bool reuse_wanted, int gw, int gh) {
	paint_key = levels_key();
	if (!reuse_wanted || !levels_valid || paint_key != lit_key || record_blocks_w != gw || record_blocks_h != gh
		|| lit_blocks.size() != record_blocks.size()) {
		return false;
	}
	const int cols = (gw + shaded_record_block - 1) / shaded_record_block;
	const int rows = (gh + shaded_record_block - 1) / shaded_record_block;
	fresh_blocks.assign(record_blocks.size(), 0);
	for (size_t k = 0; k < record_blocks.size(); k++) {
		fresh_blocks[k] = record_blocks[k] != lit_blocks[k] ? 1 : 0;
	}
	auto mark = [&](int x0, int y0, int x1, int y1) {    // Pixels, end exclusive.
		const int bx0 = std::max(Floor_div(x0, shaded_record_block), 0);
		const int by0 = std::max(Floor_div(y0, shaded_record_block), 0);
		const int bx1 = std::min(Floor_div(x1 - 1, shaded_record_block), cols - 1);
		const int by1 = std::min(Floor_div(y1 - 1, shaded_record_block), rows - 1);
		for (int by = by0; by <= by1; by++) {
			std::fill_n(fresh_blocks.begin() + static_cast<ptrdiff_t>(by) * cols + bx0, std::max(bx1 - bx0 + 1, 0), 1);
		}
	};
	if (shadow_set_on) {
		const int res = shadow_set.resolution;
		for (const Shaded_shadow_map& m : shadow_set.maps) {
			const auto               it  = lit_maps.find(light_key(lights[m.light]));
			const Shaded_shadow_map* old = it != lit_maps.end() ? &it->second.map : nullptr;
			if (!old || old->x != m.x || old->y != m.y || old->w != m.w || old->h != m.h) {
				mark(m.x * res - 2 * res, m.y * res - 2 * res, (m.x + m.w) * res + 2 * res, (m.y + m.h) * res + 2 * res);
				continue;
			}
			const uint8_t* now = shadow_set.map_data.data() + m.offset;
			const uint8_t* was = it->second.data.data();
			int            i0 = m.w, j0 = m.h, i1 = -1, j1 = -1;
			for (int j = 0; j < m.h; j++) {
				const size_t at = static_cast<size_t>(j) * m.w;
				if (std::memcmp(now + at, was + at, static_cast<size_t>(m.w)) == 0) {
					continue;
				}
				j0 = std::min(j0, j);
				j1 = j;
				for (int i = 0; i < m.w; i++) {
					if (now[at + i] != was[at + i]) {
						i0 = std::min(i0, i);
						i1 = std::max(i1, i);
					}
				}
			}
			if (i1 >= 0) {
				mark((m.x + i0) * res - 2 * res, (m.y + j0) * res - 2 * res, (m.x + i1 + 1) * res + 2 * res,
					 (m.y + j1 + 1) * res + 2 * res);
			}
		}
	}
	return true;
}

/*
 *  After the light pass of a paint: what its levels were lit from.
 */

void Shaded_light::remember_lit(bool valid, int gw, int gh) {
	levels_valid = valid && record_blocks_w == gw && record_blocks_h == gh;
	lit_key      = paint_key;
	lit_blocks   = record_blocks;
	if (!shadow_set_on) {
		lit_maps.clear();
		return;
	}
	std::set<Shadow_key> present;
	for (const Shaded_light_record& l : lights) {
		present.insert(light_key(l));
	}
	for (auto it = lit_maps.begin(); it != lit_maps.end();) {
		it = present.count(it->first) ? std::next(it) : lit_maps.erase(it);
	}
	for (const Shaded_shadow_map& m : shadow_set.maps) {
		Lit_map& lm = lit_maps[light_key(lights[m.light])];
		lm.map      = m;
		lm.data.assign(
				shadow_set.map_data.begin() + m.offset, shadow_set.map_data.begin() + m.offset + static_cast<size_t>(m.w) * m.h);
	}
}

/*
 *  The last used version of a light's map whose key differs from key only
 *  in the record hash, over the same cells and light rectangle; null if
 *  none.
 */

const Shaded_light::Shadow_cache_entry* Shaded_light::older_map(
		const Shadow_key& key, const Shaded_shadow_map& m, const Shaded_rect& lr, int gw, int gh) const {
	constexpr size_t          record_part = shadow_base_size + 1;    // After the light hash.
	const Shadow_key          base(key.begin(), key.begin() + shadow_base_size);
	const Shadow_cache_entry* best = nullptr;
	for (auto it = map_cache.lower_bound(base); it != map_cache.end() && std::equal(base.begin(), base.end(), it->first.begin());
		 ++it) {
		const Shadow_key&         k = it->first;
		const Shadow_cache_entry& e = it->second;
		if (k.size() != key.size() || k[shadow_base_size] != key[shadow_base_size]
			|| !std::equal(k.begin() + record_part + 1, k.end(), key.begin() + record_part + 1) || e.raw.empty() || e.map.x != m.x
			|| e.map.y != m.y || e.map.w != m.w || e.map.h != m.h || e.rect.x != lr.x || e.rect.y != lr.y || e.rect.w != lr.w
			|| e.rect.h != lr.h || e.area_w != gw || e.area_h != gh) {
			continue;
		}
		if (!best || e.used > best->used) {
			best = &e;
		}
	}
	return best;
}

/*
 *  Start map m (to be built) from an older version of it: its values
 *  before the blur are kept where no changed record block can reach
 *  (Far_side from the light, 2 pixels more for the rounding of the trace
 *  samples), and the rest is traced again (build 2).  Each kept cell's
 *  value depends only on the record under it and on the line from it to
 *  the light, which are the same, so the map is the one a full trace
 *  gives.
 */

void Shaded_light::retrace_changes(
		const Shadow_cache_entry& older, const Shaded_light_record& l, const Shaded_rect& lr, Shaded_shadow_set& set,
		Shaded_shadow_map& m, Shadow_stats& stats) {
	const std::vector<uint64_t> now = record_blocks_under(lr);
	if (now.size() != older.blocks.size() || older.raw.size() != static_cast<size_t>(m.w) * m.h) {
		return;
	}
	const int res  = set.resolution;
	const int bx0  = lr.x / shaded_record_block;
	const int by0  = lr.y / shaded_record_block;
	const int cols = (lr.x + lr.w - 1) / shaded_record_block - bx0 + 1;
	float     lx, ly;
	Light_pixel(params, l, lx, ly);
	// The receiver pixel of each map column and row (Cell_pixel).
	std::vector<int> px(static_cast<size_t>(m.w)), py(static_cast<size_t>(m.h));
	for (int i = 0; i < m.w; i++) {
		px[static_cast<size_t>(i)] = std::clamp((m.x + i) * res + res / 2, 0, std::max(set.area_w - 1, 0));
	}
	for (int j = 0; j < m.h; j++) {
		py[static_cast<size_t>(j)] = std::clamp((m.y + j) * res + res / 2, 0, std::max(set.area_h - 1, 0));
	}
	set.trace_mask.resize(set.map_data.size(), 0);
	uint8_t*      mask    = set.trace_mask.data() + m.offset;
	constexpr int no_clip = 1 << 20;    // Not clipped to the light's rectangle.
	constexpr int slack   = 2;
	long          marked  = 0;
	int           mx0 = m.w, my0 = m.h, mx1 = -1, my1 = -1;
	for (size_t k = 0; k < now.size(); k++) {
		if (now[k] == older.blocks[k]) {
			continue;
		}
		const int bx = bx0 + static_cast<int>(k) % cols;
		const int by = by0 + static_cast<int>(k) / cols;
		const int x  = bx * shaded_record_block;
		const int y  = by * shaded_record_block;
		int       x0 = no_clip, x1 = -no_clip, y0 = no_clip, y1 = -no_clip;
		Far_side(lx, x - slack, x + shaded_record_block + slack, -no_clip, no_clip, 0, x0, x1);
		Far_side(ly, y - slack, y + shaded_record_block + slack, -no_clip, no_clip, 0, y0, y1);
		for (int j = 0; j < m.h; j++) {
			if (py[static_cast<size_t>(j)] < y0 || py[static_cast<size_t>(j)] >= y1) {
				continue;
			}
			for (int i = 0; i < m.w; i++) {
				if (px[static_cast<size_t>(i)] < x0 || px[static_cast<size_t>(i)] >= x1) {
					continue;
				}
				uint8_t& cell = mask[static_cast<size_t>(j) * m.w + i];
				if (!cell) {
					cell = 1;
					marked++;
					mx0 = std::min(mx0, i);
					my0 = std::min(my0, j);
					mx1 = std::max(mx1, i);
					my1 = std::max(my1, j);
				}
			}
		}
	}
	if (marked == static_cast<long>(m.w) * m.h) {
		return;    // All of it: a plain build.
	}
	// The cells traced again start as a new map's do (no light, no trace).
	uint8_t* data = set.map_data.data() + m.offset;
	for (size_t k = 0; k < older.raw.size(); k++) {
		data[k] = mask[k] ? 255 : older.raw[k];
	}
	m.build              = 2;
	retrace_box[m.light] = marked > 0 ? Shaded_rect{m.x + mx0, m.y + my0, mx1 - mx0 + 1, my1 - my0 + 1} : Shaded_rect{};
	stats.maps_partial++;
	stats.cells_kept += static_cast<long>(m.w) * m.h - marked;
}

uint64_t Shaded_light::record_hash(const Shaded_rect& r) const {
	const int cols = (record_blocks_w + shaded_record_block - 1) / shaded_record_block;
	const int bx0  = r.x / shaded_record_block;
	const int by0  = r.y / shaded_record_block;
	const int bx1  = (r.x + r.w - 1) / shaded_record_block;
	const int by1  = (r.y + r.h - 1) / shaded_record_block;
	uint64_t  hash = 14695981039346656037ull;
	for (int by = by0; by <= by1; by++) {
		for (int bx = bx0; bx <= bx1; bx++) {
			hash = (hash ^ record_blocks[static_cast<size_t>(by) * cols + bx]) * 1099511628211ull;
		}
	}
	return hash;
}

/*
 *  Trace the shadows the lights cast into rectangle r: grid fields around
 *  each light and screen maps over r (grown for the upsampling), reusing
 *  cached ones whose inputs are unchanged when use_cache.  False if there
 *  are no shadows to apply.
 */

bool Shaded_light::shadow_pass(const Shaded_rect& r, Shaded_shadow_set& set, bool threaded, bool use_cache, Shadow_stats& stats) {
	stats = Shadow_stats{};
	if (!shadows_wanted() || r.w <= 0 || r.h <= 0) {
		return false;
	}
	// Timers for the parts of the pass (EXULT_SHADED_TIMING).
	auto tick = [this]() {
		return timing ? Clock::now() : Clock::time_point();
	};
	auto since = [](const Clock::time_point& t) {
		return std::chrono::duration<double, std::micro>(Clock::now() - t).count();
	};
	Shaded_grid*            grid       = Shaded_grid::active;
	const Clock::time_point sync_start = tick();
	if (grid) {
		grid->sync();
	}
	if (timing) {
		stats.sync_us = since(sync_start);
	}
	const Shaded_grid_volume* vol        = grid && grid->get_volume().size_x > 0 ? &grid->get_volume() : nullptr;
	Game_window*              gwin       = Game_window::get_instance();
	const int                 gw         = gwin->get_width();
	const int                 gh         = gwin->get_height();
	const bool                use_screen = shadow_parts != shaded_shadow_parts_grid;
	const bool                use_grid   = shadow_parts != shaded_shadow_parts_screen && vol;
	const bool                ray        = use_grid && shadow_grid_ray;
	const bool                use_fields = use_grid && !ray;
	const int                 res        = params.shadow_resolution;
	const int                 generation = grid ? grid->get_params().generation : 0;
	set.resolution                       = res;
	set.area_w                           = gw;
	set.area_h                           = gh;
	set.grid_tx                          = vol ? vol->origin_tx : 0;
	set.grid_ty                          = vol ? vol->origin_ty : 0;
	set.screen                           = use_screen ? 1 : 0;
	set.ray_grid                         = ray ? 1 : 0;
	set.strength                         = params.shadow_strength;
	set.light_map.assign(lights.size(), -1);
	set.light_field.assign(lights.size(), -1);
	set.light_boxes.assign(lights.size(), Shaded_light_box{});
	for (size_t i = 0; i < lights.size(); i++) {
		if (lights[i].flags & (shaded_light_carried | shaded_light_mounted)) {
			continue;    // Held: the bearer is not in the grid.  Mounted: out of its object's box.
		}
		const Game_object& owner = *light_objects[i];
		const Tile_coord   t     = owner.get_tile();
		const Shape_info&  info  = owner.get_info();
		const int          frame = owner.get_framenum();
		Shaded_light_box&  box   = set.light_boxes[i];
		box.lo[0]                = static_cast<float>(t.tx + 1 - info.get_3d_xtiles(frame));
		box.lo[1]                = static_cast<float>(t.ty + 1 - info.get_3d_ytiles(frame));
		box.lo[2]                = static_cast<float>(t.tz);
		box.hi[0]                = static_cast<float>(t.tx + 1);
		box.hi[1]                = static_cast<float>(t.ty + 1);
		box.hi[2]                = static_cast<float>(t.tz + info.get_3d_height());
		box.valid                = 1;
	}
	set.maps.clear();
	set.fields.clear();
	set.map_data.clear();
	set.field_data.clear();
	set.trace_mask.clear();
	retrace_box.assign(lights.size(), Shaded_rect{});
	set.light_cells.assign(lights.size(), Shaded_rect{});
	if (use_cache) {
		shadow_paints++;
	}
	// The generation is in every field key and only moves forward, so the
	// fields of an older one can never be hit again.
	if (use_fields && generation != field_generation) {
		field_cache.clear();
		field_generation = generation;
	}
	const Shaded_rect       grown{r.x - 2 * res, r.y - 2 * res, r.w + 4 * res, r.h + 4 * res};
	std::vector<Shadow_key> field_keys;    // Of the fields and maps built.
	std::vector<Shadow_key> map_keys;
	auto                    q16 = [](float v) {
        return static_cast<int64_t>(std::lround(v * 16.0f));
	};
	if (use_cache && (use_screen || ray)) {
		const Clock::time_point blocks_start = tick();
		update_record_blocks(gw, gh, threaded);
		if (timing) {
			stats.hash_us += since(blocks_start);
		}
	}
	std::set<Shadow_key> on_screen;    // The lights whose maps are kept.
	for (size_t i = 0; i < lights.size(); i++) {
		const Shaded_light_record& l  = lights[i];
		const Shaded_rect          lr = Shaded_cpu::light_screen_rect(params, l, gw, gh);
		if (lr.w <= 0) {
			continue;
		}
		const float      radius = l.radius * params.radius_scale;
		const Shadow_key base   = light_key(l);
		static_assert(shadow_base_size == 8);
		if (use_cache) {
			on_screen.insert(base);
		}
		if (use_screen || ray) {
			const int lx0 = Floor_div(lr.x, res);
			const int ly0 = Floor_div(lr.y, res);
			set.light_cells[i]
					= Shaded_rect{lx0, ly0, Floor_div(lr.x + lr.w - 1, res) - lx0 + 1, Floor_div(lr.y + lr.h - 1, res) - ly0 + 1};
		}
		if (Intersect(lr, r).w <= 0) {
			continue;
		}
		stats.lights++;
		if (l.flags & shaded_light_glow) {
			continue;    // A glow casts no shadows: no map, no field.
		}
		if (use_fields && !(l.flags & shaded_light_directional)) {
			// The cells within reach of the light, clipped to the grid.
			const float lx  = Shaded_wrap_delta(l.x - static_cast<float>(vol->origin_tx));
			const float ly  = Shaded_wrap_delta(l.y - static_cast<float>(vol->origin_ty));
			const float zlo = (l.flags & shaded_light_area) ? l.z - 1.0f : l.z - radius / params.tiles_per_lift;
			const float zhi = (l.flags & shaded_light_area) ? l.z + params.area_height : l.z + radius / params.tiles_per_lift;
			const int   x0  = std::max(static_cast<int>(std::floor(lx - radius)), 0);
			const int   y0  = std::max(static_cast<int>(std::floor(ly - radius)), 0);
			const int   z0  = std::max(static_cast<int>(std::floor(zlo)), 0);
			const int   x1  = std::min(static_cast<int>(std::floor(lx + radius)), vol->size_x - 1);
			const int   y1  = std::min(static_cast<int>(std::floor(ly + radius)), vol->size_y - 1);
			const int   z1  = std::min(static_cast<int>(std::floor(zhi)), vol->size_z - 1);
			if (x0 <= x1 && y0 <= y1 && z0 <= z1) {
				Shaded_shadow_field f;
				f.x               = x0;
				f.y               = y0;
				f.z               = z0;
				f.w               = x1 - x0 + 1;
				f.h               = y1 - y0 + 1;
				f.d               = z1 - z0 + 1;
				f.light           = static_cast<int32_t>(i);
				f.offset          = static_cast<uint32_t>(set.field_data.size());
				const size_t size = static_cast<size_t>(f.w) * f.h * f.d;
				Shadow_key   key  = base;
				key.insert(key.end(), {generation, vol->origin_tx, vol->origin_ty, x0, y0, z0, f.w, f.h, f.d});
				const auto hit = use_cache ? field_cache.find(key) : field_cache.end();
				if (hit != field_cache.end() && hit->second.data.size() == size) {
					const Clock::time_point copy_start = tick();
					set.field_data.insert(set.field_data.end(), hit->second.data.begin(), hit->second.data.end());
					if (timing) {
						stats.copy_us += since(copy_start);
					}
					hit->second.used = shadow_paints;
					stats.fields_reused++;
				} else {
					set.field_data.resize(set.field_data.size() + size);
					f.build = 1;
					stats.fields_built++;
					if (use_cache) {
						field_keys.push_back(std::move(key));
					}
				}
				set.light_field[i] = static_cast<int32_t>(set.fields.size());
				set.fields.push_back(f);
			}
		}
		if (!use_screen && !ray) {
			continue;
		}
		// Map cells over the light's rectangle within the grown paint; with
		// the cache, over all of it, so that the next paint (a full one
		// too) can reuse it.
		const Shaded_rect need = use_cache ? lr : Intersect(lr, grown);
		if (need.w <= 0) {
			continue;
		}
		const int         cx0 = Floor_div(need.x, res);
		const int         cy0 = Floor_div(need.y, res);
		const int         cx1 = Floor_div(need.x + need.w - 1, res);
		const int         cy1 = Floor_div(need.y + need.h - 1, res);
		Shaded_shadow_map m;
		m.x     = cx0;
		m.y     = cy0;
		m.w     = cx1 - cx0 + 1;
		m.h     = cy1 - cy0 + 1;
		m.light = static_cast<int32_t>(i);
		Shadow_key key;
		if (use_cache) {
			// The record where the traces can look: the light's rectangle.
			const Clock::time_point hash_start = tick();
			const uint64_t          hash       = record_hash(lr);
			const Clock::time_point key_start  = tick();
			if (timing) {
				stats.hash_us += std::chrono::duration<double, std::micro>(key_start - hash_start).count();
				// Which part of the key moved since this light's last key?
				Key_parts parts;
				parts.light_hash = static_cast<int64_t>(light_hash);
				parts.record     = static_cast<int64_t>(hash);
				parts.scroll     = {params.scroll_tx, params.scroll_ty, params.scroll_px, params.scroll_py};
				if (last_key_parts.size() > 4096) {
					last_key_parts.clear();    // Moving lights add keys.
				}
				const auto [last, fresh] = last_key_parts.try_emplace(base, parts);
				if (fresh) {
					key_new++;
				} else {
					const bool dl = last->second.light_hash != parts.light_hash;
					const bool dr = last->second.record != parts.record;
					const bool ds = last->second.scroll != parts.scroll;
					key_same += (!dl && !dr && !ds) ? 1 : 0;
					key_light += dl ? 1 : 0;
					key_record += dr ? 1 : 0;
					key_scroll += ds ? 1 : 0;
					key_only_light += (dl && !dr && !ds) ? 1 : 0;
					key_only_scroll += (ds && !dl && !dr) ? 1 : 0;
					key_only_ls += (dl && ds && !dr) ? 1 : 0;
					last->second = parts;
				}
			}
			key = base;
			key.insert(
					key.end(), {static_cast<int64_t>(light_hash),
								static_cast<int64_t>(hash),
								params.scroll_tx,
								params.scroll_ty,
								params.scroll_px,
								params.scroll_py,
								res,
								params.shadow_lights,
								params.shadow_cheap,
								params.shadow_steps,
								q16(params.shadow_softness * 256.0f),
								q16(params.shadow_bias * 256.0f),
								q16(params.facing_min * 256.0f),
								q16(params.area_height),
								set.screen,
								set.ray_grid,
								ray ? generation : 0,
								ray ? vol->origin_tx : 0,
								ray ? vol->origin_ty : 0,
								params.rounded,
								params.roof_seams});
			if (timing) {
				stats.key_us += since(key_start);
			}
		}
		const auto hit = use_cache ? map_cache.find(key) : map_cache.end();
		if (hit != map_cache.end() && hit->second.map.x <= m.x && hit->second.map.y <= m.y
			&& hit->second.map.x + hit->second.map.w >= m.x + m.w && hit->second.map.y + hit->second.map.h >= m.y + m.h) {
			m.x                                = hit->second.map.x;
			m.y                                = hit->second.map.y;
			m.w                                = hit->second.map.w;
			m.h                                = hit->second.map.h;
			m.offset                           = static_cast<uint32_t>(set.map_data.size());
			const Clock::time_point copy_start = tick();
			set.map_data.insert(set.map_data.end(), hit->second.data.begin(), hit->second.data.end());
			if (timing) {
				stats.copy_us += since(copy_start);
			}
			hit->second.used = shadow_paints;
			stats.maps_reused++;
		} else {
			m.offset = static_cast<uint32_t>(set.map_data.size());
			m.build  = 1;
			set.map_data.resize(set.map_data.size() + static_cast<size_t>(m.w) * m.h, 255);
			if (use_cache) {
				if (const Shadow_cache_entry* older = older_map(key, m, lr, gw, gh)) {
					retrace_changes(*older, l, lr, set, m, stats);
				}
				map_keys.push_back(std::move(key));
			}
		}
		stats.maps++;
		stats.cells += static_cast<long>(m.w) * m.h;
		set.light_map[i] = static_cast<int32_t>(set.maps.size());
		set.maps.push_back(m);
	}
	const int bands = threaded && params.threads > 1 ? params.threads * shaded_bands_per_thread : 1;
	// Grid fields: bands of field rows across the fields being built.
	const Clock::time_point field_start = Clock::now();
	if (stats.fields_built > 0) {
		run_bands(bands, [&](int b) {
			for (const Shaded_shadow_field& f : set.fields) {
				if (f.build) {
					Shaded_cpu::grid_field_rows(
							*vol, params, lights[f.light], set.light_boxes[f.light], f, f.h * b / bands, f.h * (b + 1) / bands,
							set.field_data.data());
				}
			}
		});
	}
	const Clock::time_point screen_start = Clock::now();
	stats.field_us                       = std::chrono::duration<double, std::micro>(screen_start - field_start).count();
	// Screen maps: bands of cell rows over all maps being built.
	int cx0 = std::numeric_limits<int>::max(), cy0 = cx0;
	int cx1 = std::numeric_limits<int>::min(), cy1 = cx1;
	for (const Shaded_shadow_map& m : set.maps) {
		const Shaded_rect c = m.build == 2 ? retrace_box[m.light] : Shaded_rect{m.x, m.y, m.w, m.h};
		if (m.build && c.w > 0) {
			cx0 = std::min(cx0, c.x);
			cy0 = std::min(cy0, c.y);
			cx1 = std::max(cx1, c.x + c.w);
			cy1 = std::max(cy1, c.y + c.h);
		}
	}
	if (cx1 > cx0) {
		const Shaded_rect cells{cx0, cy0, cx1 - cx0, cy1 - cy0};
		std::vector<long> traces(static_cast<size_t>(bands), 0);
		std::vector<long> cheaps(static_cast<size_t>(bands), 0);
		run_bands(bands, [&](int b) {
			Shaded_cpu::screen_shadow_rows(
					buffers, params, lights.data(), buffers.bin_offsets.data(), buffers.bin_lights.data(), ray ? vol : nullptr, set,
					cells, cells.y + cells.h * b / bands, cells.y + cells.h * (b + 1) / bands, traces[static_cast<size_t>(b)],
					cheaps[static_cast<size_t>(b)]);
		});
		for (const long n : traces) {
			stats.traces += n;
		}
		for (const long n : cheaps) {
			stats.cheap += n;
		}
	}
	// The values before the blur, for the next version of the map.
	map_raws.clear();
	bool built = false;
	for (const Shaded_shadow_map& m : set.maps) {
		if (m.build) {
			built = true;
			if (use_cache) {
				map_raws.emplace_back(
						set.map_data.begin() + m.offset, set.map_data.begin() + m.offset + static_cast<size_t>(m.w) * m.h);
			}
		}
	}
	if (built) {
		// Soften the screen-space part, keeping to each surface.
		if (use_screen && params.shadow_softness > 0.0f) {
			shadow_scratch.resize(set.map_data.size());
			run_bands(bands, [&](int b) {
				for (const Shaded_shadow_map& m : set.maps) {
					if (m.build) {
						Shaded_cpu::blur_shadow_rows(
								buffers, set, m, m.h * b / bands, m.h * (b + 1) / bands, shadow_scratch.data());
					}
				}
			});
			for (const Shaded_shadow_map& m : set.maps) {
				if (m.build) {
					std::copy_n(shadow_scratch.begin() + m.offset, static_cast<size_t>(m.w) * m.h, set.map_data.begin() + m.offset);
				}
			}
		}
	}
	stats.screen_us = std::chrono::duration<double, std::micro>(Clock::now() - screen_start).count();
	if (!use_cache) {
		return true;
	}
	// Keep what was built; drop fields unused for 64 paints, maps for 8.
	const Clock::time_point store_start = tick();
	size_t                  next        = 0;
	for (const Shaded_shadow_field& f : set.fields) {
		if (f.build) {
			Shadow_cache_entry& entry = field_cache[field_keys[next++]];
			entry.field               = f;
			entry.data.assign(
					set.field_data.begin() + f.offset, set.field_data.begin() + f.offset + static_cast<size_t>(f.w) * f.h * f.d);
			entry.used = shadow_paints;
		}
	}
	next = 0;
	for (const Shaded_shadow_map& m : set.maps) {
		if (m.build) {
			const Shaded_rect   lr    = Shaded_cpu::light_screen_rect(params, lights[m.light], gw, gh);
			Shadow_cache_entry& entry = map_cache[map_keys[next]];
			entry.map                 = m;
			entry.map.build           = 0;
			entry.data.assign(set.map_data.begin() + m.offset, set.map_data.begin() + m.offset + static_cast<size_t>(m.w) * m.h);
			entry.raw    = next < map_raws.size() ? std::move(map_raws[next]) : entry.data;
			entry.blocks = record_blocks_under(lr);
			entry.rect   = lr;
			entry.area_w = gw;
			entry.area_h = gh;
			entry.used   = shadow_paints;
			next++;
		}
	}
	auto age = [this](std::map<Shadow_key, Shadow_cache_entry>& cache, long long limit) {
		for (auto it = cache.begin(); it != cache.end();) {
			it = shadow_paints - it->second.used > limit ? cache.erase(it) : std::next(it);
		}
	};
	age(field_cache, 64);
	// The maps of a light on screen are kept (the last 4 used: a flame
	// cycles through a few frames), so that a paint that does not touch it
	// leaves them for the next full one; the others go after 8 paints.
	for (auto it = map_cache.begin(); it != map_cache.end();) {
		std::vector<decltype(it)> group;
		auto                      end = it;
		while (end != map_cache.end() && std::equal(it->first.begin(), it->first.begin() + shadow_base_size, end->first.begin())) {
			group.push_back(end++);
		}
		const Shadow_key base(it->first.begin(), it->first.begin() + shadow_base_size);
		if (on_screen.count(base) != 0) {
			std::sort(group.begin(), group.end(), [](const auto& a, const auto& b) {
				return a->second.used > b->second.used;
			});
			for (size_t k = shadow_versions_kept; k < group.size(); k++) {
				map_cache.erase(group[k]);
			}
		} else {
			for (const auto& g : group) {
				if (shadow_paints - g->second.used > 8) {
					map_cache.erase(g);
				}
			}
		}
		it = end;
	}
	if (timing) {
		stats.copy_us += since(store_start);
	}
	return true;
}

/*
 *  The shadow self-checks for the dump info, over rectangle r of the paint
 *  just lit with shadow_set.
 */

void Shaded_light::check_shadows(const Shaded_rect& r) {
	std::ostringstream out;
	const char*        parts
			= shadow_parts == shaded_shadow_parts_screen ? "screen" : (shadow_parts == shaded_shadow_parts_grid ? "grid" : "both");
	out << "shadows " << (shadow_set_on ? "on" : "off") << " res " << params.shadow_resolution << " lights " << params.shadow_lights
		<< " cheap " << params.shadow_cheap << " strength " << params.shadow_strength << " softness " << params.shadow_softness
		<< " parts " << parts << " grid " << (shadow_grid_ray ? "ray" : "field") << " cache " << (shadow_cache ? "on" : "off")
		<< "\n";
	if (!shadow_set_on) {
		shadow_info = out.str();
		return;
	}
	const Shadow_stats& st = shadow_stats;
	out << "shadow lights traced " << st.lights << " maps " << st.maps << " cells " << st.cells << " fields built "
		<< st.fields_built << " reused " << st.fields_reused << "\n"
		<< "shadow maps reused " << st.maps_reused << " screen traces " << st.traces << " cheap walks " << st.cheap << " field_us "
		<< st.field_us << " screen_us " << st.screen_us << "\n";
	auto same_in = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
		for (int y = r.y; y < r.y + r.h; y++) {
			const int idx = buffers.index(r.x, y);
			if (!std::equal(a.begin() + idx, a.begin() + idx + r.w, b.begin() + idx)) {
				return false;
			}
		}
		return true;
	};
	// The same weather terms as the paint's pass.
	const Shaded_weather_set* weather = weather_set_on ? weather_set.get() : nullptr;
	// One thread, no caches: the same levels and shadow shares.
	Shaded_shadow_set    single;
	Shadow_stats         single_stats;
	std::vector<uint8_t> levels(buffers.light_levels);
	std::vector<uint8_t> shares(buffers.shadow_levels);
	if (shadow_pass(r, single, false, false, single_stats)) {
		light_pass(r, levels.data(), false, nullptr, &single, shares.data(), weather);
	}
	const bool threads_same = same_in(levels, buffers.light_levels) && same_in(shares, buffers.shadow_levels);
	out << "check shadows threads identical " << (threads_same ? "yes" : "no") << " (" << params.threads << " threads, no cache)\n";
	// Strength 0 must give the levels without shadows; with shadows no
	// pixel may be brighter than without.
	std::vector<uint8_t> unshadowed(buffers.light_levels);
	light_pass(r, unshadowed.data(), false, nullptr, nullptr, nullptr, weather);
	Shaded_shadow_set none = shadow_set;
	none.strength          = 0.0f;
	std::vector<uint8_t> zero(buffers.light_levels);
	light_pass(r, zero.data(), false, nullptr, &none, nullptr, weather);
	out << "check shadows strength0 identical " << (same_in(zero, unshadowed) ? "yes" : "no") << "\n";
	long brighter = 0, darker = 0;
	for (int y = r.y; y < r.y + r.h; y++) {
		const int idx = buffers.index(r.x, y);
		for (int i = idx; i < idx + r.w; i++) {
			brighter += buffers.light_levels[i] > unshadowed[i] ? 1 : 0;
			darker += buffers.light_levels[i] < unshadowed[i] ? 1 : 0;
		}
	}
	out << "check shadows darker violations " << brighter << " (pixels darkened " << darker << ")\n";
	// The grid fields against a grid ray per pixel and light, over about
	// 2000 lit pixels.
	const Shaded_grid* grid = Shaded_grid::active;
	if (shadow_set.fields.empty() || !grid) {
		out << "check grid field error not measured (no fields)\n";
		shadow_info = out.str();
		return;
	}
	const Shaded_grid_volume& vol = grid->get_volume();
	// The pixels some light with a field reaches, then 2000 spread evenly
	// over them.
	auto field_lights = [&](int x, int y, const std::function<void(int, const Shaded_point&)>& visit) {
		const int     idx  = buffers.index(x, y);
		const uint8_t face = buffers.facing_map[idx] & shaded_face_mask;
		if (face == shaded_face_none) {
			return;
		}
		const Shaded_point   p   = Pixel_world(buffers, params, x, y);
		const Shaded_normalf n   = Shaded_pixel_normal(buffers, idx, face);
		const int            id  = buffers.object_ids[idx];
		const int            bin = std::clamp(y / params.bin_size, 0, params.bins_y - 1) * params.bins_x
						+ std::clamp(x / params.bin_size, 0, params.bins_x - 1);
		for (uint32_t k = buffers.bin_offsets[bin]; k < buffers.bin_offsets[bin + 1]; k++) {
			const int                  li = buffers.bin_lights[k];
			const Shaded_light_record& l  = lights[li];
			if (shadow_set.light_field[li] >= 0 && !(id != shaded_id_none && l.object_id == id)
				&& Unshadowed(params, l, p, n) > 0.0f) {
				visit(li, p);
			}
		}
	};
	std::vector<std::pair<int, int>> lit;
	for (int y = r.y; y < r.y + r.h; y++) {
		for (int x = r.x; x < r.x + r.w; x++) {
			bool reached = false;
			field_lights(x, y, [&reached](int, const Shaded_point&) {
				reached = true;
			});
			if (reached) {
				lit.emplace_back(x, y);
			}
		}
	}
	const size_t samples = std::min<size_t>(lit.size(), 2000);
	long         pairs = 0, off = 0;
	for (size_t i = 0; i < samples; i++) {
		const auto [x, y] = lit[i * lit.size() / samples];
		field_lights(x, y, [&](int li, const Shaded_point& p) {
			const float traced = Shaded_cpu::grid_transmittance(vol, lights[li], shadow_set.light_boxes[li], p);
			const float field  = Shaded_cpu::shadow_grid_at(shadow_set, shadow_set.fields[shadow_set.light_field[li]], p);
			pairs++;
			off += std::abs(traced - field) > 0.5f ? 1 : 0;
		});
	}
	const long pixels = static_cast<long>(samples);
	out << "check grid field error " << (pairs > 0 ? 100.0 * static_cast<double>(off) / static_cast<double>(pairs) : 0.0) << "% of "
		<< pairs << " (pixel, light) pairs at " << pixels << " lit pixels (of " << lit.size() << ")\n";
	shadow_info = out.str();
}

/*
 *  The weather state and self-checks for the dump info, over rectangle r
 *  of the paint just lit.
 */

void Shaded_light::check_weather(const Shaded_rect& r) {
	std::ostringstream          out;
	const Shaded_weather_input& in  = *weather_input;
	const Shaded_weather_set&   set = *weather_set;
	out << "weather " << (weather_wanted() ? "on" : "off") << " active " << (weather_set_on ? "yes" : "no") << " clouds "
		<< set.clouds.size() << " (effect " << (in.clouds_effect ? "yes" : "no") << ", " << in.clouds.size() << " reported) fog "
		<< (in.fog ? "yes" : "no") << " rain " << (in.rain ? "yes" : "no") << " snow " << (in.snow ? "yes" : "no") << " flash "
		<< (params.flash > 0.0f ? flash_count : 0) << " overcast " << params.overcast << "\n"
		<< "night_tint " << params.night_tint << " ambient_y " << ambient_y << "\n"
		<< "weather cloud_shadows " << params.cloud_shadows << " cloud_softness " << params.cloud_softness << " overcast_soften "
		<< params.overcast_soften << " fade " << params.fog_fade << " shadow strength " << params.shadow_strength << " softness "
		<< params.shadow_softness << " (config " << shadow_strength_config << ", " << shadow_softness_config << ")\n"
		<< "weather sky map " << set.open_w << "x" << set.open_h << " at " << set.open_tx << "," << set.open_ty << " grid "
		<< (set.grid ? "yes" : "no") << " masks " << set.masks.size() << " (" << set.mask_data.size() << " bytes)\n";
	const long scroll_x = static_cast<long>(params.scroll_tx) * c_tilesize + params.scroll_px;
	const long scroll_y = static_cast<long>(params.scroll_ty) * c_tilesize + params.scroll_py;
	for (size_t i = 0; i < set.clouds.size(); i++) {
		const Shaded_cloud&      c = set.clouds[i];
		const Shaded_cloud_mask& m = set.masks[static_cast<size_t>(c.mask)];
		out << "cloud " << i << " world px " << c.wx << "," << c.wy << " screen " << static_cast<long>(c.wx) - scroll_x << ","
			<< static_cast<long>(c.wy) - scroll_y << " mask " << c.mask << " " << m.w << "x" << m.h << " at " << m.x0 << "," << m.y0
			<< "\n";
	}
	if (!weather_set_on) {
		out << "check weather not measured (no weather terms this paint)\n";
		weather_info = out.str();
		return;
	}
	// Covered pixels (no sky, no flash) must light exactly as without the
	// weather: one thread, the same shadows.  With the sun on, the sun's
	// own terms are part of both (it is not weather): the plain pass keeps
	// them over the same sky map and has the weather's terms off.
	std::vector<uint8_t> plain(buffers.light_levels);
	if (params.sun_active) {
		const Shaded_light_params saved = params;
		params.cloud_shadows            = 0.0f;
		params.overcast                 = 0.0f;
		params.fog                      = 0;
		params.flash                    = 0.0f;
		params.precipitation            = 0;
		light_pass(r, plain.data(), false, nullptr, shadow_set_on ? &shadow_set : nullptr, nullptr, weather_set.get());
		params = saved;
	} else {
		light_pass(r, plain.data(), false, nullptr, shadow_set_on ? &shadow_set : nullptr, nullptr);
	}
	long        outdoor = 0, covered = 0, violations = 0, fogged = 0;
	long        flash_lit = 0, flash_shadowed = 0, flash_covered = 0;    // Faces turned to the flash.
	double      sky_sum    = 0;
	const float flash_l[3] = {params.flash_x, params.flash_y, params.flash_z * params.tiles_per_lift};
	long        particles = 0, relit = 0;    // Drop and flake pixels, and those lit apart.
	for (int y = r.y; y < r.y + r.h; y++) {
		const int idx = buffers.index(r.x, y);
		for (int i = idx; i < idx + r.w; i++) {
			fogged += buffers.fog_codes[i] != 0 ? 1 : 0;
			if (buffers.particle_mask[i] != 0) {
				particles++;
				relit += plain[i] != buffers.light_levels[i] ? 1 : 0;
			}
			const uint8_t face = buffers.facing_map[i] & shaded_face_mask;
			if (face == shaded_face_none) {
				continue;
			}
			if (params.flash > 0.0f) {
				const Shaded_normalf n = Shaded_pixel_normal(buffers, i, face);
				if (n.x * flash_l[0] + n.y * flash_l[1] + n.z * flash_l[2] > 0.0f) {
					const bool lit = buffers.flash_levels[i] != 0;
					flash_lit += lit ? 1 : 0;
					flash_shadowed += lit ? 0 : 1;
					flash_covered += lit && buffers.sky_levels[i] == 0 ? 1 : 0;
				}
			}
			if (buffers.sky_levels[i] == 0) {
				// Nor any fog under cover.
				covered++;
				violations += (buffers.flash_levels[i] == 0 && plain[i] != buffers.light_levels[i]) || buffers.fog_codes[i] != 0
									  ? 1
									  : 0;
			} else {
				outdoor++;
				sky_sum += buffers.sky_levels[i];
			}
		}
	}
	out << "weather fog " << (params.fog ? "on" : "off") << " mix " << params.fog_mix << " colour " << fog_colour[0] << ","
		<< fog_colour[1] << "," << fog_colour[2] << " fogged px " << fogged << " avatar " << params.avatar_x << ","
		<< params.avatar_y << "," << params.avatar_z << "\n";
	if (params.flash > 0.0f) {
		// Faces turned to the flash: lit by it, or in its shadow; and
		// those lit under cover (through an opening).
		out << "weather flash " << flash_count << " dir " << params.flash_x << "," << params.flash_y << "," << params.flash_z
			<< " lit px " << flash_lit << " shadowed px " << flash_shadowed << " (lit under cover " << flash_covered << ") traces "
			<< flash_traces << " flash_us " << flash_pass_us << "\n";
	}
	out << "weather precipitation "
		<< (in.rain   ? "rain"
			: in.snow ? "snow"
					  : "none")
		<< " (" << (params.precipitation ? "on" : "off") << ") particle px " << particles << " relit " << relit << "\n";
	if (moon_active) {
		out << "moons on";
		for (size_t i = 0; i < moon_states.size() && i < moon_data.moons.size(); i++) {
			out << (i ? ", " : " ") << moon_data.moons[i].name << " phase " << moon_states[i].phase << " illum "
				<< moon_states[i].illum << " up " << moon_states[i].up << (static_cast<int>(i) == moon_bright ? " (traced)" : "");
		}
		out << " k " << moon_k_bright << " fill " << moon_k_fill << " shadows " << (moon_shadows ? "yes" : "no")
			<< " ceiling builds " << moon_builds << " build_us " << moon_prep_us << "\n";
	} else {
		out << "moons off (" << (moon_data.empty() ? (moon_enabled ? "no moons.txt" : "disabled") : "none up") << ")\n";
	}
	if (params.sun_active) {
		out << "sun on hour " << sun_hour << " up " << sun_up << " dir " << params.sun_x << "," << params.sun_y << ","
			<< params.sun_z << " slope " << params.sun_slope << " fade " << params.sun_fade << " k " << params.sun_k << " shade "
			<< params.sun_shade << " indoor " << params.sun_indoor << " face " << params.sun_face << " beams " << params.sun_beams
			<< " soft " << params.sun_soft << " reach " << params.day_reach << " ceilings " << set.sun_ceiling.size() << " builds "
			<< sun_builds << " build_us " << sun_prep_us << "\n";
	} else {
		out << "sun off (" << (sun_wanted() ? "not up or in a dungeon" : "disabled") << ")\n";
	}
	out << "weather outdoor mean sky " << (outdoor > 0 ? sky_sum / static_cast<double>(outdoor) : 0.0) << "\n"
		<< "check weather indoor violations " << violations << " (outdoor px " << outdoor << ", covered px " << covered << ")\n";
	weather_info = out.str();
}

/*
 *  EXULT_SHADED_VERIFY: after a lit paint, light the whole game area afresh
 *  (one thread, no cache, record as it is) and count the pixels where the
 *  levels the window was lit with differ.  A partial paint that left a
 *  stale shadow shows up here.  The levels are compared, not the frame:
 *  the frame is the unlit pixel remapped by the level.
 */

/*
 *  EXULT_SHADED_LIGHTBENCH=n: on the 40th full paint with weather, the light pass of the whole area again n times on the
 *  same record (levels and weather outputs, no frame), and the fastest and median times printed.  A tool for measuring the
 *  pass itself apart from the load on the machine.
 */
void Shaded_light::bench_light_pass() {
	Game_window*              gwin = Game_window::get_instance();
	const Shaded_rect         all{0, 0, gwin->get_width(), gwin->get_height()};
	Shaded_shadow_set         fresh;
	Shadow_stats              stats;
	const bool                shadowed = shadow_pass(all, fresh, true, false, stats);
	const Shaded_weather_set* weather  = weather_set.get();
	const size_t              n        = buffers.light_levels.size();
	std::vector<uint8_t>      levels(n), sky(n), fog(n), amt(n), lit(n), flash(n);
	const Shaded_weather_out  out{sky.data(), fog.data(), flash.data(), amt.data(), lit.data()};
	std::vector<uint32_t>     tint(n, shaded_default_tint);
	tint_target = colour_painted ? tint.data() : nullptr;
	std::vector<double> us;
	for (int i = 0; i < lightbench_reps; i++) {
		const Clock::time_point start = Clock::now();
		light_pass(all, levels.data(), true, nullptr, shadowed ? &fresh : nullptr, nullptr, weather, &out);
		us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
	}
	tint_target = nullptr;
	std::sort(us.begin(), us.end());
	std::cout << "SHADED-LIGHTBENCH: pixels=" << all.w * all.h << " threads=" << params.threads << " reps=" << us.size()
			  << " min_us=" << us.front() << " median_us=" << us[us.size() / 2] << " fast=" << (fast_paths ? 1 : 0) << std::endl;
}

void Shaded_light::verify_paint() {
	Game_window* gwin = Game_window::get_instance();
	if (weather_set_on && params.flash > 0.0f) {
		verify_skipped++;    // A flash map covers the paint's rectangle only.
		return;
	}
	const Shaded_rect         all{0, 0, gwin->get_width(), gwin->get_height()};
	Shaded_shadow_set         fresh;
	Shadow_stats              fresh_stats;
	std::vector<uint8_t>      levels(buffers.light_levels);
	const bool                shadowed = shadow_pass(all, fresh, false, false, fresh_stats);    // As a full paint would.
	const Shaded_weather_set* weather  = weather_set_on ? weather_set.get() : nullptr;
	std::vector<uint32_t>     fresh_tint;
	if (colour_painted) {
		fresh_tint.assign(buffers.light_tint.size(), shaded_default_tint);
		tint_target = fresh_tint.data();
	}
	light_pass(all, levels.data(), false, nullptr, shadowed ? &fresh : nullptr, nullptr, weather);
	tint_target = nullptr;
	long bad    = 0;
	for (int y = all.y; y < all.y + all.h; y++) {
		const int idx = buffers.index(all.x, y);
		for (int i = idx; i < idx + all.w; i++) {
			bad += levels[i] != buffers.light_levels[i] ? 1 : 0;
		}
	}
	if (weather_set_on && weather_set->cloud_map) {
		// The same paint lit with the per-pixel cover: levels that differ, and
		// the map's cover error over the view.
		const Shaded_cloud_map& map = *weather_set->cloud_map;
		std::vector<uint8_t>    plain(buffers.light_levels);
		cloud_map_suspend = true;
		light_pass(all, plain.data(), false, nullptr, shadowed ? &fresh : nullptr, nullptr, weather);
		cloud_map_suspend      = false;
		weather_set->cloud_map = &map;
		cloud_cmp_paints++;
		for (int y = all.y; y < all.y + all.h; y++) {
			const int idx = buffers.index(all.x, y);
			for (int i = idx; i < idx + all.w; i++) {
				const long long d = std::abs(static_cast<long long>(plain[i]) - static_cast<long long>(levels[i]));
				cloud_cmp_px += d != 0 ? 1 : 0;
				cloud_cmp_max_level = std::max(cloud_cmp_max_level, d);
			}
		}
		// EXULT_SHADED_CLOUD_COMPARE_DUMP=dir: grey images of the levels (per-pixel, map,
		// difference x 64) of the 20th checked paint and every 100th after it.
		static const char* dump_dir_env = std::getenv("EXULT_SHADED_CLOUD_COMPARE_DUMP");
		if (dump_dir_env && *dump_dir_env && (cloud_cmp_paints == 20 || cloud_cmp_paints % 100 == 0)) {
#ifdef HAVE_PNG_H
			const int                  top = std::max(params.level_count - 1, 1);
			std::vector<unsigned char> a(static_cast<size_t>(all.w) * all.h * 3), b(a), c(a);
			for (int y = 0; y < all.h; y++) {
				const int idx = buffers.index(all.x, all.y + y);
				for (int x = 0; x < all.w; x++) {
					const auto o  = (static_cast<size_t>(y) * all.w + x) * 3;
					const int  pl = plain[idx + x], lv = levels[idx + x];
					const auto ga = static_cast<unsigned char>(pl * 255 / top);
					const auto gb = static_cast<unsigned char>(lv * 255 / top);
					const auto gc = static_cast<unsigned char>(std::min(std::abs(pl - lv) * 64, 255));
					for (int k = 0; k < 3; k++) {
						a[o + k] = ga;
						b[o + k] = gb;
						c[o + k] = gc;
					}
				}
			}
			const std::string base = std::string(dump_dir_env) + "/cmp-" + std::to_string(cloud_cmp_paints);
			Shaded_write_png(base + "-perpixel.png", all.w, all.h, false, a);
			Shaded_write_png(base + "-map.png", all.w, all.h, false, b);
			Shaded_write_png(base + "-diff.png", all.w, all.h, false, c);
			// The cover itself over the map's rectangle: per pixel, map, and their difference x 4.
			Shaded_weather_set cover_set;
			cover_set.clouds    = weather_set->clouds;
			cover_set.masks     = weather_set->masks;
			cover_set.mask_data = weather_set->mask_data;
			std::vector<unsigned char> ca(static_cast<size_t>(map.w) * map.h * 3), cb(ca), cc(ca);
			for (int y = 0; y < map.h; y++) {
				for (int x = 0; x < map.w; x++) {
					const auto  wx = static_cast<float>(map.x0 + x);
					const auto  wy = static_cast<float>(map.y0 + y);
					const float pa = Shaded_cloud_cover(cover_set, Shaded_point{wx / 8.0f, wy / 8.0f, 0.0f});
					const float pb = map.sample(wx, wy);
					const auto  o  = (static_cast<size_t>(y) * map.w + x) * 3;
					const auto  g1 = static_cast<unsigned char>(std::clamp(pa, 0.0f, 1.0f) * 255.0f);
					const auto  g2 = static_cast<unsigned char>(std::clamp(pb, 0.0f, 1.0f) * 255.0f);
					const auto  g3 = static_cast<unsigned char>(std::clamp(std::abs(pa - pb) * 4.0f, 0.0f, 1.0f) * 255.0f);
					for (int k = 0; k < 3; k++) {
						ca[o + k] = g1;
						cb[o + k] = g2;
						cc[o + k] = g3;
					}
				}
			}
			Shaded_write_png(base + "-cover-perpixel.png", map.w, map.h, false, ca);
			Shaded_write_png(base + "-cover-map.png", map.w, map.h, false, cb);
			Shaded_write_png(base + "-cover-diff.png", map.w, map.h, false, cc);
#endif
		}
		Shaded_weather_set no_map;
		no_map.clouds    = weather_set->clouds;
		no_map.masks     = weather_set->masks;
		no_map.mask_data = weather_set->mask_data;
		for (int y = 0; y < map.h; y += 3) {
			for (int x = 0; x < map.w; x += 3) {
				const auto   wx     = static_cast<float>(map.x0 + x);
				const auto   wy     = static_cast<float>(map.y0 + y);
				const float  want   = Shaded_cloud_cover(no_map, Shaded_point{wx / 8.0f, wy / 8.0f, 0.0f});
				const double err    = std::abs(static_cast<double>(map.sample(wx, wy)) - static_cast<double>(want));
				cloud_cmp_cover_max = std::max(cloud_cmp_cover_max, err);
				cloud_cmp_cover_sum += err;
				cloud_cmp_cover_n++;
			}
		}
	}
	if (fast_paths && weather_set_on) {
		// The shortcuts against the plain loops, on the whole area: every weather output, not only the levels.
		const size_t n = buffers.light_levels.size();

		struct Outputs {
			std::vector<uint8_t> levels, sky, fog, amt, lit, flash;

			explicit Outputs(size_t n) : levels(n), sky(n), fog(n), amt(n), lit(n), flash(n) {}

			Shaded_weather_out out() {
				return Shaded_weather_out{sky.data(), fog.data(), flash.data(), amt.data(), lit.data()};
			}
		};

		Outputs                  fast(n), plain(n);
		std::vector<uint32_t>    tint_fast(n, shaded_default_tint), tint_plain(n, shaded_default_tint);
		const Shaded_weather_out fast_out = fast.out(), plain_out = plain.out();
		tint_target = tint_fast.data();
		light_pass(all, fast.levels.data(), false, nullptr, shadowed ? &fresh : nullptr, nullptr, weather, &fast_out);
		fast_paths                     = false;
		weather_set->cloud_cells.valid = false;
		weather_set->sun_fast          = false;
		const bool moon_fast           = moon_pass && moon_pass->set.sun_fast;
		if (moon_pass) {
			moon_pass->set.sun_fast = false;    // The moon's trace takes the sun's shortcut too.
		}
		tint_target = tint_plain.data();
		light_pass(all, plain.levels.data(), false, nullptr, shadowed ? &fresh : nullptr, nullptr, weather, &plain_out);
		fast_paths  = true;
		tint_target = nullptr;
		Shaded_build_cloud_cells(*weather_set);
		weather_set->sun_fast = true;
		if (moon_pass) {
			moon_pass->set.sun_fast = moon_fast;
		}
		long differ = 0;
		for (int y = all.y; y < all.y + all.h; y++) {
			const int idx = buffers.index(all.x, y);
			for (int i = idx; i < idx + all.w; i++) {
				differ += (fast.levels[i] != plain.levels[i] || fast.sky[i] != plain.sky[i] || fast.fog[i] != plain.fog[i]
						   || fast.amt[i] != plain.amt[i] || fast.lit[i] != plain.lit[i] || fast.flash[i] != plain.flash[i]
						   || tint_fast[i] != tint_plain[i])
								  ? 1
								  : 0;
			}
		}
		verify_fast_paints++;
		verify_fast_bad_px += differ;
	}
	verify_paints++;
	verify_bad_paints += bad > 0 ? 1 : 0;
	verify_bad_px += bad;
	if (colour_painted && ov_w == gwin->get_width()) {
		// The overlay texels the fresh levels give, against those sent (where
		// nothing was painted over the unlit world).
		const auto*  frame = static_cast<const unsigned char*>(Game_window::get_instance()->get_win()->get_draw_surface()->pixels);
		const size_t n     = static_cast<size_t>(ov_w) * ov_h;
		std::vector<uint32_t> fresh_mul(n), fresh_add(n);
		std::vector<uint8_t>  fresh_world(n);
		const int             fog_rgb[3]
				= {static_cast<int>(std::lround(std::clamp(fog_colour[0], 0.0f, 63.0f) * 255.0f / 63.0f)),
				   static_cast<int>(std::lround(std::clamp(fog_colour[1], 0.0f, 63.0f) * 255.0f / 63.0f)),
				   static_cast<int>(std::lround(std::clamp(fog_colour[2], 0.0f, 63.0f) * 255.0f / 63.0f))};
		Shaded_cpu::colour_rows(
				buffers, all, all.y, all.y + all.h, levels.data(), frame, colour_mul_tab.data(), colour_add_tab.data(),
				fresh_tint.data(), colour_amb_q, ref_pals[0].data(),
				params.fog && fog_table.size() == shaded_fog_table_size && weather_set_on ? buffers.fog_codes.data() : nullptr,
				params.fog && fog_table.size() == shaded_fog_table_size && weather_set_on ? buffers.fog_amount.data() : nullptr,
				params.fog && fog_table.size() == shaded_fog_table_size && weather_set_on ? buffers.fog_light.data() : nullptr,
				fog_rgb, ov_w, fresh_mul.data(), fresh_add.data(), fresh_world.data(),
				sun_colour_on && sun_gains_active() && weather_set_on ? buffers.sun_levels.data() : nullptr,
				sun_colour_on && sun_gains_active() ? sun_gains : nullptr, Lut_look::get().get_table(),
				Lut_look::get().get_strength());
		for (int y = all.y; y < all.y + all.h; y++) {
			const int idx = buffers.index(all.x, y);
			for (int x = 0; x < all.w; x++) {
				const size_t at = static_cast<size_t>(y) * ov_w + x;
				if (frame[idx + x] == ov_world[at] && (fresh_mul[at] != ov_mul[at] || fresh_add[at] != ov_add[at])) {
					verify_colour_bad_px++;
				}
			}
		}
	}
}

void Shaded_light::finish_paint(Image_window8& win, bool full) {
	recorded = nullptr;
	if (!finish_due) {
		return;
	}
	finish_due                    = false;
	const Clock::time_point start = Clock::now();
	// Due a dump?  Wanted on a full paint; full paints can be rare (the
	// game repaints only dirty areas), so after a second's wait a partial
	// paint does: the record outside its clip is still that of the frame.
	bool due = false;
	if (!dump_dir.empty()) {
		if (!clock_started && full) {
			clock_started = true;
			first_paint   = start;
		}
		if (clock_started && dump_next < dump_at.size()) {
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(start - first_paint).count();
			due           = ms >= dump_at[dump_next] && (full || ms >= dump_at[dump_next] + 1000);
		}
	}
	// The first full paints of lightning flashes are dumped too, as 100 on
	// (EXULT_SHADED_DUMP_FLASH).
	const bool flash_dump  = !due && !dump_dir.empty() && flash_dumps_left > 0 && full && lit_active && params.flash > 0.0f;
	const bool checks      = due || flash_dump;
	const int  dump_number = flash_dump ? shaded_flash_dump_first + flash_dumps_taken : static_cast<int>(dump_next);
	// The pass runs while lighting is active, for the light views and for
	// dumps; it relights the frame only while active and not viewing unlit.
	const auto view  = static_cast<Shaded_view>(params.view);
	const bool apply = lit_active && view != Shaded_view::unlit && remap.size() == shaded_remap_size;
	const bool pass  = lit_active || view == Shaded_view::light || view == Shaded_view::unlit || view == Shaded_view::shadow
					  || view == Shaded_view::weather || due;
	auto* frame = static_cast<unsigned char*>(win.get_draw_surface()->pixels);
	params.lit  = apply ? 1 : 0;
	// With the overlay the frame stays unlit; the levels go to the overlay.
	const bool colour_pass = apply && colour_mode && view == Shaded_view::normal && ov_w > 0
							 && colour_mul_tab.size() == shaded_remap_size && !ov_mul.empty() && !ref_pals.empty()
							 && buffers.light_tint.size() == buffers.light_levels.size();
	Colour_target colour_info{
			frame,
			{0, 0, 0},
			params.fog && fog_table.size() == shaded_fog_table_size,
			sun_colour_on && sun_gains_active() ? sun_gains : nullptr,
			Lut_look::get().get_table(),
			Lut_look::get().get_strength()
    };
	for (int k = 0; k < 3; k++) {
		colour_info.fog_rgb[k] = static_cast<int>(std::lround(std::clamp(fog_colour[k], 0.0f, 63.0f) * 255.0f / 63.0f));
	}
	relit_pixels = 0;
	unlit_frame.clear();
	if (checks && apply) {
		unlit_frame.assign(frame, frame + buffers.height_map.size());
	}
	int bands      = 0;
	shadow_set_on  = false;
	weather_set_on = false;
	const Shaded_weather_out wout{
			buffers.sky_levels.data(),   buffers.fog_codes.data(),
			buffers.flash_levels.data(), buffers.fog_amount.data(),
			buffers.fog_light.data(),    sun_colour_on && sun_gains_active() ? buffers.sun_levels.data() : nullptr};
	// The Relit tier: with the world recorded, the GPU lights it at the show; the CPU passes are skipped.
	const bool relit_pass
			= relit_route && apply && colour_mode && view == Shaded_view::normal && ov_w > 0 && !ov_world.empty() && !checks;
	if (pass) {
		// The lights' own objects, as recorded in this frame (0 = not painted).
		for (size_t i = 0; i < lights.size(); i++) {
			const auto it       = object_index.find(light_objects[i]);
			const int  id       = it != object_index.end() ? it->second : shaded_id_none;
			lights[i].object_id = id == shaded_id_overflow ? shaded_id_none : id;
		}
		find_covers();
		Game_window* gwin  = Game_window::get_instance();
		params.light_count = static_cast<int32_t>(lights.size());
		params.bins_x      = (gwin->get_width() + params.bin_size - 1) / params.bin_size;
		params.bins_y      = (gwin->get_height() + params.bin_size - 1) / params.bin_size;
		double shadow_us   = 0;
		if (relit_pass) {
			levels_valid = false;    // The levels are not made, so no later paint may keep them.
			relit_record(clip.y, clip.y + clip.h, clip.x, clip.x + clip.w);
		} else {
			switch (backend()) {
			case Shaded_backend::gpu:    // backend() falls back to CPU.
			case Shaded_backend::cpu: {
				Shaded_cpu::build_bins(params, lights, buffers.bin_offsets, buffers.bin_lights);
				const Clock::time_point shadow_start = Clock::now();
				shadow_set_on                        = shadow_pass(clip, shadow_set, true, shadow_cache, shadow_stats);
				shadow_us = std::chrono::duration<double, std::micro>(Clock::now() - shadow_start).count();
				if (!shadow_set_on) {    // The shadow view shows no shadow.
					for (int y = clip.y; y < clip.y + clip.h; y++) {
						std::fill_n(buffers.shadow_levels.begin() + buffers.index(clip.x, y), clip.w, 255);
					}
				}
				prepare_weather_pass();
				if (weather_set_on && params.flash > 0.0f) {
					flash_pass(clip);
				} else {
					weather_set->flash_map = -1;
					flash_pass_us          = 0;
				}
				if (!weather_set_on) {    // No weather: open sky, no fog, no flash.
					for (int y = clip.y; y < clip.y + clip.h; y++) {
						const int idx = buffers.index(clip.x, y);
						std::fill_n(buffers.sky_levels.begin() + idx, clip.w, 255);
						std::fill_n(buffers.fog_codes.begin() + idx, clip.w, 0);
						std::fill_n(buffers.fog_amount.begin() + idx, clip.w, 0);
						std::fill_n(buffers.fog_light.begin() + idx, clip.w, 0);
						std::fill_n(buffers.flash_levels.begin() + idx, clip.w, 0);
					}
				}
				// Keep the levels where nothing they depend on changed.
				Game_window* gw = Game_window::get_instance();
				if (!shadow_set_on) {
					update_record_blocks(gw->get_width(), gw->get_height(), true);
				}
				const bool painted = clip.w > 0 && clip.h > 0;    // Else nothing is lit, and nothing changes.
				const bool keep    = painted
								  && plan_relight(
										  apply && view == Shaded_view::normal && (!weather_set_on || moon_only) && !checks,
										  gw->get_width(), gw->get_height());
				colour_target = colour_pass ? &colour_info : nullptr;
				tint_target   = colour_pass ? buffers.light_tint.data() : nullptr;
				colour_amb_q  = std::clamp(
                        static_cast<int>(
                                std::lround(params.ambient_level * static_cast<float>(std::max(params.level_count - 1, 1)))),
                        0, std::max(params.level_count - 1, 1));
				bands = light_pass(
						clip, buffers.light_levels.data(), true, apply && !colour_pass ? frame : nullptr,
						shadow_set_on ? &shadow_set : nullptr, shadow_set_on ? buffers.shadow_levels.data() : nullptr,
						weather_set_on ? weather_set.get() : nullptr, weather_set_on ? &wout : nullptr,
						keep ? fresh_blocks.data() : nullptr);
				colour_target  = nullptr;
				tint_target    = nullptr;
				colour_painted = colour_pass && clip.w > 0 && clip.h > 0;
				if (timing && keep) {
					reuse_paints++;
					reuse_px_clip += static_cast<double>(clip.w) * clip.h;
					const int cols = (gw->get_width() + shaded_record_block - 1) / shaded_record_block;
					for (int by = clip.y / shaded_record_block; by <= (clip.y + clip.h - 1) / shaded_record_block; by++) {
						for (int bx = clip.x / shaded_record_block; bx <= (clip.x + clip.w - 1) / shaded_record_block; bx++) {
							if (fresh_blocks[static_cast<size_t>(by) * cols + bx]) {
								const Shaded_rect b = Intersect(
										Shaded_rect{
												bx * shaded_record_block, by * shaded_record_block, shaded_record_block,
												shaded_record_block},
										clip);
								reuse_px_fresh += static_cast<double>(b.w) * b.h;
							}
						}
					}
				}
				if (painted) {
					remember_lit(
							apply && view == Shaded_view::normal && (!weather_set_on || moon_only), gw->get_width(),
							gw->get_height());
				}
				break;
			}
			}
		}
		if (apply) {
			lit_hash       = light_hash;
			lit_sliders    = slider_values();
			lit_cloud_hash = cloud_hash;
			lit_fog_track  = params.fog ? fog_track : std::array<int, 6>{-1, -1, -1, -1, -1, -1};
			lit_grid       = Shaded_grid::active ? Shaded_grid::active->get_params().generation : -1;
		}
		if (timing) {
			// The light pass without the shadows, which are timed apart.
			const double us = std::chrono::duration<double, std::micro>(Clock::now() - start).count() - shadow_us - flash_pass_us;
			light_passes++;
			all_light_us += us;
			if (full) {
				full_light_passes++;
				full_light_us += us;
			}
			if (shadow_set_on) {
				shadow_passes++;
				all_shadow_us += shadow_us;
				shadow_field_us += shadow_stats.field_us;
				shadow_screen_us += shadow_stats.screen_us;
				shadow_cache_hits += shadow_stats.fields_reused + shadow_stats.maps_reused;
				maps_built_total += shadow_stats.maps - shadow_stats.maps_reused;
				maps_reused_total += shadow_stats.maps_reused;
				fields_built_total += shadow_stats.fields_built;
				fields_reused_total += shadow_stats.fields_reused;
				all_shadow_timers.add(shadow_stats, shadow_us);
				if (full) {
					full_shadow_passes++;
					full_shadow_us += shadow_us;
					full_shadow_timers.add(shadow_stats, shadow_us);
				}
			}
		}
		// The flash has been painted: it may end now.
		// (The Relit tier skips the CPU weather pass but shows the flash all the same.)
		flash_shown = flash_shown || (flash_on && (weather_set_on || relit_pass) && params.flash > 0.0f);
	}
	if (!pass) {
		levels_valid = false;
	}
	if (verify_on && pass && apply && !checks) {
		verify_paint();
	}
	if (lightbench_reps > 0 && pass && apply && !checks && full && weather_set_on && ++lightbench_paints == 40) {
		bench_light_pass();
	}
	if (checks) {
		// The threaded pass must give what one thread does.
		if (bands > 1) {
			std::vector<uint8_t>     single(buffers.light_levels);
			std::vector<uint8_t>     single_sky(buffers.sky_levels);
			std::vector<uint8_t>     single_fog(buffers.fog_codes);
			std::vector<uint8_t>     single_amt(buffers.fog_amount);
			std::vector<uint8_t>     single_lit(buffers.fog_light);
			std::vector<uint8_t>     single_flash(buffers.flash_levels);
			const Shaded_weather_out single_out{
					single_sky.data(), single_fog.data(), single_flash.data(), single_amt.data(), single_lit.data()};
			light_pass(
					clip, single.data(), false, nullptr, shadow_set_on ? &shadow_set : nullptr, nullptr,
					weather_set_on ? weather_set.get() : nullptr, weather_set_on ? &single_out : nullptr);
			bool same = true;
			for (int y = clip.y; y < clip.y + clip.h && same; y++) {
				const int idx = buffers.index(clip.x, y);
				same          = std::equal(single.begin() + idx, single.begin() + idx + clip.w, buffers.light_levels.begin() + idx)
					   && std::equal(single_sky.begin() + idx, single_sky.begin() + idx + clip.w, buffers.sky_levels.begin() + idx)
					   && std::equal(single_fog.begin() + idx, single_fog.begin() + idx + clip.w, buffers.fog_codes.begin() + idx)
					   && std::equal(single_amt.begin() + idx, single_amt.begin() + idx + clip.w, buffers.fog_amount.begin() + idx)
					   && std::equal(single_lit.begin() + idx, single_lit.begin() + idx + clip.w, buffers.fog_light.begin() + idx)
					   && std::equal(
							   single_flash.begin() + idx, single_flash.begin() + idx + clip.w, buffers.flash_levels.begin() + idx);
			}
			thread_check = std::string("check threads identical ") + (same ? "yes" : "no") + " (" + std::to_string(params.threads)
						   + " threads, " + std::to_string(bands) + " bands)";
		} else {
			thread_check = "check threads not compared (" + std::to_string(params.threads) + " threads, " + std::to_string(bands)
						   + " band)";
		}
		if (!unlit_frame.empty()) {
			for (int y = clip.y; y < clip.y + clip.h; y++) {
				const int idx = buffers.index(clip.x, y);
				for (int i = idx; i < idx + clip.w; i++) {
					relit_pixels += unlit_frame[i] != frame[i] ? 1 : 0;
				}
			}
		}
		check_shadows(clip);
		check_weather(clip);
		dump(win, dump_number, false, full);
		thread_check.clear();
		shadow_info.clear();
		weather_info.clear();
	}
	if (view != Shaded_view::normal && view != Shaded_view::unlit) {
		uint8_t lut[lut_size];
		build_lut(lut);
		switch (backend()) {
		case Shaded_backend::gpu:    // backend() falls back to CPU.
		case Shaded_backend::cpu:
			Shaded_cpu::resolve_view(buffers, params, clip, lut, frame);
			break;
		}
		if (checks) {
			dump(win, dump_number, true, full);
		}
	}
	if (due) {
		dump_next++;
		unlit_frame.clear();
		if (timing) {
			report_timing();
		}
	}
	if (flash_dump) {
		flash_dumps_left--;
		flash_dumps_taken++;
		unlit_frame.clear();
	}
	// A flash that ended before it was painted ends now it has been.
	if (flash_on && flash_shown && flash_end_pending) {
		end_flash();
	}
}

/*
 *  The sun's colour (sun_tint.h): the gains sun r, g, b then shade r, g, b
 *  (256 = unchanged). A change of a few steps repaints the whole game area
 *  once; a smaller one waits, so the colour following the minutes does not
 *  repaint every minute.
 */
void Shaded_light::set_sun_colour(bool on, const int gains[6]) {
	bool changed = on != sun_colour_on;
	int  most    = 0;
	for (int k = 0; k < 6; k++) {
		most = std::max(most, std::abs(gains[k] - sun_gains[k]));
	}
	changed = changed || most >= 3;
	if (!changed) {
		return;
	}
	sun_colour_on = on;
	std::copy(gains, gains + 6, sun_gains);
	if (lit_active) {
		need_full = true;
		Game_window::get_instance()->set_all_dirty();
	}
}

/*
 *  Colour mode: the overlay shows the light when the option is on, lighting
 *  is active, the normal view is shown and the window has a renderer
 *  (EXULT_SHADED_COLOUR=force builds the overlay without one, for dumps).
 *  A change repaints the whole game area: the frame is lit or unlit.
 *  Returns true if the mode changed.
 */
bool Shaded_light::update_colour_mode() {
	Game_window*   gwin   = Game_window::get_instance();
	Image_window8* win    = gwin->get_win();
	const bool     wanted = colour_env == 0 ? false : (colour_env > 0 || colour_option);
	const bool     can    = win && (win->has_renderer() || colour_env == 2);
	const bool     want   = wanted && can && lit_active && static_cast<Shaded_view>(params.view) == Shaded_view::normal
					  && remap.size() == shaded_remap_size && colour_mul_tab.size() == shaded_remap_size;
	// The Relit tier takes over the overlay's job while its pipelines are built and the option is on.
	Gpu_world* relit_gpu = win ? win->relit_world(relit_option) : nullptr;
	if (relit_option) {
		if (relit_gpu == nullptr) {
			relit_log(0, "fallback cpu (no GPU renderer: needs the SDL GPU renderer and scaler_gpu on)");
		} else if (relit_gpu->failed()) {
			relit_log(1, "fallback cpu (" + relit_gpu->error() + ")");
		} else if (!relit_gpu->ready()) {
			relit_log(2, std::string("pipelines building (") + relit_gpu->driver() + "); the CPU path draws meanwhile");
		}
	}
	const bool relit_want = want && relit_gpu != nullptr && relit_gpu->ready();
	if (relit_want != relit_route) {
		relit_set_route(relit_want, win, relit_want ? "pipelines ready" : "not ready");
	}
	const int gw = gwin->get_width();
	const int gh = gwin->get_height();
	if (want && (ov_w != gw || ov_h != gh)) {
		ov_w          = gw;
		ov_h          = gh;
		relit_rebuild = relit_full = true;
		ov_mul.assign(static_cast<size_t>(gw) * gh, 0xff808080u);
		ov_add.assign(static_cast<size_t>(gw) * gh, 0xff000000u);
		ov_world.assign(static_cast<size_t>(gw) * gh, 0);
		need_full = true;
	}
	if (want == colour_mode) {
		return false;
	}
	colour_mode    = want;
	colour_painted = false;
	overlay_sent   = false;
	need_full      = true;
	if (win) {
		if (!want) {
			win->clear_light_overlay();
		}
		// Only lit worlds are shown through the overlay.
		win->set_pre_show(want ? [] { Shaded_light::get().before_show(); } : std::function<void()>());
		if (screen_every > 0) {
			win->set_post_show([] {
				Shaded_light::get().after_show();
			});
		}
	}
	gwin->set_all_dirty();
	return true;
}

/*
 *  At the end of a paint with overlay texels: their rows go to the window
 *  at the next show.
 */
void Shaded_light::finish_overlay(Image_window8& win) {
	ignore_unused_variable_warning(win);
	if (!colour_painted) {
		return;
	}
	colour_painted = false;
	ov_send_y0     = std::min(ov_send_y0, std::max(clip.y, 0));
	ov_send_y1     = std::max(ov_send_y1, std::min(clip.y + clip.h, ov_h));
}

/*
 *  Just before the window shows the frame: the overlay lights the pixels
 *  that hold the unlit world it was made for.  Whatever was drawn over the
 *  world since (text, a dragged shape, the map, the crystal ball), in a
 *  paint or outside one, differs from it and stays as it is.  Gumps draw
 *  into their own layers, composited above the overlay.  (Comparing with a
 *  copy of the world is XCAST3D's idea from Quest of the Companions.)
 */
void Shaded_light::before_show() {
	if (!colour_mode || ov_mul.empty()) {
		return;
	}
	const Clock::time_point show_start = timing ? Clock::now() : Clock::time_point();
	Game_window*            gwin       = Game_window::get_instance();
	Image_window8*          win        = gwin->get_win();
	if (!win || !setup_buffers(*win) || ov_w != gwin->get_width() || ov_h != gwin->get_height()) {
		return;
	}
	if (relit_route) {
		if (relit_show(*win)) {
			return;
		}
		// The GPU gave up: this show is the CPU path's, whole.
		ov_send_y0 = 0;
		ov_send_y1 = ov_h;
	}
	const auto* frame = static_cast<const unsigned char*>(win->get_draw_surface()->pixels);
	int         y0 = ov_send_y0, y1 = ov_send_y1;
	for (int y = 0; y < ov_h; y++) {
		const unsigned char* row = frame + buffers.index(0, y);
		uint8_t*             was = ov_world.data() + static_cast<size_t>(y) * ov_w;
		if (std::memcmp(row, was, static_cast<size_t>(ov_w)) == 0) {
			continue;
		}
		bool changed = false;
		for (int x = 0; x < ov_w; x++) {
			const size_t at = static_cast<size_t>(y) * ov_w + x;
			if (row[x] != was[x] && (ov_mul[at] != 0xff808080u || ov_add[at] != 0xff000000u)) {
				ov_mul[at] = 0xff808080u;
				ov_add[at] = 0xff000000u;
				changed    = true;
			}
		}
		if (changed) {
			y0 = std::min(y0, y);
			y1 = std::max(y1, y + 1);
		}
	}
	if (colour_resend) {
		y0 = 0;
		y1 = ov_h;
	}
	colour_resend = false;
	ov_send_y0    = ov_h;
	ov_send_y1    = 0;
	if (y1 > y0 || !overlay_sent) {
		overlay_sent = win->set_light_overlay(
				ov_mul.data(), ov_add.data(), 0, 0, ov_w, ov_h, overlay_sent ? y0 : 0, overlay_sent ? y1 : ov_h);
	}
	if (timing) {
		overlay_shows++;
		overlay_show_us += std::chrono::duration<double, std::micro>(Clock::now() - show_start).count();
	}
}

/*
 *  EXULT_SHADED_SCREEN_EVERY: after a show, now and then, the frame the
 *  renderer presented, even while no game paint runs (a modal map).
 */
void Shaded_light::after_show() {
	Image_window8* win = Game_window::get_instance()->get_win();
	if (screen_every <= 0 || dump_dir.empty() || !win) {
		return;
	}
	const Clock::time_point now = Clock::now();
	if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_screen).count() < screen_every) {
		return;
	}
	last_screen = now;
	std::vector<unsigned char> rgb;
	int                        w = 0, h = 0;
	if (win->read_screen(rgb, w, h)) {
		const std::string name = dump_dir + "/screen-" + std::to_string(screens_taken++) + ".png";
		if (!Shaded_write_png(name, w, h, false, rgb)) {
			std::cout << "SHADED: could not write " << name << std::endl;
		}
	}
}

/*
 *  The Relit tier's part of the log: a line when the state changes (RELIT: ...).
 */
static_assert(Gpu_world_core::light_glow == shaded_light_glow, "the tier's glow flag is the recorder's");
static_assert(Gpu_world_core::light_soft == shaded_light_soft, "the tier's soft flag is the recorder's");

void Shaded_light::relit_log(int state, const std::string& text) {
	if (state == relit_logged) {
		return;
	}
	relit_logged = state;
	std::cout << "RELIT: " << text
			  << std::endl;    // NOLINT(performance-avoid-endl): flushed, the tests read logs of runs that can end in std::_Exit
}

/*
 *  Switches who draws the lit world, the GPU or the CPU path, and says so.  Either way the next paint is a
 *  whole one, and the window's overlay is made again.
 */
void Shaded_light::relit_set_route(bool route, Image_window8* win, const std::string& why) {
	relit_route = route;
	std::cout << "RELIT: " << (route ? "route gpu" : "fallback cpu (" + why + ")")
			  << std::endl;    // NOLINT(performance-avoid-endl): flushed, the tests read logs of runs that can end in std::_Exit
	need_full      = true;
	colour_painted = false;
	overlay_sent   = false;
	levels_valid   = false;
	relit_full = relit_rebuild = true;
	if (win) {
		win->clear_light_overlay();
	}
	Game_window::get_instance()->set_all_dirty();
}

/*
 *  The palette as 768 bytes of RGB, 0 to 255: the one the world is shown with.
 */
void Shaded_light::palette_rgb(std::vector<uint8_t>& out) {
	const Palette* pal       = Game_window::get_instance()->get_pal();
	const int      maxval    = std::max(pal->get_max_val(), 1);
	const bool     use_shown = displayed_pal.size() == 768;
	out.resize(768);
	for (size_t i = 0; i < 256; i++) {
		const int c    = static_cast<int>(i);
		out[3 * i]     = static_cast<uint8_t>((use_shown ? displayed_pal[3 * i] : pal->get_red(c)) * 255 / maxval);
		out[3 * i + 1] = static_cast<uint8_t>((use_shown ? displayed_pal[3 * i + 1] : pal->get_green(c)) * 255 / maxval);
		out[3 * i + 2] = static_cast<uint8_t>((use_shown ? displayed_pal[3 * i + 2] : pal->get_blue(c)) * 255 / maxval);
	}
}

/*
 *  The recorder's buffers for rows y0 to y1 and columns x0 to x1 as the GPU's two planes.
 */
void Shaded_light::relit_convert_rows(int y0, int y1, int x0, int x1) {
	const int count = x1 - x0;
	if (count <= 0) {
		return;
	}
	// Per object (indexed by its id): where it starts above the ground, its material class and whether it is a slab
	// held up on walls.  Worked out from the object's record, so the recorder itself is the same with or without the tier.
	const Environment_core::Data* materials = relit_materials();
	relit_load_shapes();
	Shapes_vga_file* shapes = Shape_manager::get_instance() ? &Shape_manager::get_instance()->get_shapes() : nullptr;
	const int        num    = shapes ? shapes->get_num_shapes() : 0;
	relit_objects.assign(buffers.objects.size() + 1, Gpu_world_core::Pixel_info{});
	relit_any_glow = false;
	for (size_t i = 0; i < buffers.objects.size(); i++) {
		const Shaded_object_record& rec  = buffers.objects[i];
		Gpu_world_core::Pixel_info& info = relit_objects[i + 1];
		info.entry                       = static_cast<uint16_t>(std::clamp(rec.tz * shaded_height_units_per_lift, 0, 0xffff));
		info.raised = rec.tz >= 2 && i < buffers.object_flags.size() && (buffers.object_flags[i] & shaded_object_roof) != 0;
		if (materials && !materials->materials.empty()) {
			info.material = Gpu_world_core::Relit_material(Environment_core::Material_for(*materials, rec.shape, rec.frame));
		}
		// hd_lights.txt: its material first, the glow of a light from its row or the game's light_data brightness.
		const Gpu_world_core::Shape_row row = relit_shapes.Find(rec.shape, rec.frame);
		const int light = rec.shape >= 0 && rec.shape < num ? shapes->get_info(rec.shape).get_object_light(rec.frame) : 0;
		Gpu_world_core::Apply_shape_row(row, light, info);
		info.actor     = rec.shape >= 0 && rec.shape < num && shapes->get_info(rec.shape).is_npc();
		relit_any_glow = relit_any_glow || info.glow > 0;
	}
	// Rows in bands on the light pass's workers (each row reads the recorder and writes its own rows of the planes).
	const int rows  = y1 - y0;
	const int bands = params.threads > 1 && count * rows >= 4096 ? std::min(params.threads * shaded_bands_per_thread, rows) : 1;
	run_bands(bands, [&](int b) {
		std::vector<Gpu_world_core::Pixel_info> row_info(static_cast<size_t>(count));
		std::vector<uint8_t>                    nxy(static_cast<size_t>(count) * 2);
		for (int y = y0 + rows * b / bands; y < y0 + rows * (b + 1) / bands; y++) {
			const int idx = buffers.index(x0, y);
			for (int i = 0; i < count; i++) {
				const uint8_t face = buffers.facing_map[idx + i] & shaded_face_mask;
				const size_t  at2  = static_cast<size_t>(i) * 2;
				if (face == shaded_face_none) {
					nxy[at2] = nxy[at2 + 1] = 128;
				} else {
					// (The east and south faces of a box lean the way the oblique view leans.)
					const Shaded_normalf nrm = Shaded_pixel_normal(buffers, idx + i, face);
					nxy[at2]                 = static_cast<uint8_t>(std::clamp(128 + std::lround(127 * nrm.x), 1L, 255L));
					nxy[at2 + 1]             = static_cast<uint8_t>(std::clamp(128 + std::lround(127 * nrm.y), 1L, 255L));
				}
				const uint16_t id = buffers.object_ids[idx + i];
				row_info[static_cast<size_t>(i)]
						= id != shaded_id_none && id < relit_objects.size() ? relit_objects[id] : Gpu_world_core::Pixel_info{};
			}
			const size_t at = (static_cast<size_t>(y) * ov_w + x0) * 4;
			Gpu_world_core::Make_row(
					count, buffers.facing_map.data() + idx, buffers.height_map.data() + idx, nxy.data(), relit_surface.data() + at,
					relit_normals.data() + at, row_info.data());
		}
	});
}

/*
 *  The material class table of the tier: the environment foundation's when that is on, else environment.txt read
 *  here (only the <PATCH> file; nothing is changed or kept by the environment code).  Null when there is none.
 */
const Environment_core::Data* Shaded_light::relit_materials() {
	if (Environment::wanted()) {
		return &Environment::get().data();
	}
	if (!relit_env_loaded) {
		relit_env_loaded = true;
		relit_env        = Environment_core::Data();
		if (is_system_path_defined("<PATCH>") && U7exists("<PATCH>/environment.txt")) {
			try {
				IFileDataSource in("<PATCH>/environment.txt", true);
				if (in.good()) {
					std::string text;
					in.read(text, in.getAvail());
					std::string error;
					if (!Environment_core::Parse(text, relit_env, &error)) {
						std::cout << "RELIT: <PATCH>/environment.txt ignored, " << error
								  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
					}
				}
			} catch (const std::exception& err) {
				std::cout << "RELIT: could not read <PATCH>/environment.txt: " << err.what()
						  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
			}
		}
	}
	return &relit_env;
}

/*
 *  relit_look.txt: the bundled copy of the game, then <PATCH>/relit_look.txt in its place.  A bad file is named in
 *  the log and left out; with neither the built-in values stay.
 */
void Shaded_light::relit_load_look() {
	const std::string key = Game_key();
	if (relit_look_game == key) {
		return;
	}
	relit_look_game = key;
	relit_look      = Gpu_world_core::Look();
	auto read       = [&](const std::string& text, const char* from) {
        Gpu_world_core::Look look;
        std::string          error;
        if (Gpu_world_core::Parse_look(text, look, &error)) {
            relit_look = look;
            return true;
        }
        std::cout << "RELIT: " << from << " ignored, " << error
                  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
        return false;
	};
	if (game) {
		const str_int_pair& resource = game->get_resource("files/relit_look");
		if (resource.str && *resource.str) {
			IExultDataSource in(resource.str, resource.num);
			if (in.good()) {
				std::string text;
				in.read(text, in.getAvail());
				read(text, "bundled relit_look.txt");
			}
		}
	}
	if (is_system_path_defined("<PATCH>") && U7exists(PATCH_RELIT_LOOK)) {
		try {
			IFileDataSource in(PATCH_RELIT_LOOK, true);
			if (in.good()) {
				std::string text;
				in.read(text, in.getAvail());
				read(text, "<PATCH>/relit_look.txt");
			}
		} catch (const std::exception& err) {
			std::cout << "RELIT: could not read <PATCH>/relit_look.txt: " << err.what()
					  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
		}
	}
}

/*
 *  hd_lights.txt: the bundled copy of the game, then <PATCH>/hd_lights.txt in its place (the whole file).  A bad file is
 *  named in the log and left out; with neither no shape has a row (the environment's class and the recorder's face decide
 *  the material, the game's light_data brightness the glow of a light).
 */
void Shaded_light::relit_load_shapes() {
	const std::string key = Game_key();
	if (relit_shapes_game == key) {
		return;
	}
	relit_shapes_game = key;
	relit_shapes      = Gpu_world_core::Shape_look();
	const std::string tag = Game::get_game_type() == SERPENT_ISLE ? "si" : "bg";
	auto              read = [&](const std::string& text, const char* from) {
        Gpu_world_core::Shape_look look;
        std::string                error;
        if (Gpu_world_core::Parse_shape_look(text, tag, look, &error)) {
            relit_shapes = std::move(look);
            return true;
        }
        std::cout << "RELIT: " << from << " ignored, " << error
                  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
        return false;
	};
	bool patched = false;
	if (is_system_path_defined("<PATCH>") && U7exists(PATCH_HD_LIGHTS)) {
		try {
			IFileDataSource in(PATCH_HD_LIGHTS, true);
			if (in.good()) {
				std::string text;
				in.read(text, in.getAvail());
				patched = read(text, "<PATCH>/hd_lights.txt");
			}
		} catch (const std::exception& err) {
			std::cout << "RELIT: could not read <PATCH>/hd_lights.txt: " << err.what()
					  << std::endl;    // NOLINT(performance-avoid-endl): a flushed log line
		}
	}
	if (!patched && game) {
		const str_int_pair& resource = game->get_resource("files/hd_lights");
		if (resource.str && *resource.str) {
			IExultDataSource in(resource.str, resource.num);
			if (in.good()) {
				std::string text;
				in.read(text, in.getAvail());
				read(text, "bundled hd_lights.txt");
			}
		}
	}
}

/*
 *  The roof map for the GPU from the environment's shelter, for rain and snow kept off sheltered ground and for the
 *  dimming of rooms.  Only with config/video/roof_map/weather on.  The map lies roof_map_w x roof_map_h tiles round the
 *  view; it is made again only when the view nears its edge or the shelter grid was rebuilt, and each time gets a new
 *  serial for the upload.  False: none (an open sky).
 */
bool Shaded_light::relit_build_roof_map(int tiles_x, int tiles_y) {
	using namespace Gpu_world_core;
	Environment& env = Environment::get();
	if (!Environment::weather_wanted() || !env.active()) {
		relit_roof.clear();
		return false;
	}
	env.columns(params.scroll_tx, params.scroll_ty);    // Brings the shelter up to date (once per grid generation).
	const long long builds = env.get_roof_builds();
	const int       margin = 6;
	const bool near_edge
			= relit_roof.empty() || params.scroll_tx - relit_roof_tx < margin || params.scroll_ty - relit_roof_ty < margin
			  || params.scroll_tx + tiles_x > relit_roof_tx + roof_map_w - margin
			  || params.scroll_ty + tiles_y > relit_roof_ty + roof_map_h - margin;
	if (!near_edge && builds == relit_roof_builds) {
		return true;
	}
	relit_roof_builds = builds;
	if (near_edge) {
		relit_roof_tx = params.scroll_tx - (roof_map_w - tiles_x) / 2;
		relit_roof_ty = params.scroll_ty - (roof_map_h - tiles_y) / 2;
	}
	relit_shelter.resize(size_t(roof_map_w) * roof_map_h);
	for (int j = 0; j < roof_map_h; j++) {
		for (int i = 0; i < roof_map_w; i++) {
			relit_shelter[size_t(j) * roof_map_w + size_t(i)] = env.sheltered(relit_roof_tx + i, relit_roof_ty + j) ? 255 : 0;
		}
	}
	relit_roof.resize(2 * roof_map_size);
	// A sheltered tile (a roof or ceiling over its column, not the fade round it) has a roof 12 lifts up.
	Make_roof_map(relit_shelter.data(), roof_map_w, roof_map_h, 255, 12, relit_roof.data());
	relit_roof_serial++;
	return true;
}

/*
 *  The moons of the CPU path's night, as the sky light of the GPU's: the brighter one is traced, the dimmer is the second.
 */
void Shaded_light::relit_fill_moons(Gpu_world_core::Frame_params& fp) {
	if (!moon_active || moon_states.size() != moon_data.moons.size()) {
		return;
	}
	auto fill = [&](int slot, int moon, float light) {
		if (moon < 0 || static_cast<size_t>(moon) >= moon_states.size() || light <= 0.0f) {
			return;
		}
		const Moons::Moon_state& st  = moon_states[static_cast<size_t>(moon)];
		const Moons::Moon_def&   def = moon_data.moons[static_cast<size_t>(moon)];
		if (st.up <= 0.0f) {
			return;
		}
		Gpu_world_core::Moon_in& m = fp.moon[slot];
		m.up                       = true;
		m.dir[0]                   = st.dir_x * std::cos(st.elevation);
		m.dir[1]                   = st.dir_y * std::cos(st.elevation);
		m.dir[2]                   = std::sin(st.elevation);
		m.k                        = std::clamp(light / moon_gain, 0.0f, 1.0f);
		m.rgb[0]                   = static_cast<float>(def.r) / 255.0f;
		m.rgb[1]                   = static_cast<float>(def.g) / 255.0f;
		m.rgb[2]                   = static_cast<float>(def.b) / 255.0f;
	};
	fill(0, moon_bright, moon_k_bright);
	fill(1, moon_dim, moon_k_fill / moon_fill_share);
}

/*
 *  At the end of a paint, for the GPU: the painted rectangle's unlit pixels and recorded planes are kept.
 */
void Shaded_light::relit_record(int y0, int y1, int x0, int x1) {
	Image_window8* win = Game_window::get_instance()->get_win();
	y0                 = std::max(y0, 0);
	y1                 = std::min(y1, ov_h);
	x0                 = std::max(x0, 0);
	x1                 = std::min(x1, ov_w);
	if (!win || y1 <= y0 || x1 <= x0) {
		return;
	}
	const auto* frame = static_cast<const unsigned char*>(win->get_draw_surface()->pixels);
	for (int y = y0; y < y1; y++) {
		std::memcpy(
				ov_world.data() + static_cast<size_t>(y) * ov_w + x0, frame + buffers.index(x0, y), static_cast<size_t>(x1 - x0));
	}
	if (relit_surface.size() == static_cast<size_t>(ov_w) * ov_h * 4 && !relit_rebuild) {
		relit_convert_rows(y0, y1, x0, x1);
	}
	relit_y0 = std::min(relit_y0, y0);
	relit_y1 = std::max(relit_y1, y1);
}

/*
 *  Just before the window shows the frame, with the GPU lighting: the planes and lights go to the GPU, and
 *  the pixels that differ from the record (text, a dragged item) are a patch drawn over the lit world.
 *  False if the GPU gave up: the caller then shows the CPU path's overlay.
 */
bool Shaded_light::relit_show(Image_window8& win) {
	Gpu_world* world = win.relit_world(true);
	if (!world || !world->ready()) {
		relit_set_route(false, &win, world && world->failed() ? world->error() : "pipelines not ready");
		return false;
	}
	const size_t n = static_cast<size_t>(ov_w) * ov_h;
	if (relit_surface.size() != n * 4) {
		relit_surface.assign(n * 4, 0);
		relit_normals.assign(n * 4, 0);
		relit_rebuild = relit_full = true;
	}
	if (relit_patch.size() != n) {
		relit_patch.assign(n, 0);
		relit_patch_rows.assign(static_cast<size_t>(ov_h), 0);
		relit_full = true;
	}
	bool patch_all = relit_full;
	if (colour_resend) {    // Scrolled: the window's textures hold the old position.
		colour_resend = false;
		relit_rebuild = relit_full = patch_all = true;
	}
	if (relit_rebuild) {
		relit_convert_rows(0, ov_h, 0, ov_w);
		relit_rebuild = false;
	}
	std::vector<uint8_t> pal;
	palette_rgb(pal);
	uint32_t pal32[256];
	for (size_t i = 0; i < 256; i++) {
		pal32[i] = 0xff000000u | (uint32_t(pal[3 * i]) << 16) | (uint32_t(pal[3 * i + 1]) << 8) | uint32_t(pal[3 * i + 2]);
	}
	// The patch: where the frame is not the world that was recorded.
	const auto* frame = static_cast<const unsigned char*>(win.get_draw_surface()->pixels);
	int         p0 = ov_h, p1 = 0;
	for (int y = 0; y < ov_h; y++) {
		const unsigned char* row = frame + buffers.index(0, y);
		const uint8_t*       was = ov_world.data() + static_cast<size_t>(y) * ov_w;
		uint32_t*            out = relit_patch.data() + static_cast<size_t>(y) * ov_w;
		if (std::memcmp(row, was, static_cast<size_t>(ov_w)) == 0) {
			if (relit_patch_rows[y]) {
				std::fill(out, out + ov_w, 0u);
				relit_patch_rows[y] = 0;
				p0                  = std::min(p0, y);
				p1                  = std::max(p1, y + 1);
			}
			continue;
		}
		for (int x = 0; x < ov_w; x++) {
			out[x] = row[x] != was[x] ? pal32[row[x]] : 0u;
		}
		relit_patch_rows[y] = 1;
		p0                  = std::min(p0, y);
		p1                  = std::max(p1, y + 1);
	}
	if (patch_all) {
		p0 = 0;
		p1 = ov_h;
	}
	Gpu_world::Input in;
	in.width   = ov_w;
	in.height  = ov_h;
	in.index   = ov_world.data();
	in.surface = relit_surface.data();
	in.normals = relit_normals.data();
	in.row0    = relit_full ? 0 : relit_y0;
	in.row1    = relit_full ? ov_h : std::max(relit_y1, relit_y0);
	if (relit_full || relit_palette != pal) {
		in.palette = pal.data();
	}
	in.frame.sun[0]          = params.sun_x;
	in.frame.sun[1]          = params.sun_y;
	in.frame.sun[2]          = params.sun_z;
	in.frame.sun_k           = params.sun_k;
	in.frame.sun_active      = params.sun_active != 0;
	in.frame.sun_fade        = params.sun_fade;
	in.frame.overcast        = params.overcast;
	in.frame.overcast_soften = params.overcast_soften;
	in.frame.fog             = params.fog ? std::clamp(params.fog_density * 0.5f, 0.0f, 0.9f) : 0.0f;
	// The flash on a timed curve from the strike (the game's own lasts one 25-50 ms tick: too brief to see); the frames
	// go on being painted while it fades.
	in.frame.flash = 0.0f;
	if (relit_flash_live) {
		const float ms   = std::chrono::duration<float, std::milli>(Clock::now() - relit_flash_start).count();
		in.frame.flash   = Gpu_world_core::Relit_flash(ms);
		relit_flash_live = ms < Gpu_world_core::flash_end_ms;
		Game_window::get_instance()->set_all_dirty();
	}
	relit_load_look();
	relit_load_shapes();
	in.frame.look = relit_look;
	relit_fill_moons(in.frame);
	// Britannia Relit's sun follows the hour; it shines wherever the Shaded path's sun is wanted (outdoors).
	{
		Game_window*      gwin  = Game_window::get_instance();
		const Game_clock* clock = gwin->get_clock();
		if (clock) {
			in.frame.hour = static_cast<float>(clock->get_hour()) + static_cast<float>(clock->get_minute()) / 60.0f;
		}
		in.frame.sun_outdoors = sun_wanted() && gwin->get_main_actor() && !gwin->is_in_exult_menu() && !gwin->is_in_dungeon();
	}
	in.frame.has_glow = relit_any_glow;
	// Where the screen's top-left corner is in the world, in the shaders' units (8 to a tile), for patterns fixed to it.
	{
		const float k      = params.pixels_per_tile > 0 ? 8.0f / static_cast<float>(params.pixels_per_tile) : 1.0f;
		in.frame.world_x   = (static_cast<float>(params.scroll_tx) * static_cast<float>(params.pixels_per_tile)
							  + static_cast<float>(params.scroll_px)) * k;
		in.frame.world_y   = (static_cast<float>(params.scroll_ty) * static_cast<float>(params.pixels_per_tile)
							  + static_cast<float>(params.scroll_py)) * k;
	}
	{
		const int ppt     = std::max<int>(static_cast<int>(params.pixels_per_tile), 1);
		const int tiles_x = ov_w / ppt + 2, tiles_y = ov_h / ppt + 2;
		if (relit_build_roof_map(tiles_x, tiles_y)) {
			in.roof_map              = relit_roof.data();
			in.roof_serial           = relit_roof_serial;
			in.frame.has_roof_map    = true;
			in.frame.roof_tx         = relit_roof_tx;
			in.frame.roof_ty         = relit_roof_ty;
			in.frame.inside          = Game_window::get_instance()->is_main_actor_inside();
		}
	}
	in.frame.lift_ratio = params.pixels_per_tile > 0
								  ? static_cast<float>(params.pixels_per_lift) / static_cast<float>(params.pixels_per_tile)
								  : 0.5f;
	// Britannia Relit's lamps (lamp_falloff relit): their reach and strength from the light's brightness on the game's scale
	// (an hd_lights.txt row, else the game's light_data, else our row's brightness), not our radius and brightness sliders.
	Shapes_vga_file* relit_shape_file = Shape_manager::get_instance() ? &Shape_manager::get_instance()->get_shapes() : nullptr;
	const int        relit_shape_num  = relit_shape_file ? relit_shape_file->get_num_shapes() : 0;
	for (const Shaded_light_record& rec : lights) {
		// The light's point on the screen, its height in pixel units (1 unit = 1 pixel = 1/4 lift), its radius in pixels.
		Gpu_world_core::Light l;
		l.x = Shaded_project(
				static_cast<float>(params.scroll_tx) + Shaded_wrap_delta(rec.x - static_cast<float>(params.scroll_tx)), rec.z,
				params.scroll_tx, params.scroll_px, params.pixels_per_tile, params.pixels_per_lift);
		l.y = Shaded_project(
				static_cast<float>(params.scroll_ty) + Shaded_wrap_delta(rec.y - static_cast<float>(params.scroll_ty)), rec.z,
				params.scroll_ty, params.scroll_py, params.pixels_per_tile, params.pixels_per_lift);
		l.z         = rec.z * params.pixels_per_lift;
		l.radius    = rec.radius * params.pixels_per_tile * params.radius_scale;
		l.r         = rec.red;
		l.g         = rec.green;
		l.b         = rec.blue;
		l.intensity = rec.intensity;
		l.flags     = rec.flags;
		if (relit_look.lamp_relit && (rec.flags & shaded_light_area) == 0) {
			float     b   = Gpu_world_core::Relit_brightness_of(rec.intensity * 100.0f);
			const int row = relit_shapes.Find(rec.shape, rec.frame).light;
			if (row > 0) {
				b = static_cast<float>(row);
			} else if (rec.shape >= 0 && rec.shape < relit_shape_num) {
				const int game = relit_shape_file->get_info(rec.shape).get_object_light(rec.frame);
				b              = game > 0 ? static_cast<float>(game) : b;
			}
			Gpu_world_core::Relit_lamp(b, rec.red, rec.green, rec.blue, l);
		}
		// Its own object's box (their collect_lights: half the box and a unit, from a unit under its base to two over its
		// top), so the lamp post does not cut its own pool off in a hard ring, nor shade the people and walls round it.
		if (rec.shape >= 0 && rec.shape < relit_shape_num) {
			const Shape_info& si = relit_shape_file->get_info(rec.shape);
			l.half_x             = 0.5f * static_cast<float>(si.get_3d_xtiles(rec.frame)) * params.pixels_per_tile + 1.0f;
			l.half_y             = 0.5f * static_cast<float>(si.get_3d_ytiles(rec.frame)) * params.pixels_per_tile + 1.0f;
			l.z_min              = std::max(l.z - static_cast<float>(si.get_3d_height()) * params.pixels_per_lift - 1.0f, -1.0f);
			l.z_max              = l.z + 2.0f;
		}
		if ((rec.flags & (shaded_light_off | shaded_light_directional)) == 0) {
			in.lights.push_back(l);
		}
	}
	in.lut          = Lut_look::get().get_table();
	in.lut_strength = Lut_look::get().get_strength();
	relit_log_frame(in);
	if (!world->render(in)) {
		relit_set_route(false, &win, world->error().empty() ? "the GPU refused a frame" : world->error());
		return false;
	}
	if (in.palette) {
		relit_palette = pal;
	}
	relit_full           = false;
	relit_y0             = ov_h;
	relit_y1             = 0;
	const bool any_patch = std::any_of(relit_patch_rows.begin(), relit_patch_rows.end(), [](uint8_t f) {
		return f != 0;
	});
	if (!win.set_relit_overlay(0, 0, ov_w, ov_h, relit_patch.data(), p0, p1, any_patch)) {
		relit_set_route(false, &win, "no overlay texture");
		return false;
	}
	ov_send_y0 = ov_h;
	ov_send_y1 = 0;
	return true;
}

/*
 *  EXULT_RELIT_LOG_LIGHTS=N: for N frames, each light as the GPU gets it (world units: x, y are the screen point plus
 *  the height, as frame.glsl's world_at) and its own box, and the surface (z out, z in, flags, material) and normal
 *  planes at the Avatar's pixels and at the nearest wall face to the first light.
 */
void Shaded_light::relit_log_frame(const Gpu_world_input& in) {
	if (relit_log_frames < 0) {
		const char* env  = std::getenv("EXULT_RELIT_LOG_LIGHTS");
		relit_log_frames = env && *env ? std::max(std::atoi(env), 0) : 0;
	}
	if (relit_log_frames == 0) {
		return;
	}
	relit_log_frames--;
	std::ostringstream out;
	auto               plane = [&](const char* what, int x, int y) {
        if (x < 0 || y < 0 || x >= in.width || y >= in.height) {
            return;
        }
        const size_t   at = (static_cast<size_t>(y) * in.width + x) * 4;
        const uint8_t* g  = in.surface + at;
        const uint8_t* n  = in.normals + at;
        out << "RELIT-LOG " << what << " px " << x << "," << y << " zout " << int(g[0]) << " zin " << int(g[1]) << " flags "
            << int(g[2]) << " mat " << int(g[3] & 15) << " normal " << int(n[0]) << "," << int(n[1]) << "\n";
	};
	out << "RELIT-LOG frame lights " << in.lights.size() << " flash " << in.frame.flash << "\n";
	for (const Gpu_world_core::Light& l : in.lights) {
		out << "RELIT-LOG light screen " << l.x << "," << l.y << " world " << l.x + l.z << "," << l.y + l.z << "," << l.z
			<< " radius " << l.radius << " rgb " << l.r << "," << l.g << "," << l.b << " x" << l.intensity << " box +-" << l.half_x
			<< "," << l.half_y << " z " << l.z_min << ".." << l.z_max << " flags " << l.flags << "\n";
	}
	Game_window* gwin = Game_window::get_instance();
	if (Main_actor* av = gwin->get_main_actor()) {
		int ax, ay;
		gwin->get_shape_location(av, ax, ay);
		for (int up : {2, 10, 20, 30}) {
			plane("avatar", ax - 4, ay - up);
		}
	}
	if (!in.lights.empty()) {
		const int lx = static_cast<int>(in.lights[0].x), ly = static_cast<int>(in.lights[0].y);
		int       best = -1, bx = 0, by = 0;
		for (int y = std::max(ly - 48, 0); y < std::min(ly + 48, in.height); y++) {
			for (int x = std::max(lx - 48, 0); x < std::min(lx + 48, in.width); x++) {
				const uint8_t* g = in.surface + (static_cast<size_t>(y) * in.width + x) * 4;
				const int      d = (x - lx) * (x - lx) + (y - ly) * (y - ly);
				if ((g[2] & 3) != 0 && (g[2] & (Gpu_world_core::Unlit | Gpu_world_core::Actor)) == 0 && (best < 0 || d < best)) {
					best = d, bx = x, by = y;
				}
			}
		}
		if (best >= 0) {
			plane("wall", bx, by);
		}
	}
	std::cout << out.str() << std::flush;
}
void Shaded_light::drop_overlay(Image_window8& win) {
	if (colour_mode) {
		colour_painted = false;
		overlay_sent   = false;
		relit_full     = true;
		win.clear_light_overlay();
		need_full = true;
	}
}

/*
 *  Relight a world paint made outside Game_window::paint (the crystal
 *  ball's display_area, save thumbnails).  Nothing is recorded for it, so
 *  every pixel gets the ambient level the displayed palette expects.
 */

void Shaded_light::relight_ambient(Image_window8& win, int x, int y, int w, int h) {
	const auto view = static_cast<Shaded_view>(params.view);
	if (!lit_active || view == Shaded_view::unlit || remap.size() != shaded_remap_size || !setup_buffers(win)) {
		return;
	}
	const Shaded_rect r = Intersect(Shaded_rect{x, y, w, h}, buffers.bounds());
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	auto* frame = static_cast<unsigned char*>(win.get_draw_surface()->pixels);
	switch (backend()) {
	case Shaded_backend::gpu:    // backend() falls back to CPU.
	case Shaded_backend::cpu:
		Shaded_cpu::apply_level_rows(buffers, params, r, r.y, r.y + r.h, params.ambient_level, remap.data(), frame);
		break;
	}
}

void Shaded_light::begin_object(const Game_object& obj, int ox, int oy) {
	if (active != this) {
		return;
	}
	const Clock::time_point    start = timing ? Clock::now() : Clock::time_point();
	const Shape_info&          info  = obj.get_info();
	const int                  frame = obj.get_framenum();
	const Tile_coord           t     = obj.get_tile();
	const Shaded_object_record rec{
			t.tx, t.ty, t.tz, info.get_3d_xtiles(frame), info.get_3d_ytiles(frame), info.get_3d_height(), obj.get_shapenum(),
			frame};
	const Shaded_volume volume  = volume_for(obj);
	const uint8_t       opacity = Screen_opacity(obj, info, frame, volume);
	const Shaded_grid*  grid    = Shaded_grid::active;
	const bool          roof    = params.rounded && params.roof_seams
					  && (info.occludes() || rec.ztiles == 1
						  || (grid && (grid->get_rules().lookup(obj.get_shapenum(), frame).flags & shaded_cell_roof)));
	const uint8_t flags
			= static_cast<uint8_t>((volume != Shaded_volume::box ? shaded_object_rounded : 0) | (roof ? shaded_object_roof : 0));
	auto [it, inserted] = object_index.try_emplace(&obj, shaded_id_overflow);
	if (inserted && buffers.objects.size() < shaded_id_overflow - 1) {
		buffers.objects.push_back(rec);
		buffers.object_opacity.push_back(opacity);
		buffers.object_volumes.emplace_back();
		buffers.object_flags.push_back(flags);
		object_extents.emplace_back();
		object_owners.push_back(&obj);
		object_key_stale.push_back(1);
		it->second = static_cast<uint16_t>(buffers.objects.size());
	} else if (!inserted && it->second != shaded_id_overflow) {
		buffers.objects[it->second - 1]        = rec;    // Moved or changed frame.
		buffers.object_opacity[it->second - 1] = opacity;
		buffers.object_volumes[it->second - 1] = Shaded_object_volume{};
		buffers.object_flags[it->second - 1]   = flags;
		object_extents[it->second - 1]         = Shaded_rounded_extent{};
		object_key_stale[it->second - 1]       = 1;
	}
	object.ox          = ox;
	object.oy          = oy;
	object.xpx         = rec.xtiles * c_tilesize;
	object.ypx         = rec.ytiles * c_tilesize;
	object.hpx         = rec.ztiles * (c_tilesize / 2);
	object.base_height = rec.tz * shaded_height_units_per_lift;
	object.id          = it->second;
	object.volume      = volume;
	object.ax_px       = 0.5f - 0.5f * static_cast<float>(object.xpx);
	object.ay_px       = 0.5f - 0.5f * static_cast<float>(object.ypx);
	object_extent      = Shaded_rounded_extent{};
	if (&obj == Game_window::get_instance()->get_main_actor()) {
		main_actor_id = object.id;
	}
	in_object = true;
	Shape_manager::get_instance()->set_paint_listener(this);
	if (timing) {
		paint_record_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	}
}

void Shaded_light::end_object() {
	Shape_manager::get_instance()->set_paint_listener(nullptr);
	in_object = false;
	if (object.volume == Shaded_volume::box || object.id == shaded_id_none || object.id == shaded_id_overflow
		|| object.id > buffers.objects.size()) {
		return;
	}
	// The shadow volume: an ellipsoid over the pixels' extent (a tree's
	// crown), and for a tree the trunk capsule under it.
	const Shaded_object_record&         o = buffers.objects[object.id - 1];
	const Shaded_rounded_extent&        e = object_extent;
	Shaded_object_volume                v;
	const Shaded_rounded_extent::Range& main = object.volume == Shaded_volume::tree && !e.crown.empty() ? e.crown : e.body;
	object_extents[object.id - 1]            = e;
	if (main.empty()) {
		buffers.object_volumes[object.id - 1] = v;    // Nothing rounded painted: its box.
		return;
	}
	const float tile = static_cast<float>(c_tilesize);
	const float lift = tile / 2.0f;    // Pixels per lift.
	v.centre[0]      = static_cast<float>(o.tx + 1) - 0.5f * static_cast<float>(o.xtiles) + 0.5f * (main.lo[0] + main.hi[0]) / tile;
	v.centre[1]      = static_cast<float>(o.ty + 1) - 0.5f * static_cast<float>(o.ytiles) + 0.5f * (main.lo[1] + main.hi[1]) / tile;
	v.centre[2]      = static_cast<float>(o.tz) + 0.5f * (main.lo[2] + main.hi[2]) / lift;
	for (int i = 0; i < 3; i++) {
		// Half a pixel more: pixel centres lie inside.
		v.radius[i] = 0.5f * (main.hi[i] - main.lo[i]) / tile + 0.5f / tile;
	}
	if (object.volume == Shaded_volume::tree && !e.crown.empty() && !e.body.empty()) {
		v.trunk_radius = e.trunk_radius / tile;
		v.trunk_top    = v.centre[2];    // Up into the crown.
	}
	v.kind                                = static_cast<int32_t>(object.volume);
	buffers.object_volumes[object.id - 1] = v;
}

/*
 *  The rounded geometry of a frame painted at (xoff, yoff) for the
 *  current object, built once and cached.
 */

const Shaded_silhouette& Shaded_light::silhouette_for(Shape_frame& shape, int xoff, int yoff, int skip_from) {
	if (silhouettes.size() > 2048) {
		silhouettes.clear();
	}
	const Silhouette_key key{&shape,           skip_from,       static_cast<int>(object.volume), object.xpx, object.ypx,
							 xoff - object.ox, yoff - object.oy};
	auto [it, inserted] = silhouettes.try_emplace(key);
	if (inserted) {
		Shaded_cpu::build_silhouette(
				shape.get_data(), shape.get_xleft(), shape.get_yabove(), shape.get_width(), shape.get_height(), skip_from,
				object.volume, object.xpx, object.ypx, object.ax_px - static_cast<float>(key.du),
				object.ay_px - static_cast<float>(key.dv), it->second);
	}
	return it->second;
}

void Shaded_light::shape_painted(int xoff, int yoff, Shape_frame& shape, bool translucent, int xfcnt) {
	if (in_particles) {
		// A rain drop or snowflake: only where it is, not what it is.
		if (shape.is_rle() && Game_window::get_instance()->get_win()->get_ib8() == recorded) {
			switch (backend()) {
			case Shaded_backend::gpu:    // backend() falls back to CPU.
			case Shaded_backend::cpu:
				Shaded_cpu::mark_spans(buffers, clip, shape.get_data(), xoff, yoff);
				break;
			}
		}
		return;
	}
	// Only shapes painted for the current world object, into the frame.
	if (!in_object || active != this || Game_window::get_instance()->get_win()->get_ib8() != target) {
		return;
	}
	const Clock::time_point start = timing ? Clock::now() : Clock::time_point();
	switch (backend()) {
	case Shaded_backend::gpu:    // backend() falls back to CPU.
	case Shaded_backend::cpu:
		if (shape.is_rle() && object.volume != Shaded_volume::box) {
			const int                skip = translucent ? 0xff - xfcnt : 0x100;
			const Shaded_silhouette& sil  = silhouette_for(shape, xoff, yoff, skip);
			Shaded_cpu::record_rounded(buffers, clip, object, sil, shape.get_data(), xoff, yoff, skip, rounded_pixels);
			object_extent.body.add(sil.extent.body, 0.0f, 0.0f);
			object_extent.crown.add(sil.extent.crown, 0.0f, 0.0f);
			object_extent.trunk_radius = std::max(object_extent.trunk_radius, sil.extent.trunk_radius);
		} else if (shape.is_rle()) {
			Shaded_cpu::record_spans(buffers, clip, object, shape.get_data(), xoff, yoff, translucent ? 0xff - xfcnt : 0x100);
		} else {    // An 8x8 flat tile, drawn up and left of its origin.
			const Shaded_rect r = Intersect(Shaded_rect{xoff - c_tilesize, yoff - c_tilesize, c_tilesize, c_tilesize}, clip);
			Shaded_cpu::fill_plane(buffers, r, static_cast<uint16_t>(object.base_height), shaded_face_ground, object.id);
		}
		break;
	}
	if (timing) {
		paint_record_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	}
}

void Shaded_light::record_plane(int x, int y, int w, int h, int lift, uint8_t face) {
	if (active != this) {
		return;
	}
	const Clock::time_point start = timing ? Clock::now() : Clock::time_point();
	const Shaded_rect       r     = Intersect(Shaded_rect{x, y, w, h}, clip);
	switch (backend()) {
	case Shaded_backend::gpu:    // backend() falls back to CPU.
	case Shaded_backend::cpu:
		Shaded_cpu::fill_plane(
				buffers, r, static_cast<uint16_t>(std::min(lift * shaded_height_units_per_lift, 0xffff)), face, shaded_id_none);
		break;
	}
	if (timing) {
		paint_record_us += std::chrono::duration<double, std::micro>(Clock::now() - start).count();
	}
}

void Shaded_light::world_position(int x, int y, float& wx, float& wy, float& wz) const {
	const int idx       = buffers.index(x, y);
	wz                  = static_cast<float>(buffers.height_map[idx]) / params.height_units_per_lift;
	const float lift_px = wz * params.pixels_per_lift;
	wx                  = static_cast<float>(params.scroll_tx)
		 + (static_cast<float>(x + params.scroll_px) + 0.5f + lift_px) / params.pixels_per_tile;
	wy = static_cast<float>(params.scroll_ty)
		 + (static_cast<float>(y + params.scroll_py) + 0.5f + lift_px) / params.pixels_per_tile;
	const auto tiles = static_cast<float>(c_num_tiles);
	wx               = std::fmod(wx + tiles, tiles);
	wy               = std::fmod(wy + tiles, tiles);
}

/*
 *  Palette index for each false colour code of the current view.
 */

void Shaded_light::build_lut(uint8_t* lut) const {
	const Palette* pal   = Game_window::get_instance()->get_pal();
	const int      scale = pal->get_max_val();
	for (int code = 0; code < lut_size; code++) {
		Rgb col{0, 0, 0};
		switch (static_cast<Shaded_view>(params.view)) {
		case Shaded_view::height:
			if (code > 0) {
				col = Height_colour(static_cast<float>(code - 1) / (lut_size - 2));
			}
			break;
		case Shaded_view::facing:
			col = Facing_colour(static_cast<uint8_t>(code));
			break;
		case Shaded_view::object_id:
			if (code > 0) {
				col = Id_colour(static_cast<unsigned>(code) * 7919u);
			}
			break;
		case Shaded_view::light:
		case Shaded_view::shadow:
			if (code > 0) {
				const int grey = (code - 1) * 255 / (lut_size - 2);
				col            = Rgb{grey, grey, grey};
			}
			break;
		case Shaded_view::normals:
			if (code > 0) {
				col = Rgb{((code >> 4) & 3) * 85, ((code >> 2) & 3) * 85, (code & 3) * 85};
			}
			break;
		case Shaded_view::weather:
			if (code == lut_size - 1) {
				col = Rgb{255, 255, 255};
			} else if (code >= 48) {
				const int c = 96 + (code - 48) * 159 / 14;    // Cyan ramp.
				col         = Rgb{0, c, c};
			} else if (code > 0) {
				const int grey = (code - 1) * 255 / 46;
				col            = Rgb{grey, grey, grey};
			}
			break;
		case Shaded_view::normal:
		case Shaded_view::unlit:
		case Shaded_view::count:
			break;
		}
		const int r = col.r * scale / 255, g = col.g * scale / 255, b = col.b * scale / 255;
		// While lit, the screen shows the displayed palette, not pal's.
		const int index = lit_active && displayed_pal.size() == 768
								  ? Shaded_cpu::nearest_colour(displayed_pal.data(), r, g, b, 0, shaded_last_lit_index)
								  : pal->find_color(r, g, b);
		lut[code]       = static_cast<uint8_t>(std::max(index, 0));
	}
}

/*
 *  Write the record (or, with view, the resolved debug frame) as images.
 */

/*
 *  EXULT_SHADED_DUMP_SCREEN: the renderer's output (as a screenshot reads
 *  it) of dump number, as shaded-N-screen.png.
 */
void Shaded_light::dump_screen(int number) {
#ifdef HAVE_PNG_H
	Image_window8*             win = Game_window::get_instance()->get_win();
	std::vector<unsigned char> rgb;
	int                        w = 0, h = 0;
	if (!win || !win->read_screen(rgb, w, h)) {
		std::cout << "SHADED: could not read the screen for dump " << number << std::endl;
		return;
	}
	const std::string name = dump_dir + "/shaded-" + std::to_string(number) + "-screen.png";
	if (!Shaded_write_png(name, w, h, false, rgb)) {
		std::cout << "SHADED: could not write " << name << std::endl;
	}
#else
	ignore_unused_variable_warning(number);
#endif
}

void Shaded_light::dump(Image_window8& win, int number, bool view, bool full) {
	Game_window*      gwin      = Game_window::get_instance();
	const int         gw        = gwin->get_width();
	const int         gh        = gwin->get_height();
	const auto*       frame     = static_cast<const unsigned char*>(win.get_draw_surface()->pixels);
	const Palette*    pal       = gwin->get_pal();
	const int         maxval    = std::max(pal->get_max_val(), 1);
	const std::string prefix    = dump_dir + "/shaded-" + std::to_string(number) + "-";
	auto              pixel_rgb = [](unsigned char* out, const Rgb& c) {
        out[0] = static_cast<unsigned char>(c.r);
        out[1] = static_cast<unsigned char>(c.g);
        out[2] = static_cast<unsigned char>(c.b);
	};
	auto image = [&](const char* name, auto&& colour) {
		std::vector<unsigned char> rgb(static_cast<size_t>(gw) * gh * 3);
		for (int y = 0; y < gh; y++) {
			for (int x = 0; x < gw; x++) {
				pixel_rgb(&rgb[(static_cast<size_t>(y) * gw + x) * 3], colour(buffers.index(x, y)));
			}
		}
#ifdef HAVE_PNG_H
		if (!Shaded_write_png(prefix + name + ".png", gw, gh, false, rgb)) {
			std::cout << "SHADED: could not write " << prefix << name << ".png" << std::endl;
		}
#else
		ignore_unused_variable_warning(name);
#endif
	};
	// The frame through the palette on screen: B' while lit, else pal's.
	const bool shown_lit    = lit_active && displayed_pal.size() == 768;
	auto       frame_colour = [&](int idx) {
        const int pix = frame[idx];
        if (shown_lit) {
            return Rgb{
                    displayed_pal[3 * pix] * 255 / maxval, displayed_pal[3 * pix + 1] * 255 / maxval,
                    displayed_pal[3 * pix + 2] * 255 / maxval};
        }
        return Rgb{pal->get_red(pix) * 255 / maxval, pal->get_green(pix) * 255 / maxval, pal->get_blue(pix) * 255 / maxval};
	};
#ifndef HAVE_PNG_H
	std::cout << "SHADED: PNG support not built; dump skipped" << std::endl;
	ignore_unused_variable_warning(image, frame_colour, view, full);
	return;
#else
	if (view) {
		image("view", frame_colour);
		std::cout << "SHADED: dump " << number << " view " << view_name(static_cast<Shaded_view>(params.view)) << " written to "
				  << prefix << "view.png" << std::endl;
		return;
	}
	if (screen_dumps && win.has_renderer()) {
		screen_dump = number;    // Read back once it has been shown.
	}
	if (colour_painted && displayed_pal.size() == 768 && ov_w == gw) {
		// As the renderer draws it: 2 * scene * mul / 255 + add, per colour.
		std::vector<unsigned char> rgb(static_cast<size_t>(gw) * gh * 3);
		for (int y = 0; y < gh; y++) {
			for (int x = 0; x < gw; x++) {
				const int    pix = frame[buffers.index(x, y)];
				const size_t at  = static_cast<size_t>(y) * gw + x;
				for (int k = 0; k < 3; k++) {
					const int sh    = 16 - 8 * k;
					const int scene = displayed_pal[3 * pix + k] * 255 / maxval;
					const int mulk  = static_cast<int>((ov_mul[at] >> sh) & 0xff);
					const int addk  = static_cast<int>((ov_add[at] >> sh) & 0xff);
					rgb[at * 3 + k] = static_cast<unsigned char>(std::min(255, (2 * scene * mulk + 127) / 255 + addk));
				}
			}
		}
		if (!Shaded_write_png(prefix + "normal.png", gw, gh, false, rgb)) {
			std::cout << "SHADED: could not write " << prefix << "normal.png" << std::endl;
		}
	} else {
		image("normal", frame_colour);
	}
	if (!unlit_frame.empty() && ambient_pal.size() == 768) {
		// The frame before the pass, through the ambient palette.
		image("unlit", [&](int idx) {
			const int pix = unlit_frame[idx];
			return Rgb{
					ambient_pal[3 * pix] * 255 / maxval, ambient_pal[3 * pix + 1] * 255 / maxval,
					ambient_pal[3 * pix + 2] * 255 / maxval};
		});
		if (shown_lit) {
			// The same frame in the colours a lit pixel starts from (DAY for
			// the relit indices), so a test can read the light's tint.
			image("day", [&](int idx) {
				const int pix = unlit_frame[idx];
				return Rgb{
						displayed_pal[3 * pix] * 255 / maxval, displayed_pal[3 * pix + 1] * 255 / maxval,
						displayed_pal[3 * pix + 2] * 255 / maxval};
			});
		}
	}
	image("height", [&](int idx) {
		if ((buffers.facing_map[idx] & shaded_face_mask) == shaded_face_none) {
			return Rgb{0, 0, 0};
		}
		return Height_colour(
				static_cast<float>(buffers.height_map[idx]) / params.height_units_per_lift / params.debug_height_range);
	});
	image("facing", [&](int idx) {
		const uint8_t facing = buffers.facing_map[idx];
		Rgb           col    = Facing_colour(facing);
		if ((facing & shaded_face_mask) == shaded_face_rounded) {
			// Rounded: brighter where the surface faces up.
			const float shade = 0.5f + 0.5f * Shaded_decode_normal(buffers.normal_map[idx]).z;
			col
					= Rgb{static_cast<int>(static_cast<float>(col.r) * shade), static_cast<int>(static_cast<float>(col.g) * shade),
						  static_cast<int>(static_cast<float>(col.b) * shade)};
		}
		return col;
	});
	image("normals", [&](int idx) {
		const uint8_t face = buffers.facing_map[idx] & shaded_face_mask;
		if (face == shaded_face_none) {
			return Rgb{0, 0, 0};
		}
		const Shaded_normalf n = Shaded_pixel_normal(buffers, idx, face);
		auto                 c = [](float v) {
            return std::clamp(static_cast<int>(std::lround((v * 0.5f + 0.5f) * 255.0f)), 0, 255);
		};
		return Rgb{c(n.x), c(n.y), c(n.z)};
	});
	image("id", [&](int idx) {
		return Id_colour(buffers.object_ids[idx]);
	});
	const int top_level = std::max(params.level_count - 1, 1);
	image("light", [&](int idx) {
		const int grey = buffers.light_levels[idx] * 255 / top_level;
		return Rgb{grey, grey, grey};
	});
	image("shadow", [&](int idx) {
		const int grey = buffers.shadow_levels[idx];
		return Rgb{grey, grey, grey};
	});
	if (lit_active) {
		// Sky factor: black under cover, darker under clouds.
		image("sky", [&](int idx) {
			const int grey = buffers.sky_levels[idx];
			return Rgb{grey, grey, grey};
		});
	}
	if (lit_active && params.fog) {
		// Fog amount: black clear, brighter with more fog.
		image("fog", [&](int idx) {
			const int grey = (buffers.fog_codes[idx] & 7) * 36;
			return Rgb{grey, grey, grey};
		});
	}
	if (lit_active && params.flash > 0.0f) {
		// Flash level: black in its shadows and away from it.
		image("flash", [&](int idx) {
			const int grey = std::min(buffers.flash_levels[idx] * 36, 255);
			return Rgb{grey, grey, grey};
		});
	}
	std::vector<unsigned char> grey(static_cast<size_t>(gw) * gh * 2);
	for (int y = 0; y < gh; y++) {
		for (int x = 0; x < gw; x++) {
			const uint16_t h   = buffers.height_map[buffers.index(x, y)];
			const size_t   out = (static_cast<size_t>(y) * gw + x) * 2;
			grey[out]          = static_cast<unsigned char>(h >> 8);
			grey[out + 1]      = static_cast<unsigned char>(h & 0xff);
		}
	}
	if (!Shaded_write_png(prefix + "height16.png", gw, gh, true, grey)) {
		std::cout << "SHADED: could not write " << prefix << "height16.png" << std::endl;
	}
	// Facts for checking the geometry: counts per face, and the avatar's
	// pixels rebuilt into world positions, which should lie in its box.
	long  faces[8]  = {};
	long  avatar_px = 0, avatar_clamped = 0, avatar_rounded = 0;
	long  box_px = 0, box_outside = 0;    // Unclamped object pixels.
	long  clamped_px = 0;
	long  rounded_px = 0, rounded_outside = 0;    // Rounded pixels, outside their fitted extent.
	float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
	for (int y = 0; y < gh; y++) {
		for (int x = 0; x < gw; x++) {
			const int idx = buffers.index(x, y);
			faces[buffers.facing_map[idx] & shaded_face_mask]++;
			clamped_px += (buffers.facing_map[idx] & shaded_face_clamped) ? 1 : 0;
			const uint16_t id      = buffers.object_ids[idx];
			const bool     rounded = (buffers.facing_map[idx] & shaded_face_mask) == shaded_face_rounded;
			if (rounded && id != shaded_id_none && id != shaded_id_overflow && id <= object_extents.size()) {
				// Rebuilt position must lie in the bounds of the object's
				// fitted volume (body and crown) plus a quarter tile.
				const Shaded_object_record&  o = buffers.objects[id - 1];
				const Shaded_rounded_extent& e = object_extents[id - 1];
				float                        w[3];
				world_position(x, y, w[0], w[1], w[2]);
				const float c[3] = {
						Shaded_wrap_delta(w[0] - (static_cast<float>(o.tx + 1) - 0.5f * static_cast<float>(o.xtiles))) * c_tilesize,
						Shaded_wrap_delta(w[1] - (static_cast<float>(o.ty + 1) - 0.5f * static_cast<float>(o.ytiles))) * c_tilesize,
						(w[2] - static_cast<float>(o.tz)) * (c_tilesize / 2)};
				auto in = [&c](const Shaded_rounded_extent::Range& r) {
					constexpr float slack = 0.25f * c_tilesize;
					for (int i = 0; i < 3; i++) {
						if (r.empty() || c[i] < r.lo[i] - slack || c[i] > r.hi[i] + slack) {
							return false;
						}
					}
					return true;
				};
				rounded_px++;
				rounded_outside += in(e.body) || in(e.crown) ? 0 : 1;
			}
			if (id != shaded_id_none && id != shaded_id_overflow && !rounded
				&& !(buffers.facing_map[idx] & (shaded_face_clamped | shaded_face_merged))) {
				// Rebuilt position must lie in the object's box (within
				// half a pixel; world x/y wrap is ignored here).
				const Shaded_object_record& o = buffers.objects[id - 1];
				float                       w[3];
				world_position(x, y, w[0], w[1], w[2]);
				constexpr float e = 0.07f;
				box_px++;
				if (w[0] < static_cast<float>(o.tx + 1 - o.xtiles) - e || w[0] > static_cast<float>(o.tx + 1) + e
					|| w[1] < static_cast<float>(o.ty + 1 - o.ytiles) - e || w[1] > static_cast<float>(o.ty + 1) + e
					|| w[2] < static_cast<float>(o.tz) - e || w[2] > static_cast<float>(o.tz + o.ztiles) + e) {
					box_outside++;
				}
			}
			if (main_actor_id == shaded_id_none || buffers.object_ids[idx] != main_actor_id) {
				continue;
			}
			avatar_px++;
			if (buffers.facing_map[idx] & shaded_face_clamped) {
				avatar_clamped++;
				continue;
			}
			if ((buffers.facing_map[idx] & shaded_face_mask) == shaded_face_rounded) {
				avatar_rounded++;
				continue;
			}
			float w[3];
			world_position(x, y, w[0], w[1], w[2]);
			for (int i = 0; i < 3; i++) {
				lo[i] = std::min(lo[i], w[i]);
				hi[i] = std::max(hi[i], w[i]);
			}
		}
	}
	// Rounded pixels within reach of a light (the nearest one not their
	// own): their mean light level where the normal faces it (n.l > 0.3)
	// and where it faces away (n.l < -0.1).
	long   lit_toward = 0, lit_away = 0;
	double level_toward = 0, level_away = 0;
	if (params.bins_x > 0 && params.bins_y > 0 && buffers.bin_offsets.size() > static_cast<size_t>(params.bins_x * params.bins_y)) {
		for (int y = 0; y < gh; y++) {
			for (int x = 0; x < gw; x++) {
				const int idx = buffers.index(x, y);
				if ((buffers.facing_map[idx] & shaded_face_mask) != shaded_face_rounded) {
					continue;
				}
				const Shaded_point   p   = Pixel_world(buffers, params, x, y);
				const Shaded_normalf n   = Shaded_pixel_normal(buffers, idx, shaded_face_rounded);
				const int            id  = buffers.object_ids[idx];
				const int            bin = std::clamp(y / params.bin_size, 0, params.bins_y - 1) * params.bins_x
								+ std::clamp(x / params.bin_size, 0, params.bins_x - 1);
				float best = 1e30f, dot = 0.0f;
				for (uint32_t k = buffers.bin_offsets[bin]; k < buffers.bin_offsets[bin + 1]; k++) {
					const Shaded_light_record& l = lights[buffers.bin_lights[k]];
					if (l.object_id == id || (l.flags & (shaded_light_area | shaded_light_off | shaded_light_directional))) {
						continue;
					}
					const float dx = Shaded_wrap_delta(l.x - p.x);
					const float dy = Shaded_wrap_delta(l.y - p.y);
					const float dz = (l.z - p.z) * params.tiles_per_lift;
					const float d2 = dx * dx + dy * dy + dz * dz;
					const float r  = l.radius * params.radius_scale;
					if (d2 < r * r && d2 < best && d2 > 1e-6f) {
						best = d2;
						dot  = (n.x * dx + n.y * dy + n.z * dz) / std::sqrt(d2);
					}
				}
				if (best >= 1e30f) {
					continue;
				}
				if (dot > 0.3f) {
					lit_toward++;
					level_toward += buffers.light_levels[idx];
				} else if (dot < -0.1f) {
					lit_away++;
					level_away += buffers.light_levels[idx];
				}
			}
		}
	}
	long kinds[shaded_volume_kinds] = {};    // Fitted volumes by kind.
	for (const Shaded_object_volume& v : buffers.object_volumes) {
		kinds[std::clamp(v.kind, 0, shaded_volume_kinds - 1)]++;
	}
	std::ofstream info(prefix + "info.txt");
	info << "game " << gw << "x" << gh << "\n"
		 << "paint " << (full ? "full" : "partial (frame outside its clip may hold earlier sprites or text)") << "\n"
		 << "buffer " << buffers.width << "x" << buffers.height << " stride " << buffers.stride << " origin " << buffers.origin
		 << "\n"
		 << "scroll tile " << params.scroll_tx << "," << params.scroll_ty << " px " << params.scroll_px << "," << params.scroll_py
		 << "\n"
		 << "objects " << buffers.objects.size() << "\n"
		 << "pixels none " << faces[shaded_face_none] << " ground " << faces[shaded_face_ground] << " top "
		 << faces[shaded_face_top] << " south " << faces[shaded_face_south] << " east " << faces[shaded_face_east] << "\n"
		 << "object pixels (unclamped) " << box_px << " rebuilt outside their box " << box_outside << ", clamped " << clamped_px
		 << "\n"
		 << "rounded " << (params.rounded ? "on" : "off") << " seams " << (params.rounded && params.roof_seams ? "on" : "off")
		 << "\n"
		 << "pixels rounded " << rounded_px << "\n"
		 << "seam pixels merged " << seam_pixels << " (last paint)\n"
		 << "clamped " << clamped_px << "\n"
		 << "rounded objects " << kinds[1] + kinds[2] + kinds[3] + kinds[4] << " (figure " << kinds[1] << " round " << kinds[2]
		 << " upright " << kinds[3] << " tree " << kinds[4] << ")\n"
		 << "rounded pixels rebuilt outside their fitted volume " << rounded_outside << "\n"
		 << "rounded pixels near a light facing it " << lit_toward << " mean level "
		 << (lit_toward > 0 ? level_toward / static_cast<double>(lit_toward) : 0.0) << ", facing away " << lit_away
		 << " mean level " << (lit_away > 0 ? level_away / static_cast<double>(lit_away) : 0.0) << "\n";
	if (main_actor_id != shaded_id_none && main_actor_id != shaded_id_overflow) {
		const Shaded_object_record& a = buffers.objects[main_actor_id - 1];
		// The box spans tiles (tx + 1 - xtiles .. tx + 1) and lifts tz .. tz + ztiles.
		const float box_lo[3]
				= {static_cast<float>(a.tx + 1 - a.xtiles), static_cast<float>(a.ty + 1 - a.ytiles), static_cast<float>(a.tz)};
		const float box_hi[3] = {static_cast<float>(a.tx + 1), static_cast<float>(a.ty + 1), static_cast<float>(a.tz + a.ztiles)};
		bool        inside    = avatar_px > avatar_clamped + avatar_rounded;
		for (int i = 0; i < 3; i++) {
			// Pixel centres can sit half a pixel (1/16 tile) past the box.
			inside = inside && lo[i] >= box_lo[i] - 0.07f && hi[i] <= box_hi[i] + 0.07f;
		}
		info << "avatar id " << main_actor_id << " shape " << a.shape << " frame " << a.frame << " tile " << a.tx << "," << a.ty
			 << "," << a.tz << " box " << a.xtiles << "x" << a.ytiles << "x" << a.ztiles << "\n"
			 << "avatar pixels " << avatar_px << " clamped " << avatar_clamped << " rounded " << avatar_rounded << "\n"
			 << "avatar world x " << lo[0] << ".." << hi[0] << " y " << lo[1] << ".." << hi[1] << " z " << lo[2] << ".." << hi[2]
			 << "\n"
			 << "avatar box x " << box_lo[0] << ".." << box_hi[0] << " y " << box_lo[1] << ".." << box_hi[1] << " z " << box_lo[2]
			 << ".." << box_hi[2] << "\n"
			 << "avatar inside box "
			 << (inside ? "yes"
						: (avatar_px == avatar_clamped + avatar_rounded && avatar_rounded > 0 ? "rounded (fitted volume check)"
																							  : "no"))
			 << "\n";
	} else {
		info << "avatar not recorded\n";
	}
	// The light list, with the pixels its lit object painted in this frame
	// (0 = not painted: hidden, or off screen).
	std::vector<long> id_pixels(buffers.objects.size() + 1, 0);
	for (int y = 0; y < gh; y++) {
		for (int x = 0; x < gw; x++) {
			const uint16_t id = buffers.object_ids[buffers.index(x, y)];
			if (id != shaded_id_overflow && id < id_pixels.size()) {
				id_pixels[id]++;
			}
		}
	}
	// Light levels over the game area, and the bins.
	long level_counts[shaded_light_levels] = {};
	for (int y = 0; y < gh; y++) {
		for (int x = 0; x < gw; x++) {
			level_counts[std::min<int>(buffers.light_levels[buffers.index(x, y)], shaded_light_levels - 1)]++;
		}
	}
	info << "light levels " << params.level_count << " ambient " << params.ambient_level << " dither " << params.dither
		 << " softness " << params.softness << " facing " << params.facing_min << " brightness " << params.brightness << " radius "
		 << params.radius_scale << "\n"
		 << "light level pixels";
	for (const long n : level_counts) {
		info << " " << n;
	}
	info << "\n"
		 << "bins " << params.bins_x << "x" << params.bins_y << " of " << params.bin_size << " px, entries "
		 << buffers.bin_lights.size() << "\n";
	if (!thread_check.empty()) {
		info << thread_check << "\n";
	}
	info << shadow_info << weather_info;
	write_lighting_info(info);
	info << "lights " << lights.size() << " hash " << std::hex << light_hash << std::dec << "\n";
	for (size_t i = 0; i < lights.size(); i++) {
		const Shaded_light_record& rec = lights[i];
		const Tile_coord           t   = light_objects[i]->get_tile();
		const auto                 it  = object_index.find(light_objects[i]);
		const unsigned             id  = it != object_index.end() ? it->second : shaded_id_none;
		const long                 px  = id != shaded_id_none && id < id_pixels.size() ? id_pixels[id] : 0;
		info << "light " << i << " shape " << rec.shape << " frame " << rec.frame << " tile " << t.tx << "," << t.ty << "," << t.tz
			 << " world " << rec.x << "," << rec.y << "," << rec.z << " radius " << rec.radius << " intensity " << rec.intensity
			 << " flags " << rec.flags << " source " << ((rec.flags & shaded_light_carried) ? "carried " : "")
			 << Row_name(light_rows[i]) << " id " << id << " pixels " << px;
		if (light_covers.size() >= (i + 1) * shaded_light_covers) {
			// The objects drawn over its bearer, which it does not light (find_covers).
			info << " covers";
			for (int c = 0; c < shaded_light_covers; c++) {
				if (const uint16_t cid = light_covers[i * shaded_light_covers + c]; cid != shaded_id_none) {
					const Shaded_object_record& o = buffers.objects[cid - 1];
					info << " " << cid << ":" << o.shape << "/" << o.frame;
				}
			}
		}
		// The grid opacity (0..255) of the light's own cell and of its N, E, S, W neighbours at its lift.
		if (Shaded_grid* dump_grid = Shaded_grid::active;
			dump_grid && dump_grid->get_volume().size_x > 0 && !(rec.flags & shaded_light_carried)) {
			const Shaded_grid_volume& gv        = dump_grid->get_volume();
			const int                 gz        = static_cast<int>(std::floor(rec.z));
			const int                 cx        = static_cast<int>(std::floor(rec.x));
			const int                 cy        = static_cast<int>(std::floor(rec.y));
			const int                 off[5][2] = {
                    { 0,  0},
                    { 0, -1},
                    { 1,  0},
                    { 0,  1},
                    {-1,  0}
            };
			info << " cells";
			for (const auto& o : off) {
				int lx, ly;
				info << " " << (gv.local(cx + o[0], cy + o[1], lx, ly) && gv.inside(lx, ly, gz) ? int(gv.opacity(lx, ly, gz)) : -1);
			}
		}
		info << "\n";
	}
	std::cout << "SHADED: dump " << number << " written to " << prefix << "*.png (" << buffers.objects.size() << " objects)"
			  << std::endl;
#endif
}

/*
 *  Lighting state and the remap self-checks, for the dump info file.
 */

void Shaded_light::write_lighting_info(std::ostream& info) {
	const Palette* pal = Game_window::get_instance()->get_pal();
	info << "lighting " << (lit_active ? "active" : "inactive") << " (option " << (lighting_on ? "on" : "off") << ", relit "
		 << params.lit << ")\n"
		 << "clock palette " << clock_palette << " window palette " << pal->get_palette_index() << "\n"
		 << "ambient Y " << ambient_y << " slider " << params.ambient << " effective " << params.ambient_level << "\n"
		 << "ramp stops";
	if (ramp.count == 0) {
		info << " none";
	}
	for (int k = 0; k < ramp.count; k++) {
		info << " ";
		if (ramp.palette[k] == Shaded_ramp::black) {
			info << "black";
		} else if (ramp.palette[k] == Shaded_ramp::ambient) {
			info << "ambient";
		} else {
			info << "palette" << ramp.palette[k];
		}
		info << "=" << ramp.level[k];
	}
	info << "\n"
		 << "pixels relit " << relit_pixels << "\n";
	if (!load_refs()) {
		info << "check remap not built (no palettes)\n";
		return;
	}
	const uint8_t* refs[4] = {ref_pals[0].data(), ref_pals[1].data(), ref_pals[2].data(), ref_pals[3].data()};
	const uint8_t* day     = refs[0];
	// Luminance of every palettes.flx palette, relative to DAY.
	info << "palette Y";
	for (int n = 0; n <= PALETTE_MANY_LIGHTS; n++) {
		info << " " << n << "=";
		try {
			Palette tmp;
			tmp.load(PALETTES_FLX, PATCH_PALETTES, n);
			uint8_t colours[768];
			for (int i = 0; i < 256; i++) {
				colours[3 * i]     = tmp.get_red(i);
				colours[3 * i + 1] = tmp.get_green(i);
				colours[3 * i + 2] = tmp.get_blue(i);
			}
			info << Shaded_cpu::palette_luminance(colours, day);
		} catch (...) {
			info << "?";
		}
	}
	info << "\n";
	// Built for a DAY ambient, full light must give every index back, unless
	// DAY has the same colour twice.
	const int            top = std::max(params.level_count - 1, 1);
	std::vector<uint8_t> scratch(shaded_remap_size);
	std::vector<uint8_t> shown(768);
	Shaded_light_params  day_params = params;
	day_params.ambient              = 1.0f;
	Shaded_cpu::build_remap(day, refs, day_params, scratch.data(), shown.data(), nullptr);
	int same = 0;
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		same += scratch[top * 256 + i] == i ? 1 : 0;
	}
	info << "check remap day-identity " << same << " of " << shaded_last_lit_index << "\n";
	// Indices whose relit colour gets darker anywhere as the level rises.
	if (remap.size() != shaded_remap_size) {
		info << "check monotonic not built\n";
		return;
	}
	// Also counted beyond 2/63 of white, past the nearest colour's jitter.
	constexpr int jitter  = Shaded_luminance(2, 2, 2);
	int           falling = 0, falling_far = 0;
	auto          lum = [day](int index) {
        return Shaded_luminance(day[3 * index], day[3 * index + 1], day[3 * index + 2]);
	};
	for (int i = 1; i <= shaded_last_lit_index; i++) {
		bool fell = false, fell_far = false;
		for (int q = 1; q <= top; q++) {
			const int drop = lum(remap[(q - 1) * 256 + i]) - lum(remap[q * 256 + i]);
			fell           = fell || drop > 0;
			fell_far       = fell_far || drop > jitter;
		}
		falling += fell ? 1 : 0;
		falling_far += fell_far ? 1 : 0;
	}
	info << "check monotonic " << falling << " (" << falling_far << " by more than 2/63)\n";
	// The ramp as it is shown: per level, the mean colour (6-bit) the lit
	// indices take, and how far green sits below the red-blue mean (a
	// magenta cast shows as a positive figure).
	info << "remap lut level: mean r g b (green deficit)\n";
	for (int q = 0; q <= top; q++) {
		long sum[3] = {0, 0, 0};
		for (int i = 1; i <= shaded_last_lit_index; i++) {
			const int c = remap[q * 256 + i];
			for (int k = 0; k < 3; k++) {
				sum[k] += day[3 * c + k];
			}
		}
		const double n = shaded_last_lit_index;
		info << "lut " << q << ": " << sum[0] / n << " " << sum[1] / n << " " << sum[2] / n << " ("
			 << (sum[0] + sum[2]) / (2.0 * n) - sum[1] / n << ")\n";
	}
	if (colour_mul_tab.size() != shaded_remap_size) {
		return;
	}
	// The same for the full-colour ramp (6-bit scale, no palette snap).
	info << "colour lut level: mean r g b (green deficit)\n";
	for (int q = 0; q <= top; q++) {
		double sum[3] = {0, 0, 0};
		for (int i = 1; i <= shaded_last_lit_index; i++) {
			const uint32_t m = colour_mul_tab[q * 256 + i];
			const uint32_t a = colour_add_tab[q * 256 + i];
			for (int k = 0; k < 3; k++) {
				const int    sh    = 16 - 8 * k;
				const double scene = day[3 * i + k] * 255.0 / 63.0;
				const double out   = std::min(255.0, 2.0 * scene * ((m >> sh) & 0xff) / 255.0 + ((a >> sh) & 0xff));
				sum[k] += out * 63.0 / 255.0;
			}
		}
		const double n = shaded_last_lit_index;
		info << "colour lut " << q << ": " << sum[0] / n << " " << sum[1] / n << " " << sum[2] / n << " ("
			 << (sum[0] + sum[2]) / (2.0 * n) - sum[1] / n << ")\n";
	}
}

void Shaded_light::report_timing() const {
	const double n  = full_paints > 0 ? static_cast<double>(full_paints) : 1.0;
	const double np = paints > 0 ? static_cast<double>(paints) : 1.0;
	std::cout << "SHADED-TIMING: record=" << (record_on ? "on" : "off") << " game=" << game_width << "x" << game_height
			  << " full_paints=" << full_paints << " paint_map_avg_us=" << paint_map_us / n << " record_avg_us=" << record_us / n
			  << " all_paints=" << paints << " avg_pixels=" << paint_pixels / np << " all_paint_map_avg_us=" << all_paint_us / np
			  << " all_record_avg_us=" << all_record_us / np
			  << " light_avg_us=" << full_light_us / static_cast<double>(std::max(full_light_passes, 1LL))
			  << " all_light_avg_us=" << all_light_us / static_cast<double>(std::max(light_passes, 1LL))
			  << " light_passes=" << light_passes << " threads=" << params.threads << " lights=" << params.light_count
			  << " lit=" << (lit_active ? 1 : 0) << " widened_need=" << widened_need << " widened_lights=" << widened_lights
			  << " widened_scroll=" << widened_scroll << " widened_shadow=" << widened_shadow
			  << " shadow_avg_us=" << full_shadow_us / static_cast<double>(std::max(full_shadow_passes, 1LL))
			  << " all_shadow_avg_us=" << all_shadow_us / static_cast<double>(std::max(shadow_passes, 1LL))
			  << " shadow_field_us=" << shadow_field_us / static_cast<double>(std::max(shadow_passes, 1LL))
			  << " shadow_screen_us=" << shadow_screen_us / static_cast<double>(std::max(shadow_passes, 1LL))
			  << " shadow_passes=" << shadow_passes << " shadow_cache_hits=" << shadow_cache_hits
			  << " weather_prep_us=" << weather_prep_us << " flash_us=" << flash_us << " cloud_cell=" << cloud_cell
			  << " cloud_map_builds=" << cloud_map_builds << " cloud_map_us=" << cloud_map_us
			  << " cloud_cmp_paints=" << cloud_cmp_paints << " cloud_cmp_px=" << cloud_cmp_px
			  << " cloud_cmp_max_level=" << cloud_cmp_max_level << " cloud_cmp_cover_max=" << cloud_cmp_cover_max
			  << " cloud_cmp_cover_mean=" << cloud_cmp_cover_sum / static_cast<double>(std::max(cloud_cmp_cover_n, 1LL))
			  << std::endl;
	const double ns    = static_cast<double>(std::max(shadow_passes, 1LL));
	const double nf    = static_cast<double>(std::max(full_shadow_passes, 1LL));
	auto         parts = [](const char* tag, const Shadow_timers& t, double n) {
        std::cout << " " << tag << "_sync=" << t.sync / n << " " << tag << "_hash=" << t.hash / n << " " << tag
                  << "_key=" << t.key / n << " " << tag << "_copy=" << t.copy / n << " " << tag << "_field=" << t.field / n << " "
                  << tag << "_screen=" << t.screen / n << " " << tag
                  << "_other=" << (t.total - t.sync - t.hash - t.key - t.copy - t.field - t.screen) / n << " " << tag
                  << "_maps=" << static_cast<double>(t.maps) / n << " " << tag << "_built=" << static_cast<double>(t.maps_built) / n
                  << " " << tag << "_traces=" << static_cast<double>(t.traces) / n << " " << tag
                  << "_cheap=" << static_cast<double>(t.cheap) / n << " " << tag
                  << "_partial=" << static_cast<double>(t.partial) / n << " " << tag << "_kept=" << static_cast<double>(t.kept) / n;
	};
	std::cout << "SHADED-PARTS: full_shadow_passes=" << full_shadow_passes << " full_light_passes=" << full_light_passes;
	parts("full", full_shadow_timers, nf);
	parts("all", all_shadow_timers, ns);
	std::cout << std::endl;
	std::cout << "SHADED-DETAIL: shadow_sync_us=" << all_shadow_timers.sync / ns
			  << " shadow_hash_us=" << all_shadow_timers.hash / ns << " shadow_key_us=" << all_shadow_timers.key / ns
			  << " shadow_cachecopy_us=" << all_shadow_timers.copy / ns << " full_shadow_sync_us=" << full_shadow_timers.sync / nf
			  << " full_shadow_hash_us=" << full_shadow_timers.hash / nf << " full_shadow_key_us=" << full_shadow_timers.key / nf
			  << " full_shadow_cachecopy_us=" << full_shadow_timers.copy / nf << " prepare_sync_us=" << prepare_sync_us / np
			  << " widen_calls=" << widen_calls << " widen_grew=" << widen_grew
			  << " widen_avg_px_before=" << widen_px_before / static_cast<double>(std::max(widen_calls, 1LL))
			  << " widen_avg_px_after=" << widen_px_after / static_cast<double>(std::max(widen_calls, 1LL))
			  << " maps_built=" << maps_built_total << " maps_reused=" << maps_reused_total
			  << " fields_built=" << fields_built_total << " fields_reused=" << fields_reused_total << " key_new=" << key_new
			  << " key_same=" << key_same << " key_light=" << key_light << " key_record=" << key_record
			  << " key_scroll=" << key_scroll << " key_only_light=" << key_only_light << " key_only_scroll=" << key_only_scroll
			  << " key_only_ls=" << key_only_ls << " verify_paints=" << verify_paints << " verify_bad_paints=" << verify_bad_paints
			  << " verify_bad_px=" << verify_bad_px << " verify_colour_bad_px=" << verify_colour_bad_px
			  << " verify_fast_paints=" << verify_fast_paints << " verify_fast_bad_px=" << verify_fast_bad_px
			  << " verify_seam_paints=" << verify_seam_paints << " verify_seam_bad=" << verify_seam_bad
			  << " verify_skipped=" << verify_skipped << " reuse_paints=" << reuse_paints
			  << " reuse_avg_px_fresh=" << reuse_px_fresh / static_cast<double>(std::max(reuse_paints, 1LL))
			  << " reuse_avg_px_clip=" << reuse_px_clip / static_cast<double>(std::max(reuse_paints, 1LL))
			  << " colour=" << (colour_mode ? 1 : 0) << " overlay_shows=" << overlay_shows
			  << " overlay_show_avg_us=" << overlay_show_us / static_cast<double>(std::max(overlay_shows, 1LL)) << std::endl;
}
