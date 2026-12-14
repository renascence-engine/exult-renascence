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
#include "Hires_bars.h"

#include <algorithm>
#include <cmath>

namespace Hires {
	Bar_layout layout_bar(int value, int max, int x, int y, int gw, int gh, float ratio) {
		Bar_layout b;
		if (gw <= 0 || gh <= 0 || !(ratio > 0.0f) || ratio > 64.0f) {
			return b;
		}
		const int x0 = int(std::lround(float(x) * ratio));
		const int y0 = int(std::lround(float(y) * ratio));
		const int x1 = int(std::lround(float(x + gw) * ratio));
		const int y1 = int(std::lround(float(y + gh) * ratio));
		b.outer      = {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
		b.edge       = 1;
		const int iw = b.outer.w - 2 * b.edge;
		const int ih = b.outer.h - 2 * b.edge;
		if (iw <= 0 || ih <= 0 || max <= 0 || value <= 0) {
			return b;
		}
		const int v = std::min(value, max);
		int       w = int(std::lround(double(iw) * double(v) / double(max)));
		if (w >= iw && v < max) {
			w = iw - 1;
		}
		w      = std::max(1, w);
		b.fill = {b.outer.x + b.edge, b.outer.y + b.edge, w, ih};
		return b;
	}

	Rgba mix(Rgba a, Rgba b, float t) {
		t         = std::clamp(t, 0.0f, 1.0f);
		auto lerp = [t](uint8_t p, uint8_t q) {
			return uint8_t(std::lround(float(p) + (float(q) - float(p)) * t));
		};
		return {lerp(a.r, b.r), lerp(a.g, b.g), lerp(a.b, b.b), lerp(a.a, b.a)};
	}

	Rgba bar_top(Rgba base) {
		return mix(base, {255, 255, 255, base.a}, 0.35f);
	}

	Rgba bar_bottom(Rgba base) {
		return mix(base, {0, 0, 0, base.a}, 0.35f);
	}

	int bar_steps(int rows, int max_steps) {
		return std::clamp(rows, 1, std::max(1, max_steps));
	}

	Rgba bar_row(Rgba base, int row, int rows, int steps) {
		if (rows <= 1 || steps <= 1) {
			return base;
		}
		row           = std::clamp(row, 0, rows - 1);
		steps         = std::min(steps, rows);
		const int   q = row * steps / rows;    // 0..steps-1
		const float t = float(q) / float(steps - 1);
		return mix(bar_top(base), bar_bottom(base), t);
	}
}    // namespace Hires
