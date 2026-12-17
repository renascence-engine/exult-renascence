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
#ifndef WORLDMAP_HIRES_H
#define WORLDMAP_HIRES_H
#include "worldmap_render.h"

#include <cstdint>
#include <memory>
#include <string>
#include <thread>

/*
 *  The game side of the high-detail world map (docs/worldmap_hires.md). With the world map on, the Modern style and
 *  config/video/worldmap/detail (default yes), the overworld is drawn once from the installed game's own data and
 *  the mod's patch, cut into tiles and kept in the user's data folder (<HOME>/worldmap_cache). Nothing of the
 *  game's art is shipped. The work runs a little at a time:
 *    gathering   the main thread reads the fixed objects and flats of the loaded map (a few ms a frame) and the
 *                frames they use;
 *    rendering   a worker thread (with its own workers) draws and writes the cache;
 *    ready       the cache is open; the window reads tiles from it as the view moves.
 *  Until it is ready the world map shows the picture it has always shown, and says how far the work has got.
 *  A cache is made once per set of game files and patch; a change of either (a mod update) makes the next one.
 */
class World_hires {
public:
	enum class State {
		idle,         // Not started (off, or waiting its turn).
		gathering,    // Reading the loaded map.
		rendering,    // The worker is writing the cache.
		ready,        // The cache is open.
		failed        // It could not be made; the plain picture stays.
	};
	static World_hires& get();
	// config/video/worldmap/detail (default yes).
	static bool detail_on();
	// The detailed map applies: the world map on, Serpent Isle's geography known, the Modern style (or a mod theme)
	// for the world map window, and the detail key on.
	static bool wanted();
	// The world map was loaded (World_map::load): start in a few seconds if it is wanted. clear(): forget everything
	// (a new game or a restore), stopping a render in progress.
	void arm();
	void reset();
	// Once a frame (exult.cc): the main thread's share of the work, and picking up the worker's result.
	void tick(uint32_t now);
	// Start now if the cache is missing (a test, or the map window opening); open it if it is there.
	void start();

	State state() const {
		return phase;
	}

	// How far along, 0-100 (gathering counts the first tenth).
	int percent() const;

	bool ready() const {
		return phase == State::ready;
	}

	// The picture's tiles (valid while ready) and the palette their indexes mean.
	Wmr::Tile_source& tiles();
	const uint32_t*   cache_palette() const;
	// Where the cache is kept (EXULT_WORLDMAP_CACHE overrides the folder, for tests) and its stamp.
	std::string cache_dir() const;

	const std::string& stamp() const {
		return data_stamp;
	}

	// For the self-test: milliseconds the render took, tiles read from the cache so far, and tile reads from disk.
	double render_ms() const {
		return render_time;
	}

	// Objects left out of the picture as effects (light pools, translucent glows), counted by the last gathering.
	int effects_skipped() const {
		return skipped;
	}

	int tiles_read() const {
		return reads;
	}

	// Self-test: drop the cache file and render again at the next start().
	void forget_cache();
	// The tiles kept in memory at most (about 24 MB).
	constexpr static int tile_limit = 384;
	~World_hires();

private:
	World_hires() = default;
	class Lru;
	State                            phase      = State::idle;
	bool                             armed      = false;
	uint32_t                         arm_at     = 0;
	uint32_t                         last_check = 0;
	std::string                      data_stamp;
	std::string                      path;
	std::shared_ptr<Wmr::Scene>      scene;
	int                              next_chunk = 0;    // Gathering: chunk index, row by row over the superchunks.
	std::thread                      runner;
	std::shared_ptr<Wmr::Progress>   progress;
	std::atomic<int>                 worker_state{0};    // 0 running, 1 done, 2 failed.
	std::string                      worker_err;
	double                           render_time  = 0;
	uint32_t                         render_start = 0;
	int                              reads        = 0;
	int                              skipped      = 0;
	std::unique_ptr<Lru>             lru;
	std::shared_ptr<Wmr::Cache_file> file;
	void                             compute_stamp();
	bool                             open_cache();
	void                             begin_gathering();
	bool                             gather_some();
	void                             launch_render();
	void                             finish_render();
	void                             drop_runner();
};
#endif
