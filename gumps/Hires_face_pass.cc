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
#include "Hires_face_pass.h"

#include <algorithm>
#include <cmath>

namespace Hires {
	bool fit_box(int sw, int sh, int bw, int bh, int& x, int& y, int& w, int& h) {
		x = y = w = h = 0;
		if (sw <= 0 || sh <= 0 || bw <= 0 || bh <= 0 || sw > max_face_box || sh > max_face_box || bw > max_face_box
			|| bh > max_face_box) {
			return false;
		}
		// Compare sw/sh with bw/bh without division: the wider picture fills the width.
		if (int64_t(sw) * bh >= int64_t(sh) * bw) {
			w = bw;
			h = std::max(1, int((int64_t(sh) * bw + sw / 2) / sw));
		} else {
			h = bh;
			w = std::max(1, int((int64_t(sw) * bh + sh / 2) / sh));
		}
		w = std::min(w, bw);
		h = std::min(h, bh);
		x = (bw - w) / 2;
		y = (bh - h) / 2;
		return true;
	}

	Sprite resize_nearest(const Sprite& s, int w, int h) {
		Sprite r;
		if (s.w <= 0 || s.h <= 0 || s.px.size() != size_t(s.w) * size_t(s.h) || w <= 0 || h <= 0 || w > max_face_box
			|| h > max_face_box) {
			return r;
		}
		r.w = w;
		r.h = h;
		r.px.resize(size_t(w) * size_t(h));
		for (int y = 0; y < h; ++y) {
			const int sy = std::min(s.h - 1, int((int64_t(y) * 2 + 1) * s.h / (int64_t(h) * 2)));
			for (int x = 0; x < w; ++x) {
				const int sx                            = std::min(s.w - 1, int((int64_t(x) * 2 + 1) * s.w / (int64_t(w) * 2)));
				r.px[size_t(y) * size_t(w) + size_t(x)] = s.px[size_t(sy) * size_t(s.w) + size_t(sx)];
			}
		}
		return r;
	}

	bool compose_face(
			const Assets* set, int shape, int frame, int fw, int fh, const Game_face* game, int bw, int bh, Face_image& out) {
		if (fw <= 0 || fh <= 0 || bw <= 0 || bh <= 0 || bw > max_face_box || bh > max_face_box) {
			return false;
		}
		const int src_face = Assets::source_from_name("faces");
		// Display pixels per game pixel of this face.
		const float ratio  = std::min(float(bw) / float(fw), float(bh) / float(fh));
		auto        finish = [&](Sprite& s, const uint32_t* pal, bool from_set, int scale) {
            int x, y, w, h;
            if (!fit_box(s.w, s.h, bw, bh, x, y, w, h)) {
                return false;
            }
            Sprite r = (w == s.w && h == s.h) ? std::move(s) : resize_nearest(s, w, h);
            if (r.px.empty()) {
                return false;
            }
            out          = Face_image();
            out.x        = x;
            out.y        = y;
            out.w        = r.w;
            out.h        = r.h;
            out.px       = std::move(r.px);
            out.from_set = from_set;
            out.scale    = scale;
            std::copy(pal, pal + 256, out.pal);
            out.pal[255] = 0;
            if (from_set) {
                // A zero table entry means "the layer's own palette colour", so a see-through entry of a
                // set's palette is made transparent here instead.
                for (uint8_t& v : out.px) {
                    if (v != 255 && out.pal[v] == 0) {
                        v = 255;
                    }
                }
            }
            return true;
		};
		if (set && !set->empty() && src_face >= 0) {
			std::vector<int> order = set->scales(src_face);
			std::sort(order.begin(), order.end(), [&](int a, int b) {
				const float da = std::fabs(float(a) - ratio);
				const float db = std::fabs(float(b) - ratio);
				return da != db ? da < db : a > b;
			});
			for (const int sc : order) {
				Sprite   s;
				uint32_t pal[256];
				if (set->find_own(src_face, shape, frame, sc, s, pal) && finish(s, pal, true, sc)) {
					return true;
				}
			}
		}
		if (game && !game->px.px.empty()) {
			Sprite    s = game->px;
			const int k = ratio >= 1.5f ? nearest_scale(ratio, {2, 3, 4}) : 1;
			if (k > 1) {
				s = pixel_scale(s, k);
				if (s.px.empty()) {
					return false;
				}
			}
			return finish(s, game->pal, false, k);
		}
		return false;
	}

	bool has_body(const Assets* set, int shape, int frame) {
		const int src = Assets::source_from_name("bodies");
		if (!set || set->empty() || src < 0) {
			return false;
		}
		for (const int sc : set->scales(src)) {
			if (set->has(src, shape, frame, sc)) {
				return true;
			}
		}
		return false;
	}

	bool compose_body(const Assets* set, int shape, int frame, int bw, int bh, Face_image& out) {
		const int src = Assets::source_from_name("bodies");
		if (!set || set->empty() || src < 0 || bw <= 0 || bh <= 0 || bw > max_face_box || bh > max_face_box) {
			return false;
		}
		// Display pixels per game pixel of the 52 x 78 canvas.
		const float      ratio = std::min(float(bw) / float(body_w), float(bh) / float(body_h));
		std::vector<int> order = set->scales(src);
		std::sort(order.begin(), order.end(), [&](int a, int b) {
			const float da = std::fabs(float(a) - ratio);
			const float db = std::fabs(float(b) - ratio);
			return da != db ? da < db : a > b;
		});
		for (const int sc : order) {
			Sprite   s;
			uint32_t pal[256];
			if (!set->find_own(src, shape, frame, sc, s, pal)) {
				continue;
			}
			int x, y, w, h;
			if (!fit_box(s.w, s.h, bw, bh, x, y, w, h)) {
				continue;
			}
			Sprite r = (w == s.w && h == s.h) ? std::move(s) : resize_nearest(s, w, h);
			if (r.px.empty()) {
				continue;
			}
			out          = Face_image();
			out.x        = x;
			out.y        = y;
			out.w        = r.w;
			out.h        = r.h;
			out.px       = std::move(r.px);
			out.from_set = true;
			out.scale    = sc;
			std::copy(pal, pal + 256, out.pal);
			out.pal[255] = 0;
			// A see-through entry of the record's palette is made transparent (a zero entry would mean "the
			// layer's own colour").
			for (uint8_t& v : out.px) {
				if (v != 255 && out.pal[v] == 0) {
					v = 255;
				}
			}
			return true;
		}
		return false;
	}
}    // namespace Hires
