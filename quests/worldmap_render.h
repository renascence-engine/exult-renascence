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
#ifndef WORLDMAP_RENDER_H
#define WORLDMAP_RENDER_H
#include "worldmap_art.h"

#include <atomic>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

/*
 *  The high-detail world map (docs/worldmap_hires.md): the whole overworld drawn tile by tile from the player's own
 *  game data, cut into a pyramid of 8-bit tiles and kept in a cache file in the user's data folder. No SDL and no
 *  game types here (policy rule 12): the game side gathers a Wmr::Scene, these passes turn it into pixels.
 *    render_cache   Scene -> cache file, on worker threads, with progress.
 *    Cache_file     reads one tile of the pyramid back.
 *    compose_view   tiles + fog -> the pixels of the map view (Modern style: pale mist over the unexplored land).
 *  The picture is indexed into a palette, like every Mui picture; the cache records the palette its indexes mean.
 */
namespace Wmr {
	constexpr int world_tiles  = 3072;    // Tiles on a side of the world (192 chunks of 16).
	constexpr int chunk_tiles  = 16;
	constexpr int world_chunks = world_tiles / chunk_tiles;
	constexpr int base_ppt     = 4;         // Pixels per tile at level 0.
	constexpr int draw_ppt     = 8;         // Pixels per tile when drawn (then halved to level 0).
	constexpr int tile_px      = 256;       // Tile of the pyramid, pixels on a side.
	constexpr int levels       = 6;         // Level n is 1 / 2^n of level 0.
	constexpr int none         = 0xFFFF;    // No flat there.
	constexpr int transparent  = 255;

	// Pixels and tiles of a level.
	constexpr int level_size(int level) {
		return (world_tiles * base_ppt) >> level;
	}

	constexpr int level_tiles(int level) {
		return (level_size(level) + tile_px - 1) / tile_px;
	}

	// One decoded shape frame: pixels w x h, index 255 transparent. (xleft, yabove) is the pixel under the hotspot.
	struct Frame {
		int                  w = 0, h = 0, xleft = 0, yabove = 0;
		std::vector<uint8_t> px;
	};

	// A fixed object of the map.
	struct Obj {
		uint16_t shape = 0;
		uint8_t  frame = 0;
		uint8_t  lift  = 0;
		uint16_t tx = 0, ty = 0;
	};

	// Everything the renderer reads. 'flat' holds shape * 32 + frame of the flat at each tile (world_tiles squared,
	// 'none' where the tile has no flat); frames are looked up by frame_key.
	struct Scene {
		std::vector<uint16_t>               flat;
		std::vector<Obj>                    objs;
		std::unordered_map<uint32_t, Frame> frames;

		static uint32_t frame_key(int shape, int frame) {
			return uint32_t(shape) << 8 | uint32_t(frame & 0xff);
		}

		const Frame* find(int shape, int frame) const {
			const auto at = frames.find(frame_key(shape, frame));
			return at == frames.end() ? nullptr : &at->second;
		}

		void clear() {
			flat.clear();
			objs.clear();
			frames.clear();
		}
	};

	// Progress and cancel, shared with the thread that started the render.
	struct Progress {
		std::atomic<int>  done{0};
		std::atomic<int>  total{1};
		std::atomic<bool> cancel{false};
	};

	/*
	 *  Draw one band of the world, tile rows ty0 .. ty0+rows-1, at draw_ppt pixels per tile, into 'canvas' (size
	 *  world_tiles * draw_ppt wide, rows * draw_ppt high; index 0 where nothing is placed). Order: flats, then
	 *  every object sorted by lift, y, x, a lifted object shifted up and left 4 pixels per lift.
	 */
	void draw_band(const Scene& scene, int ty0, int rows, std::vector<uint8_t>& canvas);
	// Halve a picture, averaging in colour, and index the result in the palette (index 0 is 'nothing'; transparent
	// pixels do not count).
	void halve(const uint8_t* src, int w, int h, int pitch, const Art_palette& pal, uint8_t* dst, int dst_pitch);
	/*
	 *  Render the scene into the cache file 'path' (written to path + ".tmp", then renamed). 'stamp' (16 chars) and
	 *  'pal' are recorded. Returns false with 'err' set on a failure or a cancel; the file is then not left behind.
	 *  'bands' > 0 renders only that many bands of 128 tile rows from the top and leaves the rest empty (tests).
	 */
	bool render_cache(
			const Scene& scene, const Art_palette& pal, const std::string& stamp, const std::string& path, int threads,
			Progress& progress, std::string& err, int bands = 0);

	// A cache file open for reading.
	class Cache_file {
	public:
		// False unless 'path' is a complete cache for 'stamp' (empty stamp: any).
		bool open(const std::string& path, const std::string& stamp);

		bool is_open() const {
			return in.is_open();
		}

		// The 256 x 256 indexes of a tile; false if absent or damaged. 'out' is resized to tile_px squared.
		bool read_tile(int level, int tx, int ty, std::vector<uint8_t>& out);

		const uint32_t* palette() const {
			return pal_rgb;
		}

		const std::string& stamp() const {
			return file_stamp;
		}

	private:
		struct Entry {
			uint64_t offset = 0;
			uint32_t size   = 0;
		};

		std::ifstream      in;
		std::string        file_stamp;
		uint32_t           pal_rgb[256] = {};
		std::vector<Entry> table[levels];
	};

	// The cache's file name for a game and stamp ("si-0123456789abcdef.wmc").
	std::string cache_name(const std::string& game, const std::string& stamp);

	/*
	 *  A source of tiles for compose_view (the game side keeps a bounded cache of decoded tiles). Returns the
	 *  tile_px squared indexes of tile (tx, ty) at 'level', or nullptr when it cannot be had.
	 */
	class Tile_source {
	public:
		virtual ~Tile_source()                                 = default;
		virtual const uint8_t* tile(int level, int tx, int ty) = 0;
	};

	// Fog over the world: which chunks are revealed, as a soft mask. Built once per change of the explored area.
	struct Fog_mask {
		constexpr static int sub = 4;    // Samples per chunk on a side.
		constexpr static int dim = world_chunks * sub;
		std::vector<uint8_t> revealed;    // world_chunks squared, 1 = revealed.
		std::vector<uint8_t> soft;        // dim squared, 255 = clear, 0 = fog.
		// 'seen' is world_chunks squared (0 or 1). The soft edge lives inside revealed chunks only.
		void build(const std::vector<uint8_t>& seen, int blur);

		bool chunk_revealed(int cx, int cy) const {
			return cx >= 0 && cy >= 0 && cx < world_chunks && cy < world_chunks && revealed[size_t(cy) * world_chunks + size_t(cx)];
		}

		// Clearness 0..255 at a world position in level 0 pixels (bilinear); 0 inside an unrevealed chunk.
		int clear_at(float px, float py) const;
	};

	// What compose_view draws.
	struct View {
		int      w = 0, h = 0;             // Output pixels.
		float    x0 = 0, y0 = 0;           // Level 0 pixel at the top left of the output.
		float    scale      = 1;           // Output pixels per level 0 pixel.
		uint32_t mist       = 0xB9C7D6;    // The fog colour (0x00RRGGBB).
		int      noise      = 14;          // Cloud noise on the fog, in 1/255 of the colour.
		bool     reveal_all = false;       // No fog.
	};

	/*
	 *  Compose the view into 'out' (w x h palette indexes). A pixel of an unrevealed chunk is the mist, never a map
	 *  pixel. 'cache_pal' says what the tiles' indexes mean; 'pal' is the palette of 'out'. Returns how many tiles
	 *  the view needed that the source could not give (they show as mist).
	 */
	int compose_view(
			Tile_source& src, const uint32_t* cache_pal, const Art_palette& pal, const Fog_mask& fog, const View& v,
			std::vector<uint8_t>& out);
	// The level whose pixels best fit a view scale (output pixels per level 0 pixel).
	int level_for_scale(float scale);
	// A cheap stable noise, 0..255, for a world position.
	int cloud_noise(float x, float y);
}    // namespace Wmr
#endif
