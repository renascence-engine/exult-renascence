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
#include "Hires_assets.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace Hires {
	namespace {
		const char* const source_names[]
				= {"shapes", "gumps", "paperdol", "sprites", "faces", "exult", "game", "shortcut", "bodies"};
		constexpr int source_count = 9;

		uint32_t rd32(const uint8_t* p) {
			return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
		}

		int rd16s(const uint8_t* p) {
			return int(int16_t(uint16_t(p[0] | p[1] << 8)));
		}

		constexpr size_t   flex_table = 0x80;
		constexpr uint32_t flex_magic = 0xffff1a00U;
		constexpr int      max_dim    = 4096;
		constexpr int      max_scale  = 8;     // Sources other than faces
		constexpr int      max_faces  = 32;    // The faces and bodies sources (hi-res portraits)
		constexpr int      own_flag   = 0x8000;
	}    // namespace

	int nearest_scale(float ratio, const std::vector<int>& available) {
		int   best  = 0;
		float bestd = 0.0f;
		for (const int s : available) {
			const float d = std::fabs(float(s) - ratio);
			if (best == 0 || d < bestd || (d == bestd && s > best)) {
				best  = s;
				bestd = d;
			}
		}
		return best;
	}

	bool unpack_bits(const uint8_t* in, size_t len, size_t want, std::vector<uint8_t>& out) {
		out.clear();
		out.reserve(want);
		size_t i = 0;
		while (out.size() < want) {
			if (i >= len) {
				return false;
			}
			const int n = in[i++];
			if (n < 128) {
				const size_t cnt = size_t(n) + 1;
				if (i + cnt > len || out.size() + cnt > want) {
					return false;
				}
				out.insert(out.end(), in + i, in + i + cnt);
				i += cnt;
			} else {
				const size_t cnt = size_t(257 - n);    // 129..255 -> 128..2
				if (i >= len || out.size() + cnt > want) {
					return false;
				}
				out.insert(out.end(), cnt, in[i++]);
			}
		}
		return true;
	}

	namespace {
		Sprite scale2x(const Sprite& s) {
			Sprite r;
			r.w    = s.w * 2;
			r.h    = s.h * 2;
			r.hotx = s.hotx * 2;
			r.hoty = s.hoty * 2;
			r.px.resize(size_t(r.w) * size_t(r.h));
			auto at = [&](int x, int y) {
				return s.px[size_t(std::clamp(y, 0, s.h - 1)) * size_t(s.w) + size_t(std::clamp(x, 0, s.w - 1))];
			};
			for (int y = 0; y < s.h; ++y) {
				for (int x = 0; x < s.w; ++x) {
					const uint8_t b  = at(x, y - 1);
					const uint8_t d  = at(x - 1, y);
					const uint8_t e  = at(x, y);
					const uint8_t f  = at(x + 1, y);
					const uint8_t h  = at(x, y + 1);
					const bool    ok = b != h && d != f;
					uint8_t*      o  = &r.px[size_t(2 * y) * size_t(r.w) + size_t(2 * x)];
					o[0]             = ok && d == b ? d : e;
					o[1]             = ok && b == f ? f : e;
					o[r.w]           = ok && d == h ? d : e;
					o[r.w + 1]       = ok && h == f ? f : e;
				}
			}
			return r;
		}

		Sprite scale3x(const Sprite& s) {
			Sprite r;
			r.w    = s.w * 3;
			r.h    = s.h * 3;
			r.hotx = s.hotx * 3;
			r.hoty = s.hoty * 3;
			r.px.resize(size_t(r.w) * size_t(r.h));
			auto at = [&](int x, int y) {
				return s.px[size_t(std::clamp(y, 0, s.h - 1)) * size_t(s.w) + size_t(std::clamp(x, 0, s.w - 1))];
			};
			for (int y = 0; y < s.h; ++y) {
				for (int x = 0; x < s.w; ++x) {
					const uint8_t A = at(x - 1, y - 1), B = at(x, y - 1), C = at(x + 1, y - 1);
					const uint8_t D = at(x - 1, y), E = at(x, y), F = at(x + 1, y);
					const uint8_t G = at(x - 1, y + 1), H = at(x, y + 1), I = at(x + 1, y + 1);
					uint8_t       e[9];
					std::fill(e, e + 9, E);
					if (B != H && D != F) {
						e[0] = D == B ? D : E;
						e[1] = (D == B && E != C) || (B == F && E != A) ? B : E;
						e[2] = B == F ? F : E;
						e[3] = (D == B && E != G) || (D == H && E != A) ? D : E;
						e[5] = (B == F && E != I) || (H == F && E != C) ? F : E;
						e[6] = D == H ? D : E;
						e[7] = (D == H && E != I) || (H == F && E != G) ? H : E;
						e[8] = H == F ? F : E;
					}
					for (int k = 0; k < 9; ++k) {
						r.px[size_t(3 * y + k / 3) * size_t(r.w) + size_t(3 * x + k % 3)] = e[k];
					}
				}
			}
			return r;
		}
	}    // namespace

	Sprite pixel_scale(const Sprite& s, int k) {
		if (s.w <= 0 || s.h <= 0 || s.px.size() != size_t(s.w) * size_t(s.h)) {
			return Sprite();
		}
		switch (k) {
		case 2:
			return scale2x(s);
		case 3:
			return scale3x(s);
		case 4:
			return scale2x(scale2x(s));
		default:
			return Sprite();
		}
	}

	Sprite resample(const Sprite& s, int num, int den) {
		Sprite r;
		if (s.w <= 0 || s.h <= 0 || num <= 0 || den <= 0 || num > 16 * den) {
			return r;
		}
		r.w    = std::max(1, (s.w * num + den / 2) / den);
		r.h    = std::max(1, (s.h * num + den / 2) / den);
		r.hotx = (s.hotx * num + den / 2) / den;
		r.hoty = (s.hoty * num + den / 2) / den;
		r.px.resize(size_t(r.w) * size_t(r.h));
		for (int y = 0; y < r.h; ++y) {
			const int sy = std::min(s.h - 1, y * den / num);
			for (int x = 0; x < r.w; ++x) {
				const int sx              = std::min(s.w - 1, x * den / num);
				r.px[size_t(y) * r.w + x] = s.px[size_t(sy) * s.w + sx];
			}
		}
		return r;
	}

	int Assets::source_from_name(const std::string& name) {
		for (int i = 0; i < source_count; ++i) {
			if (name == source_names[i]) {
				return i;
			}
		}
		return -1;
	}

	const char* Assets::source_name(int source) {
		return source >= 0 && source < source_count ? source_names[source] : "";
	}

	bool Assets::load(std::vector<uint8_t> data) {
		blob.clear();
		recs.clear();
		rows.clear();
		std::fill(std::begin(pal), std::end(pal), 0u);
		if (data.size() < flex_table + 8 || rd32(&data[0x50]) != flex_magic) {
			return false;
		}
		const uint32_t count = rd32(&data[0x54]);
		if (count < 2 || count > 100000 || flex_table + size_t(count) * 8 > data.size()) {
			return false;
		}
		std::vector<std::pair<size_t, size_t>> r;
		for (uint32_t i = 0; i < count; ++i) {
			const size_t off = rd32(&data[flex_table + i * 8]);
			const size_t len = rd32(&data[flex_table + i * 8 + 4]);
			if (off > data.size() || len > data.size() - off) {
				return false;
			}
			r.emplace_back(off, len);
		}
		if (r[0].second != 1024) {
			return false;
		}
		uint32_t p[256];
		for (int i = 0; i < 256; ++i) {
			const uint8_t* c = &data[r[0].first + size_t(i) * 4];
			p[i]             = uint32_t(c[3]) << 24 | uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | uint32_t(c[2]);
		}
		std::map<Key, size_t> parsed;
		std::istringstream    in(std::string(reinterpret_cast<const char*>(&data[r[1].first]), r[1].second));
		std::string           line;
		while (std::getline(in, line)) {
			const size_t hash = line.find('#');
			if (hash != std::string::npos) {
				line.erase(hash);
			}
			std::istringstream ls(line);
			std::string        src;
			int                shape;
			int                frame;
			int                scale;
			size_t             rec;
			if (!(ls >> src >> shape >> frame >> scale >> rec)) {
				continue;    // blank or comment
			}
			const int source = source_from_name(src);
			const int limit  = src == "faces" || src == "bodies" ? max_faces : max_scale;
			if (source < 0 || scale < 1 || scale > limit || rec < 2 || rec >= r.size()) {
				return false;
			}
			parsed[Key(source, shape, frame, scale)] = rec;
		}
		blob = std::move(data);
		recs = std::move(r);
		rows = std::move(parsed);
		std::copy(std::begin(p), std::end(p), pal);
		pal[255] = 0;
		return true;
	}

	std::vector<int> Assets::scales() const {
		std::vector<int> out;
		for (const auto& kv : rows) {
			const int s = std::get<3>(kv.first);
			if (std::find(out.begin(), out.end(), s) == out.end()) {
				out.push_back(s);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	std::vector<int> Assets::scales(int source) const {
		std::vector<int> out;
		for (const auto& kv : rows) {
			const int s = std::get<3>(kv.first);
			if (std::get<0>(kv.first) == source && std::find(out.begin(), out.end(), s) == out.end()) {
				out.push_back(s);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	bool Assets::has(int source, int shape, int frame, int scale) const {
		return rows.count(Key(source, shape, frame, scale)) != 0;
	}

	bool Assets::find(int source, int shape, int frame, int scale, Sprite& out) const {
		uint32_t   unused[256];
		const auto it = rows.find(Key(source, shape, frame, scale));
		if (it == rows.end()) {
			return false;
		}
		const auto [off, len] = recs[it->second];
		if (len >= 2 && (blob[off + 1] & 0x80)) {
			return false;    // An own-palette (face) record is not drawn with the set palette.
		}
		return find_own(source, shape, frame, scale, out, unused);
	}

	bool Assets::find_own(int source, int shape, int frame, int scale, Sprite& out, uint32_t* palette_out) const {
		const auto it = rows.find(Key(source, shape, frame, scale));
		if (it == rows.end()) {
			return false;
		}
		const auto [off, len] = recs[it->second];
		if (len < 8) {
			return false;
		}
		const uint8_t* p     = &blob[off];
		const int      raw_w = p[0] | p[1] << 8;
		const bool     own   = (raw_w & own_flag) != 0;
		const int      w     = raw_w & ~own_flag;
		const int      h     = p[2] | p[3] << 8;
		if (w <= 0 || h <= 0 || w > max_dim || h > max_dim) {
			return false;
		}
		size_t   head         = 8;
		uint32_t own_pal[256] = {};
		if (own) {
			if (len < 9) {
				return false;
			}
			const size_t n = p[8];
			if (n < 1 || n > 254 || len < 9 + n * 4) {
				return false;
			}
			for (size_t i = 0; i < n; ++i) {
				const uint8_t* c = p + 9 + i * 4;
				own_pal[i]       = uint32_t(c[3]) << 24 | uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | uint32_t(c[2]);
			}
			head = 9 + n * 4;
		}
		Sprite s;
		s.w    = w;
		s.h    = h;
		s.hotx = rd16s(p + 4);
		s.hoty = rd16s(p + 6);
		if (!unpack_bits(p + head, len - head, size_t(w) * size_t(h), s.px)) {
			return false;
		}
		if (own) {
			// An index past the table would be a colour that does not exist: refuse the record.
			const size_t n = p[8];
			for (const uint8_t v : s.px) {
				if (v != 255 && v >= n) {
					return false;
				}
			}
		}
		if (palette_out) {
			std::copy(own ? own_pal : pal, (own ? own_pal : pal) + 256, palette_out);
		}
		out = std::move(s);
		return true;
	}
}    // namespace Hires
