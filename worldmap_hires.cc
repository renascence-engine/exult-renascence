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
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "worldmap_hires.h"

#include "Configuration.h"
#include "Mui_router.h"
#include "Mui_theme.h"
#include "actors.h"
#include "chunks.h"
#include "egg.h"
#include "game.h"
#include "gamemap.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "objiter.h"
#include "shadedlight.h"
#include "shapeid.h"
#include "tiles.h"
#include "utils.h"
#include "vgafile.h"
#include "worldmap.h"
#include "worldmap_poi.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <list>
#include <unordered_map>
namespace fs = std::filesystem;

namespace {
	constexpr uint32_t start_delay_ms = 4000;    // After the world map is loaded: let the game settle first.
	constexpr uint32_t check_every_ms = 1000;
	constexpr int      render_version = 2;    // Part of the stamp: change it when the picture the passes make changes.
	constexpr int      chunk_total    = Wmr::world_chunks * Wmr::world_chunks;

	// The file names whose size and time make the stamp.
	bool stamp_name(const std::string& low) {
		return low == "u7map" || low == "u7chunks" || low == "shapes.vga" || low == "palettes.flx" || low == "initgame.dat"
			   || low == "tfa.dat" || low == "worldmap_si.txt" || low.compare(0, 6, "u7ifix") == 0;
	}

	std::string lower(std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
			return char(std::tolower(c));
		});
		return s;
	}

	void list_dir(const char* tag, std::vector<std::string>& lines) {
		if (!is_system_path_defined(tag)) {
			return;
		}
		std::error_code ec;
		for (const auto& e : fs::directory_iterator(get_system_path(tag), ec)) {
			std::error_code ec2;
			if (!e.is_regular_file(ec2)) {
				continue;
			}
			const std::string name = lower(e.path().filename().string());
			if (!stamp_name(name)) {
				continue;
			}
			const auto t = fs::last_write_time(e.path(), ec2);
			lines.push_back(
					std::string(tag) + "/" + name + " " + std::to_string(e.file_size(ec2)) + " "
					+ std::to_string(long(t.time_since_epoch().count() / 1000000)));
		}
	}

	// A shape frame as the renderer wants it: pixels, index 255 where transparent.
	bool decode_frame(int shape, int frame, Wmr::Frame& out) {
		const ShapeID id(shape, frame, SF_SHAPES_VGA);
		Shape_frame*  f = id.get_shape();
		if (!f || f->get_width() <= 0 || f->get_height() <= 0 || f->get_width() > 1024 || f->get_height() > 1024) {
			return false;
		}
		const int     w = f->get_width();
		const int     h = f->get_height();
		Image_buffer8 tmp{unsigned(w), unsigned(h)};
		tmp.fill8(Wmr::transparent);
		if (f->is_rle()) {
			f->paint_rle(&tmp, f->get_xleft(), f->get_yabove());
		} else {
			f->paint(&tmp, f->get_xleft(), f->get_yabove());
		}
		out.w      = w;
		out.h      = h;
		out.xleft  = f->get_xleft();
		out.yabove = f->get_yabove();
		out.px.resize(size_t(w) * size_t(h));
		for (int y = 0; y < h; y++) {
			const unsigned char* row = tmp.get_bits() + size_t(y) * tmp.get_line_width();
			std::copy(row, row + w, out.px.begin() + size_t(y) * size_t(w));
		}
		return true;
	}

	Art_palette day_palette() {
		Art_palette pal;
		for (int i = 0; i < 256; i++) {
			pal.rgb[i] = Mui_theme::index_rgb(uint8(i));
		}
		return pal;
	}

	bool modern_style() {
		const std::string s = Mui::window_style("worldmap");
		return s != "classic" && s != "ultima";
	}
}    // namespace

// Tiles read back from the cache, the most recently used kept (tile_limit of them).
class World_hires::Lru : public Wmr::Tile_source {
public:
	Lru(std::shared_ptr<Wmr::Cache_file> f, int* counter) : file(std::move(f)), reads(counter) {}

	const uint8_t* tile(int level, int tx, int ty) override {
		const uint32_t key = uint32_t(level) << 24 | uint32_t(ty) << 12 | uint32_t(tx);
		auto           at  = map.find(key);
		if (at != map.end()) {
			order.splice(order.begin(), order, at->second.where);
			return at->second.pixels.empty() ? nullptr : at->second.pixels.data();
		}
		Entry e;
		if (!file->read_tile(level, tx, ty, e.pixels)) {
			e.pixels.clear();
		}
		(*reads)++;
		if (int(map.size()) >= World_hires::tile_limit) {
			map.erase(order.back());
			order.pop_back();
		}
		order.push_front(key);
		e.where = order.begin();
		auto in = map.emplace(key, std::move(e)).first;
		return in->second.pixels.empty() ? nullptr : in->second.pixels.data();
	}

private:
	struct Entry {
		std::vector<uint8_t>          pixels;
		std::list<uint32_t>::iterator where;
	};

	std::shared_ptr<Wmr::Cache_file>    file;
	int*                                reads;
	std::unordered_map<uint32_t, Entry> map;
	std::list<uint32_t>                 order;
};

World_hires& World_hires::get() {
	static World_hires instance;
	return instance;
}

World_hires::~World_hires() {
	drop_runner();
}

bool World_hires::detail_on() {
	std::string yn;
	config->value("config/video/worldmap/detail", yn, "yes");
	return yn != "no";
}

bool World_hires::wanted() {
	return World_map::enabled() && detail_on() && Game::get_game_type() == SERPENT_ISLE && World_map::get().geo().valid()
		   && modern_style();
}

void World_hires::drop_runner() {
	if (progress) {
		progress->cancel = true;
	}
	if (runner.joinable()) {
		runner.join();
	}
}

void World_hires::arm() {
	if (!World_map::enabled()) {
		return;
	}
	armed      = true;
	arm_at     = SDL_GetTicks() + start_delay_ms;
	last_check = 0;
}

void World_hires::reset() {
	drop_runner();
	progress.reset();
	scene.reset();
	lru.reset();
	file.reset();
	data_stamp.clear();
	path.clear();
	phase        = State::idle;
	armed        = false;
	next_chunk   = 0;
	worker_state = 0;
}

void World_hires::forget_cache() {
	reset();
	compute_stamp();
	std::error_code ec;
	fs::remove(path, ec);
}

std::string World_hires::cache_dir() const {
	if (const char* env = std::getenv("EXULT_WORLDMAP_CACHE")) {
		if (*env) {
			return env;
		}
	}
	return get_system_path("<HOME>") + "/worldmap_cache";
}

void World_hires::compute_stamp() {
	std::vector<std::string> lines;
	list_dir("<STATIC>", lines);
	list_dir("<PATCH>", lines);
	std::sort(lines.begin(), lines.end());
	std::string text = "worldmap-hires " + std::to_string(render_version) + " " + std::to_string(Wmr::base_ppt) + "\n";
	for (const std::string& l : lines) {
		text += l + "\n";
	}
	data_stamp = text_stamp(text);
	path       = cache_dir() + "/" + Wmr::cache_name("si", data_stamp);
}

bool World_hires::open_cache() {
	auto f = std::make_shared<Wmr::Cache_file>();
	if (!f->open(path, data_stamp)) {
		return false;
	}
	file  = f;
	lru   = std::make_unique<Lru>(file, &reads);
	phase = State::ready;
	return true;
}

int World_hires::percent() const {
	switch (phase) {
	case State::gathering:
		return next_chunk * 10 / chunk_total;
	case State::rendering:
		return progress ? 10 + progress->done * 90 / std::max(1, int(progress->total)) : 10;
	case State::ready:
		return 100;
	default:
		return 0;
	}
}

Wmr::Tile_source& World_hires::tiles() {
	return *lru;
}

const uint32_t* World_hires::cache_palette() const {
	return file->palette();
}

void World_hires::start() {
	if (phase != State::idle) {
		return;
	}
	armed = true;
	if (data_stamp.empty()) {
		compute_stamp();
	}
	if (open_cache()) {
		return;
	}
	begin_gathering();
}

void World_hires::begin_gathering() {
	scene = std::make_shared<Wmr::Scene>();
	scene->flat.assign(size_t(Wmr::world_tiles) * size_t(Wmr::world_tiles), uint16_t(Wmr::none));
	next_chunk   = 0;
	skipped      = 0;
	render_start = SDL_GetTicks();
	phase        = State::gathering;
}

// A few milliseconds of the main thread's share: chunks of the loaded map, flats and fixed objects.
bool World_hires::gather_some() {
	Game_window* gwin = Game_window::get_instance();
	Game_map*    map  = gwin ? gwin->get_map(0) : nullptr;
	if (!map) {
		return false;
	}
	const auto  t0 = std::chrono::steady_clock::now();
	Wmr::Scene& s  = *scene;
	while (next_chunk < chunk_total) {
		const int sc = next_chunk / 256;
		const int in = next_chunk % 256;
		const int cx = (sc % 12) * 16 + in % 16;
		const int cy = (sc / 12) * 16 + in / 16;
		next_chunk++;
		map->ensure_chunk_read(cx, cy);
		Map_chunk* chunk = map->get_chunk_safely(cx, cy);
		if (chunk) {
			int  last_code = -2;
			bool last_ok   = false;
			for (int ty = 0; ty < Wmr::chunk_tiles; ty++) {
				for (int tx = 0; tx < Wmr::chunk_tiles; tx++) {
					const ShapeID id   = chunk->get_flat(tx, ty);
					const int     sh   = id.get_shapenum();
					const int     fr   = id.get_framenum();
					const int     code = sh < 2048 && fr < 32 ? sh * 32 + fr : -1;
					if (code != last_code) {
						last_code = code;
						last_ok   = false;
						if (code >= 0) {
							Shape_frame* f = id.get_shape();
							if (f && !f->is_rle()) {    // An RLE one is an object (a terrain object), drawn with them.
								last_ok = s.find(sh, fr) != nullptr;
								if (!last_ok) {
									Wmr::Frame fm;
									if (decode_frame(sh, fr, fm)) {
										s.frames[Wmr::Scene::frame_key(sh, fr)] = std::move(fm);
										last_ok                                 = true;
									}
								}
							}
						}
					}
					if (last_ok) {
						s.flat[size_t(cy * Wmr::chunk_tiles + ty) * Wmr::world_tiles + size_t(cx * Wmr::chunk_tiles + tx)]
								= uint16_t(code);
					}
				}
			}
			Object_iterator it(chunk->get_objects());
			Game_object*    obj = nullptr;
			while ((obj = it.get_next()) != nullptr) {
				if (obj->as_actor() || obj->as_egg() || obj->is_dragable()) {
					continue;
				}
				const int shape = obj->get_shapenum();
				const int frame = obj->get_framenum();
				if (shape < 0 || shape > 0xFFFF || frame < 0 || frame > 255) {
					continue;
				}
				// Light pools and glows are effects, not scenery: a sprite the shaded light hides (the lamp's disc) or a
				// translucent shape would show as an opaque patch here.
				if (obj->get_info().has_translucency() || Shaded_light::get().hidden_in_table(shape, frame)) {
					skipped++;
					continue;
				}
				if (!s.find(shape, frame)) {
					Wmr::Frame fm;
					if (!decode_frame(shape, frame, fm)) {
						continue;
					}
					s.frames[Wmr::Scene::frame_key(shape, frame)] = std::move(fm);
				}
				const Tile_coord t = obj->get_tile();
				if (t.tx < 0 || t.ty < 0 || t.tx >= Wmr::world_tiles || t.ty >= Wmr::world_tiles) {
					continue;
				}
				Wmr::Obj o;
				o.shape = uint16_t(shape);
				o.frame = uint8_t(frame);
				o.lift  = uint8_t(std::clamp(int(t.tz), 0, 255));
				o.tx    = uint16_t(t.tx);
				o.ty    = uint16_t(t.ty);
				s.objs.push_back(o);
			}
		}
		if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > 5.0) {
			break;
		}
	}
	return true;
}

void World_hires::launch_render() {
	progress     = std::make_shared<Wmr::Progress>();
	worker_state = 0;
	worker_err.clear();
	phase       = State::rendering;
	int threads = std::clamp(int(std::thread::hardware_concurrency()) / 4, 1, 4);
	if (const char* env = std::getenv("EXULT_WORLDMAP_THREADS")) {
		threads = std::clamp(std::atoi(env), 1, 16);
	}
	const Art_palette pal = day_palette();
	runner                = std::thread([this, sc = scene, pr = progress, pal, st = data_stamp, p = path, threads]() {
        std::string err;
        const bool  ok = Wmr::render_cache(*sc, pal, st, p, threads, *pr, err);
        worker_err     = err;
        worker_state   = ok ? 1 : 2;
    });
}

void World_hires::finish_render() {
	runner.join();
	scene.reset();
	render_time = double(SDL_GetTicks() - render_start);
	if (worker_state == 1 && open_cache()) {
		// Caches of other game files are kept for a month, then go.
		std::error_code ec;
		const auto      now = fs::file_time_type::clock::now();
		for (const auto& e : fs::directory_iterator(cache_dir(), ec)) {
			const std::string name = e.path().filename().string();
			if (e.path() != fs::path(path) && name.size() > 4 && name.compare(0, 3, "si-") == 0
				&& (name.find(".wmc") != std::string::npos)) {
				std::error_code ec2;
				if (now - fs::last_write_time(e.path(), ec2) > std::chrono::hours(24 * 30)) {
					fs::remove(e.path(), ec2);
				}
			}
		}
		return;
	}
	phase = State::failed;
	std::cerr << "World map: the detailed map could not be made: " << (worker_err.empty() ? "cannot open the cache" : worker_err)
			  << std::endl;
}

void World_hires::tick(uint32_t now) {
	if (!armed) {
		return;
	}
	switch (phase) {
	case State::idle:
		if (now >= arm_at && now - last_check >= check_every_ms) {
			last_check = now;
			if (wanted()) {
				start();
			}
		}
		break;
	case State::gathering:
		if (!wanted()) {
			reset();
			break;
		}
		if (!gather_some()) {
			phase = State::failed;
			scene.reset();
		} else if (next_chunk >= chunk_total) {
			launch_render();
		}
		break;
	case State::rendering:
		if (worker_state != 0) {
			finish_render();
		}
		break;
	default:
		break;
	}
}
