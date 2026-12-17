/*
 *  relit_climate_core.h - Britannia's weather and the ground it leaves, as pure functions
 *
 *  Copyright (C) 2026  Britannia Relit (adopted from v0.2.1 14347067c climate.cc, GPL-2.0-or-later)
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
#ifndef RELIT_CLIMATE_CORE_H
#define RELIT_CLIMATE_CORE_H
#include "relit_climate.h"
#include "relit_data.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
// (The numbers are compared with the reference's to 1e-5: no fused multiply-adds, as in the build that made them.)
#if defined(__clang__)
#	pragma STDC FP_CONTRACT OFF
#endif
/*
 *  The weather over a tile at a time, and what it leaves on the ground, from climate.cc (v0.2.1).  No game state and no
 *  SDL: the game's regions and calendar come in as a Relit_data, and the ground that is always snow and ice as a
 *  function.  Header only, so the unit test (relit_climate_test.cc) runs the same code as the game.
 *  (Changed from v0.2.1: the Region tables and the calendar are hd_lights.txt rows (relit_data.h), not C++.  The
 *  expressions are theirs and are kept as written, so the numbers are theirs to the last bit that float arithmetic
 *  allows.  The 0.75 and 0.625 offsets of the wet season and the fog season are theirs, as in the code.)
 */
namespace Relit_climate_core {
	constexpr double tau = 6.283185307179586;

	// How much of the ground round a tile is snow and ice for good, 0-1 (the game's, Frozen_at in relit_climate.cc).
	using Frozen_fn = float (*)(double tx, double ty);

	inline float smoothstep(float a, float b, float x) {
		const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
		return t * t * (3 - 2 * t);
	}

	// A bump around 'at' (hours of the day, wrapping), 'width' wide.
	inline float bell(double hour, double at, double width) {
		double d = std::fmod(std::abs(hour - at), 24.0);
		d        = std::min(d, 24.0 - d) / width;
		return float(std::exp(-d * d));
	}

	inline float hash3(int x, int y, int z) {
		uint32_t h = uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ uint32_t(z) * 0xcb1ab31fu;
		h ^= h >> 13;
		h *= 0x5bd1e995u;
		h ^= h >> 15;
		return float(h & 0xffffffu) / float(0xffffffu);
	}

	// Smooth noise, 0-1.
	inline float noise3(double x, double y, double z) {
		const double fx   = std::floor(x);
		const double fy   = std::floor(y);
		const double fz   = std::floor(z);
		const int    ix   = int(fx);
		const int    iy   = int(fy);
		const int    iz   = int(fz);
		auto         fade = [](double t) {
            return float(t * t * (3 - 2 * t));
		};
		const float ux   = fade(x - fx);
		const float uy   = fade(y - fy);
		const float uz   = fade(z - fz);
		auto        lerp = [](float a, float b, float t) {
            return a + (b - a) * t;
		};
		float c[2];
		for (int k = 0; k < 2; k++) {
			const float a = lerp(hash3(ix, iy, iz + k), hash3(ix + 1, iy, iz + k), ux);
			const float b = lerp(hash3(ix, iy + 1, iz + k), hash3(ix + 1, iy + 1, iz + k), ux);
			c[k]          = lerp(a, b, uy);
		}
		return lerp(c[0], c[1], uz);
	}

	inline float fbm(double x, double y, double z, int octaves) {
		float sum  = 0;
		float amp  = 0.5f;
		float norm = 0;
		for (int i = 0; i < octaves; i++) {
			sum += amp * noise3(x, y, z);
			norm += amp;
			x = x * 2.03 + 17.1;
			y = y * 2.03 - 9.7;
			z = z * 1.7 + 3.3;
			amp *= 0.55f;
		}
		return sum / norm;
	}

	// The sun on a day (game minutes): hours from sunrise to sunset (round 13:00), and its height at noon.
	inline void sun_for(const Relit_data::Calendar& c, double minutes, float& day_length, float& peak) {
		const double doy    = std::fmod(minutes / (60.0 * 24) + c.start_day, double(c.year_days));
		const float  summer = float(std::cos(tau * (doy / c.year_days - c.summer_phase)));
		day_length          = c.day_mid + c.day_amp * summer;    // 4:15-21:45 at midsummer, 8:30-17:30 at midwinter.
		peak                = c.peak_mid + c.peak_amp * summer;
	}

	// How much sun (0-1) there is at a time (game minutes).
	inline float daylight(const Relit_data::Calendar& c, double minutes) {
		float length;
		float peak;
		sun_for(c, minutes, length, peak);
		const double day_t = (std::fmod(minutes / 60.0, 24.0) - (13.0 - 0.5 * length)) / length;
		return std::clamp(float(std::sin(day_t * tau / 2)), 0.0f, 1.0f) * peak / 64;
	}

	// The ground over one game hour of weather (at 'minutes').
	inline void step(const Relit_data::Calendar& c, Climate::Ground& g, const Climate::Sky& s, double minutes) {
		const float sun  = (1 - s.cloud) * daylight(c, minutes);
		float       melt = 0;
		g.snow           = std::min(g.snow + 0.6f * s.snow, 1.0f);
		if (s.temp > 0) {    // Thaw: warmth, sun and rain.
			melt = std::min(g.snow, 0.04f * s.temp + 0.25f * sun * std::min(s.temp / 3, 1.0f) + 0.3f * s.rain);
		}
		g.snow -= melt;
		g.wet += 1.2f * s.rain + 0.1f * s.fog + 0.8f * melt;
		// Water standing in the hollows freezes over in a frost, and thaws again.  (The ice lies for days: it doesn't
		// soak away or dry off.)
		if (s.temp < 0) {
			const float freeze = std::min({g.wet, 1.0f, 0.15f - 0.1f * s.temp});
			g.ice              = std::min(g.ice + freeze, 1.0f);
			g.wet -= freeze;
		} else {
			const float thaw = std::min(g.ice, 0.08f * s.temp + 0.3f * sun + 0.4f * s.rain);
			g.ice -= thaw;
			g.wet += thaw;
		}
		g.ice = std::max(g.ice - 0.004f, 0.0f);
		if (s.rain < 0.05f) {    // Drying.
			g.wet -= 0.05f + 0.012f * std::max(s.temp, 0.0f) + 0.15f * sun;
		}
		g.wet = std::clamp(g.wet, 0.0f, 1.0f);
	}

	// The weather over a tile at a time (game minutes since day 0).
	inline Climate::Sky sample(const Relit_data& d, Frozen_fn frozen_at, double tx, double ty, double minutes) {
		const Relit_data::Calendar& cal   = d.calendar;
		const double                hours = minutes / 60.0;
		const double                hour  = std::fmod(hours, 24.0);
		const double                doy   = std::fmod(hours / 24.0 + cal.start_day, double(cal.year_days));
		// By region.
		float wet   = 0;
		float storm = 0;
		float fog   = 0;
		float cold  = 0;
		float gloom = 0;
		float dry   = 0;
		float mild  = 0;
		for (const Relit_data::Weather_region& r : d.regions) {
			const float dist = float(std::hypot(tx - r.x, ty - r.y));
			const float w    = 1 - smoothstep(0.5f * r.r, r.r, dist);
			if (w <= 0) {
				continue;
			}
			wet += w * r.wet;
			storm += w * r.storm;
			fog += w * r.fog;
			cold += w * r.cold;
			gloom = std::max(gloom, w * r.gloom);
			dry   = std::max(dry, w * r.dry);
			mild  = std::max(mild, w * r.mild);
		}
		// The seasons: 1 at midsummer, -1 at midwinter.  Late autumn and winter are the wettest.
		const float summer = float(std::cos(tau * (doy / cal.year_days - cal.summer_phase)));
		const float rainy  = 0.03f * float(std::cos(tau * (doy / cal.year_days - 0.75)));
		// Winter: grey skies, and snow often.
		const float winter = std::max(-summer, 0.0f);
		// Fronts come in from the west, the wind veering slowly.
		const double dx = hours * 150 + 500 * std::sin(hours / 41.0);
		const double dy = 350 * std::sin(hours / 57.0 + 1.3) + hours * 20;
		float        h  = fbm((tx - dx) / 900, (ty - dy) / 900, hours / 20, 3);
		// Summer afternoons: showers and thunder build up.
		const float heat = std::max(summer, 0.0f) * bell(hour, 16, 3);
		h += wet + rainy + 0.05f * heat + 0.06f * winter - 0.35f * dry;

		Climate::Sky s;
		// (The desert sees a cloud now and then, never rain.)
		s.cloud = std::max(smoothstep(0.43f, 0.70f, h + 0.25f * dry), gloom);
		s.temp  = 8 + 13 * summer + 4 * float(std::cos(tau * (hour - 15) / 24)) * (1 - 0.6f * s.cloud)
				 + (float(ty) / 3072 - 0.45f) * 8 - cold + dry * (5 + 4 * winter) + mild * (0.5f - 0.5f * summer);
		// (Never above freezing on ground that's always snow and ice.)
		if (const float frozen = frozen_at ? frozen_at(tx, ty) : 0.0f; frozen > 0) {
			s.temp = std::min(s.temp, s.temp * (1 - frozen) - 5.0f * frozen);
		}
		// Snow falls from lighter cloud than rain does.
		const float flakes = 1 - smoothstep(0.0f, 2.0f, s.temp);
		const float lo     = 0.615f - 0.045f * flakes;
		const float precip = smoothstep(lo, lo + 0.085f, h) * (1 - dry);
		s.snow             = precip * flakes * (1 - smoothstep(0.3f, 0.6f, dry));
		// Rain alone is steady and no harder than half; a thunderstorm pours.
		s.storm = smoothstep(0.64f, 0.74f, h + storm + 0.08f * heat) * smoothstep(5, 11, s.temp) * smoothstep(0.3f, 0.6f, precip);
		s.rain  = precip * (1 - flakes) * (0.5f + 0.5f * s.storm);
		// Gales: now and then a deep front brings a hard wind for some hours, most often in the winter and over the
		// cold north; with snow falling, a blizzard (the snow heavier, driven on the wind).
		const float gust = fbm((tx - dx) / 1300 + 71.0, (ty - dy) / 1300 - 23.0, hours / 11 + 300, 2) + 0.08f * winter
						   - 0.06f * std::max(summer, 0.0f) + 0.3f * (h - 0.6f) + 0.008f * cold;
		s.gale = smoothstep(0.74f, 0.82f, gust) * (1 - dry);
		s.snow = std::min(s.snow * (1 + 0.5f * s.gale), 1.0f);
		// Fog: round sunrise, in the damp lowlands, mostly in autumn; gone by the afternoon.
		float day_length;
		float peak;
		sun_for(cal, minutes, day_length, peak);
		const float f = fbm(tx / 650 + 37.0, ty / 650 - 11.0, hours / 5 + 101, 2) + fog
						+ 0.12f * bell(hour, 13.5 - 0.5 * day_length, 2.2) - 0.10f * bell(hour, 14, 3.5)
						+ 0.07f * float(std::cos(tau * (doy / cal.year_days - 0.625))) + 0.25f * (h - 0.5f);
		s.fog   = smoothstep(0.70f, 0.80f, f) * (1 - 0.7f * precip) * (1 - dry);
		s.cloud = std::max(s.cloud, 0.5f * s.fog);
		return s;
	}

	// The ground there then, from the weather of the days before.
	inline Climate::Ground ground_at(const Relit_data& d, Frozen_fn frozen_at, double tx, double ty, double minutes) {
		const long      now = long(std::floor(minutes / 60));
		Climate::Ground g;
		for (long h = std::max(now - long(d.climate.history_hours), 0L); h < now; h++) {
			step(d.calendar, g, sample(d, frozen_at, tx, ty, h * 60.0 + 30), h * 60.0 + 30);
		}
		g.snow = std::max(g.snow, frozen_at ? frozen_at(tx, ty) : 0.0f);    // (It always lies there.)
		return g;
	}
}    // namespace Relit_climate_core
#endif
