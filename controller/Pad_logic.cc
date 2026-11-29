/*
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
#include "Pad_logic.h"

#include <algorithm>
#include <cmath>

namespace Pad_logic {
	Stick shape_stick(float x, float y, float dead_zone) {
		dead_zone       = std::clamp(dead_zone, 0.0F, 0.95F);
		const float len = std::sqrt((x * x) + (y * y));
		if (len <= dead_zone || len <= 0.0F) {
			return {};
		}
		const float shaped = std::min(1.0F, (len - dead_zone) / (1.0F - dead_zone));
		return {x / len * shaped, y / len * shaped};
	}

	float axis_to_float(int value) {
		const int clamped = std::clamp(value, -32768, 32767);
		return clamped < 0 ? static_cast<float>(clamped) / 32768.0F : static_cast<float>(clamped) / 32767.0F;
	}

	Step cursor_step(Stick s, float pixels_per_second, unsigned frame_ms) {
		const float len = std::sqrt((s.x * s.x) + (s.y * s.y));
		if (len <= 0.0F || pixels_per_second <= 0.0F) {
			return {};
		}
		// Speed is quadratic in the length; the direction is the stick's.
		const float seconds = static_cast<float>(std::min(frame_ms, 100U)) / 1000.0F;
		const float dist    = pixels_per_second * len * len * seconds;
		return {s.x / len * dist, s.y / len * dist};
	}

	Cursor move_cursor(Cursor c, Step s, int max_x, int max_y) {
		c.x = std::clamp(c.x + s.dx, 0.0F, static_cast<float>(std::max(max_x - 1, 0)));
		c.y = std::clamp(c.y + s.dy, 0.0F, static_cast<float>(std::max(max_y - 1, 0)));
		return c;
	}

	std::vector<long> order_targets(std::vector<Target> targets) {
		std::sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) {
			return a.dist != b.dist ? a.dist < b.dist : a.id < b.id;
		});
		std::vector<long> out;
		out.reserve(targets.size());
		for (const auto& t : targets) {
			out.push_back(t.id);
		}
		return out;
	}

	long next_target(const std::vector<long>& ordered, long current) {
		if (ordered.empty()) {
			return -1;
		}
		const auto it = std::find(ordered.begin(), ordered.end(), current);
		if (it == ordered.end()) {
			return ordered.front();
		}
		const auto nxt = it + 1;
		return nxt == ordered.end() ? ordered.front() : *nxt;
	}

	int pick_snap(Point from, float dirx, float diry, const std::vector<Point>& points, int min_dist) {
		const float dlen = std::sqrt((dirx * dirx) + (diry * diry));
		if (dlen <= 0.0F) {
			return -1;
		}
		dirx /= dlen;
		diry /= dlen;
		constexpr float cos_limit = 0.906F;    // cos(25 degrees)
		int             best      = -1;
		float           best_dist = 0;
		for (size_t i = 0; i < points.size(); i++) {
			const auto  dx   = static_cast<float>(points[i].x - from.x);
			const auto  dy   = static_cast<float>(points[i].y - from.y);
			const float dist = std::sqrt((dx * dx) + (dy * dy));
			if (dist < static_cast<float>(min_dist)) {
				continue;
			}
			if (((dx * dirx) + (dy * diry)) / dist < cos_limit) {
				continue;
			}
			if (best < 0 || dist < best_dist) {
				best      = static_cast<int>(i);
				best_dist = dist;
			}
		}
		return best;
	}

	int pick_radial(Stick s, int count, float min_length) {
		if (count <= 0) {
			return -1;
		}
		const float len = std::sqrt((s.x * s.x) + (s.y * s.y));
		if (len < min_length) {
			return -1;
		}
		// Angle clockwise from straight up (screen y grows downwards).
		constexpr float two_pi = 6.28318530718F;
		float           angle  = std::atan2(s.x, -s.y);
		if (angle < 0) {
			angle += two_pi;
		}
		const float slice = two_pi / static_cast<float>(count);
		return static_cast<int>((angle + (slice / 2)) / slice) % count;
	}

	bool trigger_state(bool was_down, float value, float on_level, float off_level) {
		if (was_down) {
			return value > off_level;
		}
		return value >= on_level;
	}
}    // namespace Pad_logic
