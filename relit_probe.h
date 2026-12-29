/*
 *  relit_probe.h - T-10 measurement probe (fix/relit-perf-probe-t10). Not for merging.
 *
 *  Built only with -DRELIT_CAPTURE_SHIM, like relit_shim.h. With RELIT_PROBE=1 it prints one `[probe]` line per
 *  presented frame (microseconds spent in each slot, summed over the frame). RELIT_PROBE_NO<X>=1 switches a stage
 *  off for timing (the picture is wrong then; never used for the gate): NOFENCE, NOSOIL, NOROOF, NOPAVE, NODEPTH.
 *  SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RELIT_PROBE_H
#define RELIT_PROBE_H
#ifdef RELIT_CAPTURE_SHIM
#	include <SDL3/SDL.h>
#	include <iostream>
namespace Relit_probe {
	enum Slot { Fence, Copy, Pave, Soil, Roof, Maps, Submit, Upload, Trees, Prepare, Draw, Present, Show, Blit, Unlock, RT, Count };
	struct State {
		int  us[Count] = {};
		bool print     = false;
	};
	inline bool env(const char* name) {
		const char* v = SDL_getenv(name);
		return v && *v && *v != '0';
	}
	inline State& st() {
		static State s = [] {
			State x;
			x.print = env("RELIT_PROBE");
			return x;
		}();
		return s;
	}
	inline Uint64 now() {
		return SDL_GetPerformanceCounter();
	}
	inline void add(Slot slot, Uint64 t0) {
		st().us[slot] += int((SDL_GetPerformanceCounter() - t0) * 1000000 / SDL_GetPerformanceFrequency());
	}
	// A scope that adds its lifetime to one slot; Frame also prints the line (one per presented show()).
	struct Scope {
		Slot   slot;
		Uint64 t0;
		explicit Scope(Slot s) : slot(s), t0(SDL_GetPerformanceCounter()) {}
		~Scope() {
			add(slot, t0);
		}
	};
	inline void flush();
	struct Frame {
		Uint64 t0 = SDL_GetPerformanceCounter();
		~Frame() {
			add(Show, t0);
			flush();
		}
	};
	inline void flush() {
		State& s = st();
		if (s.print) {
			std::cout << "[probe] " << SDL_GetTicks() << " fence " << s.us[Fence] << " copy " << s.us[Copy] << " pave " << s.us[Pave]
					  << " soil " << s.us[Soil] << " roof " << s.us[Roof] << " maps " << s.us[Maps] << " submit " << s.us[Submit]
					  << " upload " << s.us[Upload] << " trees " << s.us[Trees] << " prepare " << s.us[Prepare] << " draw "
					  << s.us[Draw] << " present " << s.us[Present] << " show " << s.us[Show] << " blit " << s.us[Blit] << " unlock "
					  << s.us[Unlock] << " rt " << s.us[RT] << std::endl;
		}
		for (int& v : s.us) {
			v = 0;
		}
	}
}    // namespace Relit_probe
#	define RELIT_PROBE_OFF(name) ([] { static const bool v = Relit_probe::env(name); return v; }())
#endif
#endif
