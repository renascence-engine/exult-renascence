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
#include "worldmap_render.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

namespace Wmr {
	namespace {
		constexpr char     file_magic[8]  = {'S', 'I', 'R', 'W', 'M', 'C', '0', '1'};
		constexpr uint32_t file_version   = 1;
		constexpr size_t   tile_bytes     = size_t(tile_px) * tile_px;
		constexpr int      band_tiles     = 128;    // Tile rows drawn together: two rows of level 0 tiles.
		constexpr int      band_count     = world_tiles / band_tiles;
		constexpr int      steps_per_band = 4;
		constexpr int      margin_rows    = 16;    // Objects this far below a band can reach up into it (mountains at lift 5).

		void put32(unsigned char* p, uint32_t v) {
			for (int i = 0; i < 4; i++) {
				p[i] = uint8_t(v >> (8 * i));
			}
		}

		void put64(unsigned char* p, uint64_t v) {
			for (int i = 0; i < 8; i++) {
				p[i] = uint8_t(v >> (8 * i));
			}
		}

		uint32_t get32(const unsigned char* p) {
			return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
		}

		uint64_t get64(const unsigned char* p) {
			uint64_t v = 0;
			for (int i = 7; i >= 0; i--) {
				v = v << 8 | p[i];
			}
			return v;
		}

		// Where the offset table starts, and its size.
		constexpr size_t header_fixed = 8 + 4 * 4 + 16 + 256 * 4;

		size_t table_entries() {
			size_t n = 0;
			for (int l = 0; l < levels; l++) {
				n += size_t(level_tiles(l)) * size_t(level_tiles(l));
			}
			return n;
		}

		size_t table_bytes() {
			return levels * 4 + table_entries() * 12;
		}

		void draw_frame(const Frame& f, int ax, int ay, uint8_t* canvas, int cw, int ch) {
			const int x0 = ax - f.xleft;
			const int y0 = ay - f.yabove;
			for (int j = 0; j < f.h; j++) {
				const int y = y0 + j;
				if (y < 0 || y >= ch) {
					continue;
				}
				const uint8_t* src = f.px.data() + size_t(j) * size_t(f.w);
				uint8_t*       dst = canvas + size_t(y) * size_t(cw);
				for (int i = 0; i < f.w; i++) {
					const int x = x0 + i;
					if (x >= 0 && x < cw && src[i] != transparent) {
						dst[x] = src[i];
					}
				}
			}
		}

		// The compressed tile and where it went.
		struct Writer {
			std::mutex                                              lock;
			std::FILE*                                              file = nullptr;
			uint64_t                                                pos  = 0;
			std::vector<std::vector<std::pair<uint64_t, uint32_t>>> table;
			bool                                                    failed = false;

			Writer() : table(levels) {
				for (int l = 0; l < levels; l++) {
					table[size_t(l)].assign(size_t(level_tiles(l)) * size_t(level_tiles(l)), {0, 0});
				}
			}

			void put(int level, int tx, int ty, const uint8_t* tile) {
				uLongf                     size = compressBound(uLong(tile_bytes));
				std::vector<unsigned char> packed(size);
				if (compress2(packed.data(), &size, tile, uLong(tile_bytes), 4) != Z_OK) {
					std::lock_guard<std::mutex> g(lock);
					failed = true;
					return;
				}
				std::lock_guard<std::mutex> g(lock);
				if (failed || std::fwrite(packed.data(), 1, size, file) != size) {
					failed = true;
					return;
				}
				table[size_t(level)][size_t(ty) * size_t(level_tiles(level)) + size_t(tx)] = {pos, uint32_t(size)};
				pos += size;
			}
		};

		// Cut a picture (w x h, row pitch 'pitch') into tiles of a level and write them; edges are padded with 0.
		void write_level_tiles(Writer& wr, int level, const uint8_t* pic, int w, int h, int pitch, int row0_tile, int rows_tiles) {
			std::vector<uint8_t> tile(tile_bytes);
			for (int ty = 0; ty < rows_tiles; ty++) {
				for (int tx = 0; tx < level_tiles(level); tx++) {
					std::fill(tile.begin(), tile.end(), uint8_t(0));
					for (int y = 0; y < tile_px; y++) {
						const int sy = ty * tile_px + y;
						if (sy >= h) {
							break;
						}
						const int sx = tx * tile_px;
						const int n  = std::min(tile_px, w - sx);
						if (n > 0) {
							std::memcpy(
									tile.data() + size_t(y) * tile_px, pic + size_t(sy) * size_t(pitch) + size_t(sx), size_t(n));
						}
					}
					wr.put(level, tx, row0_tile + ty, tile.data());
				}
			}
		}
	}    // namespace

	void draw_band(const Scene& scene, int ty0, int rows, std::vector<uint8_t>& canvas) {
		const int cw = world_tiles * draw_ppt;
		const int ch = rows * draw_ppt;
		canvas.assign(size_t(cw) * size_t(ch), 0);
		if (scene.flat.size() == size_t(world_tiles) * size_t(world_tiles)) {
			std::vector<const Frame*> table(65536, nullptr);
			for (const auto& kv : scene.frames) {
				const uint32_t shape = kv.first >> 8;
				const uint32_t frame = kv.first & 0xff;
				if (frame < 32 && shape < 2048) {
					table[shape * 32 + frame] = &kv.second;
				}
			}
			for (int ty = ty0; ty < ty0 + rows; ty++) {
				for (int tx = 0; tx < world_tiles; tx++) {
					const uint16_t c = scene.flat[size_t(ty) * world_tiles + size_t(tx)];
					if (c == none || !table[c]) {
						continue;
					}
					draw_frame(*table[c], (tx + 1) * draw_ppt - 1, (ty - ty0 + 1) * draw_ppt - 1, canvas.data(), cw, ch);
				}
			}
		}
		std::vector<const Obj*> mine;
		for (const Obj& o : scene.objs) {
			if (o.ty + 2 >= ty0 && o.ty < ty0 + rows + margin_rows) {
				mine.push_back(&o);
			}
		}
		std::sort(mine.begin(), mine.end(), [](const Obj* a, const Obj* b) {
			if (a->lift != b->lift) {
				return a->lift < b->lift;
			}
			if (a->ty != b->ty) {
				return a->ty < b->ty;
			}
			if (a->tx != b->tx) {
				return a->tx < b->tx;
			}
			if (a->shape != b->shape) {
				return a->shape < b->shape;
			}
			return a->frame < b->frame;
		});
		for (const Obj* o : mine) {
			const Frame* f = scene.find(o->shape, o->frame);
			if (!f) {
				continue;
			}
			const int ax = (o->tx + 1) * draw_ppt - 1 - 4 * o->lift;
			const int ay = (o->ty - ty0 + 1) * draw_ppt - 1 - 4 * o->lift;
			draw_frame(*f, ax, ay, canvas.data(), cw, ch);
		}
	}

	void halve(const uint8_t* src, int w, int h, int pitch, const Art_palette& pal, uint8_t* dst, int dst_pitch) {
		uint8_t same[256];
		for (int i = 0; i < 256; i++) {
			same[i] = i == 0 ? uint8_t(0) : pal.nearest(pal.rgb[i]);
		}
		for (int y = 0; y + 1 < h; y += 2) {
			const uint8_t* a = src + size_t(y) * size_t(pitch);
			const uint8_t* b = a + pitch;
			uint8_t*       d = dst + size_t(y / 2) * size_t(dst_pitch);
			for (int x = 0; x + 1 < w; x += 2) {
				const uint8_t p0 = a[x], p1 = a[x + 1], p2 = b[x], p3 = b[x + 1];
				if (p0 == p1 && p0 == p2 && p0 == p3) {
					d[x / 2] = same[p0];
					continue;
				}
				if (p0 == 0 && p1 == 0 && p2 == 0 && p3 == 0) {
					d[x / 2] = 0;
					continue;
				}
				const uint32_t c0 = pal.rgb[p0], c1 = pal.rgb[p1], c2 = pal.rgb[p2], c3 = pal.rgb[p3];
				const int      r  = int(((c0 >> 16 & 255) + (c1 >> 16 & 255) + (c2 >> 16 & 255) + (c3 >> 16 & 255) + 2) / 4);
				const int      g  = int(((c0 >> 8 & 255) + (c1 >> 8 & 255) + (c2 >> 8 & 255) + (c3 >> 8 & 255) + 2) / 4);
				const int      bl = int(((c0 & 255) + (c1 & 255) + (c2 & 255) + (c3 & 255) + 2) / 4);
				d[x / 2]          = pal.nearest(r, g, bl);
			}
		}
	}

	bool render_cache(
			const Scene& scene, const Art_palette& pal, const std::string& stamp, const std::string& path, int threads,
			Progress& progress, std::string& err, int bands) {
		const int use_bands   = bands > 0 ? std::min(bands, band_count) : band_count;
		progress.total        = use_bands * steps_per_band + 4;
		progress.done         = 0;
		const std::string tmp = path + ".tmp";
		std::error_code   ec;
		std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
		Writer wr;
		wr.file = std::fopen(tmp.c_str(), "wb");
		if (!wr.file) {
			err = "cannot write " + tmp;
			return false;
		}
		const size_t head_bytes = header_fixed + table_bytes();
		{
			std::vector<unsigned char> zeros(head_bytes, 0);    // The header is written last; until then the file is not valid.
			std::fwrite(zeros.data(), 1, zeros.size(), wr.file);
			wr.pos = head_bytes;
		}
		// Level 1 is kept whole (6144 x 6144) for the smaller levels.
		const int            l1w = level_size(1);
		std::vector<uint8_t> level1(size_t(l1w) * size_t(l1w), 0);
		std::atomic<int>     next_band{0};
		auto                 work = [&]() {
            Art_palette          my = pal;    // Its lookup fills in as colours are asked for: one copy for each thread.
            std::vector<uint8_t> canvas;
            std::vector<uint8_t> l0(size_t(level_size(0)) * size_t(band_tiles * base_ppt));
            std::vector<uint8_t> l1;
            for (;;) {
                const int band = next_band.fetch_add(1);
                if (band >= use_bands || progress.cancel || wr.failed) {
                    return;
                }
                draw_band(scene, band * band_tiles, band_tiles, canvas);
                progress.done += 2;
                halve(canvas.data(), level_size(0) * 2, band_tiles * draw_ppt, level_size(0) * 2, my, l0.data(), level_size(0));
                progress.done += 1;
                write_level_tiles(wr, 0, l0.data(), level_size(0), band_tiles * base_ppt, level_size(0), band * 2, 2);
                l1.assign(size_t(l1w) * size_t(band_tiles * base_ppt / 2), 0);
                halve(l0.data(), level_size(0), band_tiles * base_ppt, level_size(0), my, l1.data(), l1w);
                std::memcpy(level1.data() + size_t(band) * l1.size(), l1.data(), l1.size());
                write_level_tiles(wr, 1, l1.data(), l1w, band_tiles * base_ppt / 2, l1w, band, 1);
                progress.done += 1;
            }
		};
		const int nthreads = std::max(1, std::min(threads, use_bands));
		{
			std::vector<std::thread> pool;
			for (int i = 1; i < nthreads; i++) {
				pool.emplace_back(work);
			}
			work();
			for (auto& t : pool) {
				t.join();
			}
		}
		if (progress.cancel || wr.failed) {
			std::fclose(wr.file);
			std::filesystem::remove(tmp, ec);
			err = progress.cancel ? "cancelled" : "write failed";
			return false;
		}
		// The smaller levels from level 1.
		{
			Art_palette          my   = pal;
			std::vector<uint8_t> prev = std::move(level1);
			int                  pw   = l1w;
			for (int l = 2; l < levels; l++) {
				const int            w = level_size(l);
				std::vector<uint8_t> cur(size_t(w) * size_t(w), 0);
				halve(prev.data(), pw, pw, pw, my, cur.data(), w);
				write_level_tiles(wr, l, cur.data(), w, w, w, 0, level_tiles(l));
				prev = std::move(cur);
				pw   = w;
			}
			progress.done += 4;
		}
		// The header and tables.
		std::vector<unsigned char> head(head_bytes, 0);
		std::memcpy(head.data(), file_magic, 8);
		put32(head.data() + 8, file_version);
		put32(head.data() + 12, levels);
		put32(head.data() + 16, tile_px);
		put32(head.data() + 20, 0);
		std::memcpy(head.data() + 24, stamp.c_str(), std::min<size_t>(16, stamp.size()));
		for (int i = 0; i < 256; i++) {
			put32(head.data() + 40 + 4 * i, pal.rgb[i]);
		}
		size_t at = header_fixed;
		for (int l = 0; l < levels; l++) {
			put32(head.data() + at, uint32_t(wr.table[size_t(l)].size()));
			at += 4;
			for (const auto& e : wr.table[size_t(l)]) {
				put64(head.data() + at, e.first);
				put32(head.data() + at + 8, e.second);
				at += 12;
			}
		}
		const bool ok = std::fseek(wr.file, 0, SEEK_SET) == 0 && std::fwrite(head.data(), 1, head.size(), wr.file) == head.size();
		const bool closed = std::fclose(wr.file) == 0;
		if (!ok || !closed) {
			std::filesystem::remove(tmp, ec);
			err = "write failed";
			return false;
		}
		std::filesystem::rename(tmp, path, ec);
		if (ec) {
			std::filesystem::remove(tmp, ec);
			err = "cannot rename the cache file";
			return false;
		}
		return true;
	}

	bool Cache_file::open(const std::string& path, const std::string& stamp) {
		in.close();
		in.clear();
		for (auto& t : table) {
			t.clear();
		}
		in.open(path, std::ios::binary);
		if (!in.is_open()) {
			return false;
		}
		std::vector<unsigned char> head(header_fixed + table_bytes());
		in.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
		if (size_t(in.gcount()) != head.size() || std::memcmp(head.data(), file_magic, 8) != 0
			|| get32(head.data() + 8) != file_version || get32(head.data() + 12) != uint32_t(levels)
			|| get32(head.data() + 16) != uint32_t(tile_px)) {
			in.close();
			return false;
		}
		file_stamp.assign(reinterpret_cast<const char*>(head.data() + 24), 16);
		while (!file_stamp.empty() && file_stamp.back() == '\0') {
			file_stamp.pop_back();
		}
		if (!stamp.empty() && file_stamp != stamp) {
			in.close();
			return false;
		}
		for (int i = 0; i < 256; i++) {
			pal_rgb[i] = get32(head.data() + 40 + 4 * i);
		}
		size_t at = header_fixed;
		for (int l = 0; l < levels; l++) {
			const uint32_t n = get32(head.data() + at);
			at += 4;
			if (n != size_t(level_tiles(l)) * size_t(level_tiles(l))) {
				in.close();
				return false;
			}
			table[l].resize(n);
			for (uint32_t i = 0; i < n; i++) {
				table[l][i].offset = get64(head.data() + at);
				table[l][i].size   = get32(head.data() + at + 8);
				at += 12;
			}
		}
		in.clear();
		return true;
	}

	bool Cache_file::read_tile(int level, int tx, int ty, std::vector<uint8_t>& out) {
		if (!in.is_open() || level < 0 || level >= levels || tx < 0 || ty < 0 || tx >= level_tiles(level)
			|| ty >= level_tiles(level)) {
			return false;
		}
		const Entry& e = table[level][size_t(ty) * size_t(level_tiles(level)) + size_t(tx)];
		if (e.size == 0) {
			return false;
		}
		std::vector<unsigned char> packed(e.size);
		in.clear();
		in.seekg(std::streamoff(e.offset));
		in.read(reinterpret_cast<char*>(packed.data()), std::streamsize(e.size));
		if (uint32_t(in.gcount()) != e.size) {
			return false;
		}
		out.resize(tile_bytes);
		uLongf size = uLongf(tile_bytes);
		return uncompress(out.data(), &size, packed.data(), uLong(e.size)) == Z_OK && size == tile_bytes;
	}

	std::string cache_name(const std::string& game, const std::string& stamp) {
		return game + "-" + stamp + ".wmc";
	}

	void Fog_mask::build(const std::vector<uint8_t>& seen, int blur) {
		revealed.assign(size_t(world_chunks) * world_chunks, 0);
		for (size_t i = 0; i < revealed.size() && i < seen.size(); i++) {
			revealed[i] = seen[i] ? 1 : 0;
		}
		std::vector<int> a(size_t(dim) * dim);
		for (int y = 0; y < dim; y++) {
			for (int x = 0; x < dim; x++) {
				a[size_t(y) * dim + size_t(x)] = revealed[size_t(y / sub) * world_chunks + size_t(x / sub)] ? 255 : 0;
			}
		}
		blur = std::max(0, blur);
		std::vector<int> b(a.size());
		for (int pass = 0; pass < 2 && blur > 0; pass++) {
			// Horizontal then vertical box of radius 'blur' (the edge repeats).
			const int n = 2 * blur + 1;
			for (int y = 0; y < dim; y++) {
				const int* row = a.data() + size_t(y) * dim;
				int*       out = b.data() + size_t(y) * dim;
				int        sum = 0;
				for (int k = -blur; k <= blur; k++) {
					sum += row[std::clamp(k, 0, dim - 1)];
				}
				for (int x = 0; x < dim; x++) {
					out[x] = sum / n;
					sum += row[std::min(dim - 1, x + blur + 1)] - row[std::max(0, x - blur)];
				}
			}
			for (int x = 0; x < dim; x++) {
				int sum = 0;
				for (int k = -blur; k <= blur; k++) {
					sum += b[size_t(std::clamp(k, 0, dim - 1)) * dim + size_t(x)];
				}
				for (int y = 0; y < dim; y++) {
					a[size_t(y) * dim + size_t(x)] = sum / n;
					sum += b[size_t(std::min(dim - 1, y + blur + 1)) * dim + size_t(x)]
						   - b[size_t(std::max(0, y - blur)) * dim + size_t(x)];
				}
			}
		}
		soft.resize(a.size());
		for (size_t i = 0; i < a.size(); i++) {
			soft[i] = uint8_t(std::clamp(a[i], 0, 255));
		}
	}

	int Fog_mask::clear_at(float px, float py) const {
		const float unit = float(base_ppt * chunk_tiles) / float(sub);    // Level 0 pixels per sample.
		const int   cx   = int(std::floor(px / float(base_ppt * chunk_tiles)));
		const int   cy   = int(std::floor(py / float(base_ppt * chunk_tiles)));
		if (!chunk_revealed(cx, cy)) {
			return 0;
		}
		const float fx = px / unit - 0.5f;
		const float fy = py / unit - 0.5f;
		const int   x0 = int(std::floor(fx));
		const int   y0 = int(std::floor(fy));
		const float ax = fx - float(x0);
		const float ay = fy - float(y0);
		auto        at = [&](int x, int y) {
            return int(soft[size_t(std::clamp(y, 0, dim - 1)) * dim + size_t(std::clamp(x, 0, dim - 1))]);
		};
		const float top = float(at(x0, y0)) * (1 - ax) + float(at(x0 + 1, y0)) * ax;
		const float bot = float(at(x0, y0 + 1)) * (1 - ax) + float(at(x0 + 1, y0 + 1)) * ax;
		return int(top * (1 - ay) + bot * ay + 0.5f);
	}

	int level_for_scale(float scale) {
		int level = 0;
		while (level < levels - 1 && scale * float(1 << (level + 1)) <= 1.0001f) {
			level++;
		}
		return level;
	}

	namespace {
		uint32_t hash2(int x, int y) {
			uint32_t h = uint32_t(x) * 0x9E3779B1u ^ uint32_t(y) * 0x85EBCA77u;
			h ^= h >> 15;
			h *= 0x2C1B3C6Du;
			h ^= h >> 12;
			h *= 0x297A2D39u;
			h ^= h >> 15;
			return h;
		}

		float lattice(float x, float y, float cell) {
			const float fx = x / cell;
			const float fy = y / cell;
			const int   ix = int(std::floor(fx));
			const int   iy = int(std::floor(fy));
			float       tx = fx - float(ix);
			float       ty = fy - float(iy);
			tx             = tx * tx * (3 - 2 * tx);
			ty             = ty * ty * (3 - 2 * ty);
			auto v         = [&](int a, int b) {
                return float(hash2(a, b) & 0xff);
			};
			const float top = v(ix, iy) * (1 - tx) + v(ix + 1, iy) * tx;
			const float bot = v(ix, iy + 1) * (1 - tx) + v(ix + 1, iy + 1) * tx;
			return top * (1 - ty) + bot * ty;
		}
	}    // namespace

	int cloud_noise(float x, float y) {
		return int((lattice(x, y, 192.0f) * 2 + lattice(x + 7919, y + 104729, 80.0f)) / 3);
	}

	int compose_view(
			Tile_source& src, const uint32_t* cache_pal, const Art_palette& pal, const Fog_mask& fog, const View& v,
			std::vector<uint8_t>& out) {
		out.assign(size_t(std::max(v.w, 0)) * size_t(std::max(v.h, 0)), 0);
		if (v.w <= 0 || v.h <= 0 || v.scale <= 0) {
			return 0;
		}
		static const int bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
		const int        level     = level_for_scale(v.scale);
		const float      lstep     = 1.0f / float(1 << level);    // Level pixels per level 0 pixel.
		const int        lsize     = level_size(level);
		const int        ltiles    = level_tiles(level);
		int              missing   = 0;
		uint8_t          direct[256];
		for (int i = 0; i < 256; i++) {
			direct[i] = pal.nearest(cache_pal[i]);
		}
		// One tile at a time stays in hand.
		int            have_tx = -1, have_ty = -1;
		const uint8_t* have    = nullptr;
		bool           have_ok = false;
		auto           pixel   = [&](int ix, int iy) -> int {
            ix           = std::clamp(ix, 0, lsize - 1);
            iy           = std::clamp(iy, 0, lsize - 1);
            const int tx = ix / tile_px;
            const int ty = iy / tile_px;
            if (tx != have_tx || ty != have_ty) {
                have_tx = tx;
                have_ty = ty;
                have    = tx < ltiles && ty < ltiles ? src.tile(level, tx, ty) : nullptr;
                have_ok = have != nullptr;
                if (!have_ok) {
                    missing++;
                }
            }
            return have_ok ? int(have[size_t(iy % tile_px) * tile_px + size_t(ix % tile_px)]) : -1;
		};
		const int mist_r = int(v.mist >> 16 & 255), mist_g = int(v.mist >> 8 & 255), mist_b = int(v.mist & 255);
		// The cloud noise changes slowly: one sample for each 4 x 4 block of output pixels.
		std::vector<int> block_noise(size_t(v.w / 4 + 2), 0);
		auto             mist_at = [&](int n, int dx, int dy) -> uint8_t {
            const int d = (bayer[(dy & 3) * 4 + (dx & 3)] - 8);
            const int s = n * v.noise / 128 + d;
            return pal.nearest(mist_r + s, mist_g + s, mist_b + s + 2);
		};
		for (int y = 0; y < v.h; y++) {
			uint8_t*    row = out.data() + size_t(y) * size_t(v.w);
			const float wy  = v.y0 + (float(y) + 0.5f) / v.scale;
			if ((y & 3) == 0) {
				for (size_t bx = 0; bx < block_noise.size(); bx++) {
					block_noise[bx]
							= cloud_noise(v.x0 + (float(bx * 4) + 2.0f) / v.scale, v.y0 + (float(y) + 2.0f) / v.scale) - 128;
				}
			}
			for (int x = 0; x < v.w; x++) {
				const float wx    = v.x0 + (float(x) + 0.5f) / v.scale;
				const int   dx    = int(std::floor(wx));
				const int   dy    = int(std::floor(wy));
				int         clear = 255;
				if (!v.reveal_all) {
					clear = fog.clear_at(wx, wy);
					if (clear <= 0) {
						row[x] = mist_at(block_noise[size_t(x >> 2)], dx, dy);
						continue;
					}
				}
				// Bilinear in colour between the four level pixels round the point.
				const float lx  = wx * lstep - 0.5f;
				const float ly  = wy * lstep - 0.5f;
				const int   x0  = int(std::floor(lx));
				const int   y0  = int(std::floor(ly));
				const int   p00 = pixel(x0, y0);
				const int   p10 = pixel(x0 + 1, y0);
				const int   p01 = pixel(x0, y0 + 1);
				const int   p11 = pixel(x0 + 1, y0 + 1);
				if (p00 < 0 || p10 < 0 || p01 < 0 || p11 < 0) {
					row[x] = mist_at(block_noise[size_t(x >> 2)], dx, dy);
					continue;
				}
				uint8_t map_px = 0;
				int     r = 0, g = 0, b = 0;
				bool    have_rgb = false;
				if (p00 == p10 && p00 == p01 && p00 == p11) {
					map_px = direct[p00];
					if (clear < 255) {
						const uint32_t c = cache_pal[p00];
						r                = int(c >> 16 & 255);
						g                = int(c >> 8 & 255);
						b                = int(c & 255);
						have_rgb         = true;
					}
				} else {
					const float ax  = lx - float(x0);
					const float ay  = ly - float(y0);
					auto        mix = [&](int shift) {
                        const float t = float(int(cache_pal[p00] >> shift & 255)) * (1 - ax)
                                        + float(int(cache_pal[p10] >> shift & 255)) * ax;
                        const float u = float(int(cache_pal[p01] >> shift & 255)) * (1 - ax)
                                        + float(int(cache_pal[p11] >> shift & 255)) * ax;
                        return int(t * (1 - ay) + u * ay + 0.5f);
					};
					r        = mix(16);
					g        = mix(8);
					b        = mix(0);
					have_rgb = true;
					map_px   = pal.nearest(r, g, b);
				}
				if (clear >= 255) {
					row[x] = map_px;
					continue;
				}
				if (!have_rgb) {
					const uint32_t c = cache_pal[p00];
					r                = int(c >> 16 & 255);
					g                = int(c >> 8 & 255);
					b                = int(c & 255);
				}
				// Part way into the mist, with the same noise as the fog proper.
				const int n  = block_noise[size_t(x >> 2)];
				const int s  = n * v.noise / 128 + (bayer[(dy & 3) * 4 + (dx & 3)] - 8);
				const int mr = mist_r + n * v.noise / 128;
				const int mg = mist_g + n * v.noise / 128;
				const int mb = mist_b + n * v.noise / 128 + 2;
				const int a  = clear;
				row[x]       = pal.nearest(
                        (r * a + mr * (255 - a)) / 255 + s / 2, (g * a + mg * (255 - a)) / 255 + s / 2,
                        (b * a + mb * (255 - a)) / 255 + s / 2);
			}
		}
		return missing;
	}
}    // namespace Wmr
