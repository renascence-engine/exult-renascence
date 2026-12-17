/*
 *  relit_shim.h - Capture and determinism shim for test builds.
 *
 *  Copyright (C) 2026  Britannia Relit
 *  Shim additions Copyright (C) 2026  the Serpent Isle Restored project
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
#ifndef RELIT_SHIM_H
#define RELIT_SHIM_H
/*
 *  Test-only hooks for the lighting comparison harness.  Built only with
 *  -DRELIT_CAPTURE_SHIM (make -f Makefile.mingw RELIT_CAPTURE_SHIM=1).  Without
 *  it every hook below is a no-op that the compiler removes, so a normal build
 *  is unchanged.
 *
 *  With it:
 *    - the clock the lighting reads (SDL_GetTicks in gamerend.cc and
 *      lightrender.cc, and so u.tex_size[2]) is held at EXULT_SHIM_CLOCK_MS
 *      (default 10000) until the dev script's 'shimclock' moves it;
 *    - rand() is seeded from EXULT_SHIM_SEED (default 12345);
 *    - vsync is off;
 *    - EXULT_HIDDEN_WINDOW=1 creates the window hidden;
 *    - EXULT_SHIM_STILL=1 starts the game still (see 'still' below);
 *    - EXULT_SHIM_STEP_MS=n runs the game's own clock (SDL_GetTicks in the
 *      files that drive the game: the time queue, walking, people, combat
 *      and the dev script's waits) n ms on per main-loop pass, so what
 *      happens before 'still on' depends on the pass count, not on speed;
 *    - the dev script gets 'still on|off', 'shimclock <ms>' and 'dump <dir>'.
 */
#ifdef RELIT_CAPTURE_SHIM
#	include <SDL3/SDL.h>
#	include <algorithm>
#	include <cstdint>
#	include <iterator>
#	include <cstdio>
#	include <cstdlib>
#	include <fstream>
#	include <iostream>
#	include <string>
#	include <vector>

namespace Relit_shim {
	struct Entry {
		std::string name;
		size_t      bytes = 0;
		int         w = 0, h = 0;
		std::string format;
		uint64_t    hash = 0;
	};

	struct State {
		Uint64             clock_ms        = 10000;
		unsigned           seed            = 12345;
		bool               still           = false;
		bool               dumping         = false;
		bool               wildlife_was_on = true;
		bool               wildlife_held   = false;    // (Wildlife was switched off by 'still'.)
		Uint64             step_ms         = 0;        // (EXULT_SHIM_STEP_MS; 0: real time.)
		Uint64             steps           = 0;        // Main-loop passes so far.
		std::string        dir;
		std::vector<Entry> entries;

		State() {
			if (const char* c = SDL_getenv("EXULT_SHIM_CLOCK_MS")) {
				clock_ms = Uint64(std::strtoull(c, nullptr, 10));
			}
			if (const char* s = SDL_getenv("EXULT_SHIM_SEED")) {
				seed = unsigned(std::strtoul(s, nullptr, 10));
			}
			still = SDL_getenv("EXULT_SHIM_STILL") != nullptr;    // (Still from the first frame.)
			if (const char* t = SDL_getenv("EXULT_SHIM_STEP_MS")) {
				step_ms = Uint64(std::strtoull(t, nullptr, 10));
			}
		}
	};

	// The reference's per-frame timers (dev command 'track', bench-5080.sh), microseconds; and where the camera
	// and the Avatar were when last painted.
	struct Prof {
		int logic = 0, paint = 0, lights = 0, present = 0;
		int cam_x = 0, cam_y = 0, av_x = 0, av_y = 0;
	};

	inline Prof& prof() {
		static Prof p;
		return p;
	}

	inline int micros_since(Uint64 t0) {
		return int((SDL_GetPerformanceCounter() - t0) * 1000000 / SDL_GetPerformanceFrequency());
	}

	inline State& state() {
		static State s;
		return s;
	}

	// The held clock, in place of SDL_GetTicks.
	inline Uint64 ticks() {
		return state().clock_ms;
	}

	// The game's own clock, in place of SDL_GetTicks where the game is driven
	// from (EXULT_SHIM_STEP_MS): from a fixed start, step_ms per main-loop pass.
	inline Uint64 game_ticks() {
		const State& s = state();
		return s.step_ms ? 100000 + s.steps * s.step_ms : SDL_GetTicks();
	}

	inline void step() {    // Once per main-loop pass.
		state().steps++;
	}

	inline unsigned seed(unsigned) {
		return state().seed;
	}

	inline bool still() {
		return state().still;
	}

	inline bool dumping() {
		return state().dumping;
	}

	inline uint64_t fnv1a64(const void* data, size_t n) {
		uint64_t h = 1469598103934665603ull;
		auto*    p = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < n; i++) {
			h = (h ^ p[i]) * 1099511628211ull;
		}
		return h;
	}

	inline bool begin_dump(const std::string& dir) {
		State& s = state();
		if (!SDL_CreateDirectory(dir.c_str())) {
			std::cerr << "[shim] can't make '" << dir << "': " << SDL_GetError() << std::endl;
			return false;
		}
		s.dir     = dir;
		s.dumping = true;
		s.entries.clear();
		return true;
	}

	// One raw file <dir>/<name>.bin and a manifest row.
	inline void dump_bytes(const char* name, const void* data, size_t bytes, int w = 0, int h = 0, const char* format = "") {
		State& s = state();
		if (!s.dumping || !data) {
			return;
		}
		std::ofstream out(s.dir + "/" + name + ".bin", std::ios::binary);
		out.write(static_cast<const char*>(data), std::streamsize(bytes));
		s.entries.push_back({name, bytes, w, h, format, fnv1a64(data, bytes)});
	}

	// Rows of row_bytes, pitch apart, packed tight.
	inline void dump_rows(
			const char* name, const unsigned char* data, size_t row_bytes, int rows, size_t pitch, int w, int h,
			const char* format) {
		if (!state().dumping || !data) {
			return;
		}
		std::vector<unsigned char> packed(row_bytes * size_t(rows));
		for (int y = 0; y < rows; y++) {
			std::copy(
					data + size_t(y) * pitch, data + size_t(y) * pitch + row_bytes,
					packed.begin() + std::ptrdiff_t(size_t(y) * row_bytes));
		}
		dump_bytes(name, packed.data(), packed.size(), w, h, format);
	}

	// The current render target, read back.
	inline void dump_target(SDL_Renderer* renderer, const char* name) {
		if (!state().dumping) {
			return;
		}
		SDL_Surface* surf = SDL_RenderReadPixels(renderer, nullptr);
		if (!surf) {
			std::cerr << "[shim] readback of " << name << " failed: " << SDL_GetError() << std::endl;
			return;
		}
		const int bpp = SDL_BYTESPERPIXEL(surf->format);
		dump_rows(
				name, static_cast<const unsigned char*>(surf->pixels), size_t(surf->w) * size_t(bpp), surf->h, size_t(surf->pitch),
				surf->w, surf->h, SDL_GetPixelFormatName(surf->format));
		SDL_DestroySurface(surf);
	}

	// Adds a file written by someone else (the presented frame) to the manifest.
	inline void note_file(const char* name, const std::string& path) {
		State&        s = state();
		std::ifstream in(path, std::ios::binary);
		if (!in) {
			return;
		}
		std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		s.entries.push_back({name, bytes.size(), 0, 0, "png", fnv1a64(bytes.data(), bytes.size())});
	}

	inline void end_dump() {
		State& s = state();
		if (!s.dumping) {
			return;
		}
		s.dumping = false;
		std::ofstream out(s.dir + "/manifest.txt");
		out << "# relit capture manifest v1\n";
		out << "# hash: FNV-1a 64-bit over the bytes of the file, lower-case hex\n";
		out << "clock_ms\t" << s.clock_ms << "\nseed\t" << s.seed << "\n";
		out << "# name\tfile\tbytes\twidth\theight\tformat\thash\n";
		for (const Entry& e : s.entries) {
			char hex[17];
			std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(e.hash));
			out << e.name << "\t" << e.name << (e.format == "png" ? ".png" : ".bin") << "\t" << e.bytes << "\t" << e.w << "\t"
				<< e.h << "\t" << e.format << "\t" << hex << "\n";
		}
		std::cout << "[shim] dumped " << s.entries.size() << " files to " << s.dir << std::endl;
	}
}    // namespace Relit_shim
#else
namespace Relit_shim {
	inline void step() {}

	constexpr bool still() {
		return false;
	}

	constexpr unsigned seed(unsigned fallback) {
		return fallback;
	}
}    // namespace Relit_shim
#endif
#endif
