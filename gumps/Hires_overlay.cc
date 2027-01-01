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
#include "Hires_overlay.h"

#include "Configuration.h"
#include "Custom_bar.h"
#include "Gump.h"
#include "Hires_assets.h"
#include "Hires_bars.h"
#include "Hires_body.h"
#include "Hires_face.h"
#include "Hires_sink.h"
#include "Mui_font.h"
#include "Mui_router.h"
#include "databuf.h"
#include "game.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "palette.h"
#include "shapeid.h"
#include "utils.h"
#include "vgafile.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace Hires_overlay {
	namespace {
		constexpr const char* patch_set   = "<PATCH>/hires_overlays.flx";
		constexpr int         set_colours = 192;    // Palette entries 0..191 belong to the art set, 192..254 are made per pass.
		Hires::Assets         assets;
		bool                  assets_tried = false;
		Report                last;

		struct Native {
			int layer  = -1;
			int tlayer = -1;    // Text, in the game palette
			int w      = 0;
			int h      = 0;
		};

		std::map<std::pair<const Gump*, int>, Native> natives;
		std::vector<int>                              set_scales;
		// Decoded sprites, already at the layer ratio: (file, shape, frame, ratio x 1000, hi-res?) -> sprite
		// (an empty sprite: none). Cleared when it grows past a few hundred entries or the set changes.
		using Sprite_key = std::tuple<int, int, int, int, bool>;
		std::map<Sprite_key, Hires::Sprite> sprite_cache;
		constexpr size_t                    cache_limit = 512;

		// The option, read once and again on refresh_config(): no config lookup per frame.
		int option_state = -1;

		bool option_on() {
			if (option_state < 0) {
				std::string v;
				config->value("config/video/hires_overlays/enabled", v, "no");
				option_state = v == "yes" ? 1 : 0;
				// Test hook: EXULT_HIRES_OVERLAYS=1 or 0 overrides the option.
				if (const char* env = std::getenv("EXULT_HIRES_OVERLAYS"); env && *env) {
					option_state = *env != '0' ? 1 : 0;
				}
			}
			return option_state == 1;
		}

		std::vector<uint8_t> read_source(IDataSource& in) {
			std::vector<uint8_t> out;
			if (in.good() && in.getAvail() > 0) {
				out.resize(in.getAvail());
				in.read(out.data(), out.size());
			}
			return out;
		}

		// Load once: the patch folder's set, else the game's bundled one. One failed open per game.
		void load_assets() {
			// Per game: a change of game (or of mod, which changes <PATCH>) loads again.
			static std::string loaded_for;
			const std::string  now = std::to_string(int(Game::get_game_type())) + "|" + get_system_path("<PATCH>");
			if (assets_tried && now == loaded_for) {
				return;
			}
			loaded_for = now;
			assets     = Hires::Assets();
			sprite_cache.clear();
			assets_tried = true;
			// The mod's set replaces the bundled one (as <PATCH>/seasons.txt does).
			if (is_system_path_defined("<PATCH>") && U7exists(patch_set)) {
				IFileDataSource in(patch_set);
				assets.load(read_source(in));
			}
			if (assets.empty() && game) {
				const str_int_pair& resource = game->get_resource("files/hires_overlays");
				if (resource.str && *resource.str) {
					IExultDataSource in(resource.str, resource.num);
					assets.load(read_source(in));
				}
			}
			set_scales = assets.scales();
		}

		struct Rgb {
			int r;
			int g;
			int b;
		};

		int dist2(const Rgb& a, const Rgb& b) {
			return (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b);
		}

		Rgb rgb_of(uint32_t argb) {
			return {int(argb >> 16 & 255), int(argb >> 8 & 255), int(argb & 255)};
		}
	}    // namespace

	// The drawing target of one pass.
	class Canvas : public Hires_sink {
	public:
		Canvas(Native& n, Image_buffer8* b, Image_buffer8* tb, float r)
				: nat(n), buf(b), tbuf(tb), ratio(r), scale(Hires::nearest_scale(r, set_scales)) {
			std::copy(assets.palette(), assets.palette() + set_colours, table);
			std::fill(table + set_colours, table + 256, 0u);
			std::fill(game_lut, game_lut + 256, int16_t(-1));
			for (int i = 0; i < 256; ++i) {
				index_argb[i] = 0;
			}
			++last.passes;
			last.scale = scale;
		}

		Native&                 nat;
		Image_buffer8*          buf;
		Image_buffer8*          tbuf;
		float                   ratio;
		int                     scale;
		uint32_t                table[256];
		int                     next_dyn = set_colours;
		std::map<uint32_t, int> dyn;
		int16_t                 game_lut[256];
		uint32_t                index_argb[256];    // Per-pass colours of palette indices (0 = the game palette's)
		bool                    text_used = false;
		Hires::Sprite           tmp;

		int nx(int gx) const {
			return int(std::lround(float(gx) * ratio));
		}

		// The layer index of a colour: the art set's nearest opaque entry for an opaque colour
		// when it is close, else a made one while free, else the nearest of all.
		int colour(uint32_t argb) {
			if ((argb >> 24) == 0) {
				return 255;
			}
			const Rgb want = rgb_of(argb);
			if ((argb >> 24) == 255) {
				for (int i = 0; i < set_colours; ++i) {
					if ((table[i] >> 24) == 255 && dist2(rgb_of(table[i]), want) <= 12) {
						return i;
					}
				}
			}
			const auto it = dyn.find(argb);
			if (it != dyn.end()) {
				return it->second;
			}
			if (next_dyn < 255) {
				table[next_dyn] = argb;
				dyn[argb]       = next_dyn;
				return next_dyn++;
			}
			int best = 0;
			int bd   = INT_MAX;
			for (int i = 0; i < 255; ++i) {
				if ((table[i] >> 24) != (argb >> 24) && (table[i] >> 24) != 255) {
					continue;
				}
				const int d = dist2(rgb_of(table[i]), want);
				if (d < bd) {
					bd   = d;
					best = i;
				}
			}
			return best;
		}

		// A game palette index as a layer index.
		int game_colour(unsigned char idx) {
			if (idx == 255) {
				return 255;
			}
			if (game_lut[idx] >= 0) {
				return game_lut[idx];
			}
			uint32_t argb = index_argb[idx];
			if (!argb) {
				const uint32* tr = Shape_manager::get_instance()->get_translucency_argb();
				if (tr && tr[idx]) {
					argb = tr[idx];
				} else {
					const Palette* p = Game_window::get_instance()->get_pal();
					auto           c = [&](int v) {
                        return uint32_t(std::min(255, v * 255 / 63));
					};
					argb = 0xff000000u | c(p->get_red(idx)) << 16 | c(p->get_green(idx)) << 8 | c(p->get_blue(idx));
				}
			}
			game_lut[idx] = int16_t(colour(argb));
			return game_lut[idx];
		}

		// The clip, in layer pixels: x0, y0, x1, y1.
		int clip[4] = {0, 0, INT_MAX, INT_MAX};

		void set_clip(int x, int y, int w, int h) override {
			clip[0] = nx(x);
			clip[1] = nx(y);
			clip[2] = nx(x + w);
			clip[3] = nx(y + h);
		}

		void clear_clip() override {
			clip[0] = clip[1] = 0;
			clip[2] = clip[3] = INT_MAX;
		}

		void put_rect(int idx, int x0, int y0, int x1, int y1) {
			x0 = std::max({x0, 0, clip[0]});
			y0 = std::max({y0, 0, clip[1]});
			x1 = std::min({x1, int(buf->get_width()), clip[2]});
			y1 = std::min({y1, int(buf->get_height()), clip[3]});
			if (x1 > x0 && y1 > y0) {
				buf->fill8(static_cast<unsigned char>(idx), x1 - x0, y1 - y0, x0, y0);
			}
		}

		void put_sprite(const Hires::Sprite& s, int x, int y, const int* lut) {
			const int      bw    = int(buf->get_width());
			const int      bh    = int(buf->get_height());
			const int      pitch = int(buf->get_line_width());
			unsigned char* bits  = buf->get_bits();
			for (int sy = 0; sy < s.h; ++sy) {
				const int dy = y + sy;
				if (dy < 0 || dy >= bh || dy < clip[1] || dy >= clip[3]) {
					continue;
				}
				for (int sx = 0; sx < s.w; ++sx) {
					const int dx = x + sx;
					if (dx < 0 || dx >= bw || dx < clip[0] || dx >= clip[2]) {
						continue;
					}
					const uint8_t p = s.px[size_t(sy) * size_t(s.w) + size_t(sx)];
					if (p != 255) {
						bits[dy * pitch + dx] = lut ? static_cast<unsigned char>(lut[p]) : p;
					}
				}
			}
		}

		// The hi-res sprite for a shape at the nearest scale that has one, resampled to the layer ratio.
		bool find_sprite(const ShapeID& id, Hires::Sprite& out) const {
			std::vector<int> order = set_scales;
			std::sort(order.begin(), order.end(), [&](int a, int b) {
				return std::fabs(float(a) - ratio) < std::fabs(float(b) - ratio);
			});
			for (const int sc : order) {
				Hires::Sprite s;
				if (!assets.find(id.get_shapefile(), id.get_shapenum(), id.get_framenum(), sc, s)) {
					continue;
				}
				if (std::fabs(ratio / float(sc) - 1.0f) > 0.02f) {
					s = Hires::resample(s, int(std::lround(ratio * 1000.0f)), sc * 1000);
					if (s.px.empty()) {
						continue;
					}
				}
				out = std::move(s);
				return true;
			}
			return false;
		}

		// The game-resolution art of a shape as game palette indices, scaled with the pixel-art scaler of the
		// nearest whole factor (2, 3 or 4), then to the layer ratio. This is how a face or an item icon with no
		// entry in the set is drawn, from the player's own game files.
		bool game_sprite(const ShapeID& id, Hires::Sprite& out) const {
			Shape_frame* f = id.get_shape();
			if (!f || !f->get_data() || f->get_width() <= 0 || f->get_height() <= 0 || f->get_width() > 1024
				|| f->get_height() > 1024) {
				return false;
			}
			const int     w = f->get_width();
			const int     h = f->get_height();
			Image_buffer8 src(w, h);
			src.fill8(255);
			f->paint(&src, f->get_xleft(), f->get_yabove());
			Hires::Sprite s;
			s.w    = w;
			s.h    = h;
			s.hotx = f->get_xleft();
			s.hoty = f->get_yabove();
			s.px.resize(size_t(w) * size_t(h));
			const unsigned char* bits  = src.get_bits();
			const int            pitch = int(src.get_line_width());
			for (int y = 0; y < h; ++y) {
				std::copy(bits + y * pitch, bits + y * pitch + w, s.px.begin() + std::ptrdiff_t(y) * w);
			}
			const int k = ratio >= 1.5f ? Hires::nearest_scale(ratio, {2, 3, 4}) : 1;
			if (k > 1) {
				s = Hires::pixel_scale(s, k);
			}
			if (std::fabs(ratio / float(k) - 1.0f) > 0.02f) {
				s = Hires::resample(s, int(std::lround(ratio * 1000.0f)), k * 1000);
			}
			if (s.px.empty()) {
				return false;
			}
			out = std::move(s);
			return true;
		}

		// A sprite from the cache, made on first use. Null when there is none.
		const Hires::Sprite* cached(const ShapeID& id, bool hires) const {
			const Sprite_key key(
					id.get_shapefile(), id.get_shapenum(), id.get_framenum(), int(std::lround(ratio * 1000.0f)), hires);
			auto it = sprite_cache.find(key);
			if (it == sprite_cache.end()) {
				if (sprite_cache.size() >= cache_limit) {
					sprite_cache.clear();
				}
				Hires::Sprite s;
				if (!(hires ? find_sprite(id, s) : game_sprite(id, s))) {
					s = Hires::Sprite();
				}
				it = sprite_cache.emplace(key, std::move(s)).first;
			}
			return it->second.px.empty() ? nullptr : &it->second;
		}

		bool shape(const ShapeID& id, int x, int y, bool) override {
			if (const Hires::Sprite* s = cached(id, true)) {
				++last.sprites;
				put_sprite(*s, nx(x) - s->hotx, nx(y) - s->hoty, nullptr);
				return true;
			}
			const Hires::Sprite* s = cached(id, false);
			if (!s) {
				return false;
			}
			++last.fallbacks;
			int lut[256];
			for (int i = 0; i < 256; ++i) {
				lut[i] = game_colour(static_cast<unsigned char>(i));
			}
			put_sprite(*s, nx(x) - s->hotx, nx(y) - s->hoty, lut);
			return true;
		}

		bool outline(const ShapeID& id, int x, int y, unsigned char idx) override {
			const Hires::Sprite* sp = cached(id, true);
			if (!sp) {
				sp = cached(id, false);
			}
			if (!sp) {
				return false;
			}
			const Hires::Sprite& s      = *sp;
			const int            t      = std::max(1, int(std::lround(ratio)));
			const int            w      = s.w + 2 * t;
			const int            h      = s.h + 2 * t;
			const int            c      = game_colour(idx);
			auto                 opaque = [&](int px, int py) {
                return px >= 0 && py >= 0 && px < s.w && py < s.h && s.px[size_t(py) * size_t(s.w) + size_t(px)] != 255;
			};
			Hires::Sprite o;
			o.w = w;
			o.h = h;
			o.px.assign(size_t(w) * size_t(h), 255);
			for (int py = 0; py < h; ++py) {
				for (int px = 0; px < w; ++px) {
					const int sx = px - t;
					const int sy = py - t;
					if (opaque(sx, sy)) {
						continue;
					}
					bool near_opaque = false;
					for (int dy = -t; dy <= t && !near_opaque; ++dy) {
						for (int dx = -t; dx <= t; ++dx) {
							if ((dx * dx + dy * dy) <= t * t && opaque(sx + dx, sy + dy)) {
								near_opaque = true;
								break;
							}
						}
					}
					if (near_opaque) {
						o.px[size_t(py) * size_t(w) + size_t(px)] = uint8_t(c);
					}
				}
			}
			put_sprite(o, nx(x) - s.hotx - t, nx(y) - s.hoty - t, nullptr);
			return true;
		}

		void set_index_colour(unsigned char idx, uint32_t argb) override {
			index_argb[idx] = argb;
			game_lut[idx]   = -1;
		}

		void fill_index(unsigned char idx, int x, int y, int w, int h) override {
			put_rect(game_colour(idx), nx(x), nx(y), nx(x + w), nx(y + h));
		}

		void stat_bar(unsigned char idx, int value, int max, int x, int y, int w, int h) override {
			const Palette* p = Game_window::get_instance()->get_pal();
			auto           c = [](int v) {
                return uint8_t(std::min(255, v * 255 / 63));
			};
			const Hires::Rgba base{c(p->get_red(idx)), c(p->get_green(idx)), c(p->get_blue(idx)), 255};
			const auto        b = Hires::layout_bar(value, max, x, y, w, h, ratio);
			if (b.fill.w <= 0 || b.fill.h <= 0) {
				return;
			}
			const Hires::Rgba dark = Hires::mix(base, {0, 0, 0, 255}, 0.75f);
			auto              col  = [](Hires::Rgba v) {
                return uint32_t(v.a) << 24 | uint32_t(v.r) << 16 | uint32_t(v.g) << 8 | uint32_t(v.b);
			};
			// The 1 px edge: above, below and at the end of the fill.
			put_rect(colour(col(dark)), b.fill.x - b.edge, b.outer.y, b.fill.x + b.fill.w + b.edge, b.outer.y + b.outer.h);
			const int steps = Hires::bar_steps(b.fill.h, 6);
			for (int row = 0; row < b.fill.h; ++row) {
				put_rect(
						colour(col(Hires::bar_row(base, row, b.fill.h, steps))), b.fill.x, b.fill.y + row, b.fill.x + b.fill.w,
						b.fill.y + row + 1);
			}
		}

		// Where the text layer goes, for making it on first use.
		int z  = 0;
		int dx = 0;
		int dy = 0;

		void text(const char* s, int x, int y, int h) override {
			if (!s) {
				return;
			}
			if (!tbuf) {
				Game_window* gwin = Game_window::get_instance();
				if (nat.tlayer < 0) {
					nat.tlayer = gwin->create_layer("hires overlay text", nat.w, nat.h, 255, 0, z);
					if (nat.tlayer < 0) {
						return;
					}
					gwin->layer_set_ui_kind(nat.tlayer, Image_window::UiLayerMenus);
				}
				tbuf = static_cast<Image_buffer8*>(gwin->get_layer_ibuf(nat.tlayer));
				if (!tbuf) {
					return;
				}
				tbuf->clear_clip();
				tbuf->fill8(255);
				gwin->layer_set_z(nat.tlayer, z);
				gwin->layer_set_dest(nat.tlayer, dx, dy, nat.w, nat.h);
			}
			const int            px = std::max(6, int(std::lround(float(h) * ratio * 0.9f)));
			const Mui_text_font* f  = Mui_fonts::get().pick(Mui_face::sans_bold, px);
			if (!f) {
				return;
			}
			const Palette* p     = Game_window::get_instance()->get_pal();
			int            white = 0;
			int            best  = -1;
			for (int i = 0; i < 255; ++i) {
				const int v = p->get_red(i) + p->get_green(i) + p->get_blue(i);
				if (v > best) {
					best  = v;
					white = i;
				}
			}
			text_used = true;
			f->draw(tbuf, s, nx(x), nx(y), static_cast<unsigned char>(white), 0);
		}
	};

	namespace {
		void hide_native(Native& n) {
			Game_window* gwin = Game_window::get_instance();
			if (gwin && n.layer >= 0) {
				gwin->layer_set_visible(n.layer, false);
			}
			if (gwin && n.tlayer >= 0) {
				gwin->layer_set_visible(n.tlayer, false);
			}
		}

		void make_layer(Game_window* gwin, int& layer, const char* name, int w, int h, int z) {
			layer = gwin->create_layer(name, w, h, 255, 0, z);
			if (layer >= 0) {
				gwin->layer_set_ui_kind(layer, Image_window::UiLayerMenus);
			}
		}
	}    // namespace

	bool wanted(const char* window) {
		if (!option_on()) {
			return false;
		}
		// Classic stays stock whatever the key says.
		if (Mui::window_style(window) == "classic") {
			return false;
		}
		load_assets();
		return !assets.empty();
	}

	namespace {
		long now_us() {
			return long(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
								.count());
		}
	}    // namespace

	Pass::Pass(Gump* g, int part, int z, const TileRect& b, int dx, int dy, int dw, int dh) : start(now_us()) {
		Game_window* gwin = Game_window::get_instance();
		if (!gwin || dw <= 0 || dh <= 0 || b.w <= 0 || b.h <= 0 || dw > 16384 || dh > 16384) {
			return;
		}
		Native& n = natives[{g, part}];
		if (n.layer < 0 || n.w != dw || n.h != dh) {
			if (n.layer >= 0) {
				gwin->destroy_layer(n.layer);
				n.layer = -1;
			}
			if (n.tlayer >= 0) {
				gwin->destroy_layer(n.tlayer);
				n.tlayer = -1;
			}
			make_layer(gwin, n.layer, "hires overlay", dw, dh, z);
			if (n.layer < 0) {
				return;
			}
			n.w = dw;
			n.h = dh;
		}
		gwin->layer_set_z(n.layer, z);
		auto* buf = static_cast<Image_buffer8*>(gwin->get_layer_ibuf(n.layer));
		if (!buf) {
			return;
		}
		buf->clear_clip();
		buf->fill8(255);
		last.dx    = dx;
		last.dy    = dy;
		last.dw    = dw;
		last.dh    = dh;
		canvas     = new Canvas(n, buf, nullptr, float(dw) / float(b.w));
		canvas->z  = z;
		canvas->dx = dx;
		canvas->dy = dy;
		Hires_sink::set_current(canvas);
		gwin->layer_set_dest(n.layer, dx, dy, dw, dh);
	}

	Pass::~Pass() {
		if (!canvas) {
			return;
		}
		Hires_sink::set_current(nullptr);
		Game_window* gwin = Game_window::get_instance();
		Native&      n    = canvas->nat;
		canvas->buf->clear_clip();
		gwin->layer_set_index_argb(n.layer, canvas->table);
		gwin->layer_set_visible(n.layer, true);
		gwin->layer_set_dirty(n.layer);
		if (n.tlayer >= 0) {
			gwin->layer_set_visible(n.tlayer, canvas->text_used);
			if (canvas->text_used) {
				gwin->layer_set_index_argb(n.tlayer, nullptr);
				gwin->layer_set_dirty(n.tlayer);
			}
		}
		delete canvas;
		const long us = now_us() - start;
		last.total_us += us;
		last.max_us = std::max(last.max_us, us);
	}

	void hide(Gump* g, int part) {
		if (natives.empty()) {
			return;
		}
		const auto it = natives.find({g, part});
		if (it != natives.end()) {
			hide_native(it->second);
		}
	}

	int visible_layers(int part) {
		Game_window* gwin = Game_window::get_instance();
		int          n    = 0;
		if (!gwin) {
			return 0;
		}
		for (const auto& e : natives) {
			if (e.first.second == part && e.second.layer >= 0 && gwin->layer_is_visible(e.second.layer)) {
				++n;
			}
		}
		return n;
	}

	void release(Gump* g) {
		if (natives.empty()) {
			return;
		}
		Game_window* gwin = Game_window::get_instance();
		for (auto it = natives.begin(); it != natives.end();) {
			if (it->first.first == g) {
				if (gwin) {
					if (it->second.layer >= 0) {
						gwin->destroy_layer(it->second.layer);
					}
					if (it->second.tlayer >= 0) {
						gwin->destroy_layer(it->second.tlayer);
					}
				}
				it = natives.erase(it);
			} else {
				++it;
			}
		}
	}

	const Hires::Assets* shared_assets() {
		load_assets();
		return assets.empty() ? nullptr : &assets;
	}

	void reset() {
		assets       = Hires::Assets();
		assets_tried = false;
		set_scales.clear();
		sprite_cache.clear();
	}

	void refresh_config() {
		option_state = -1;
		Hires_face::refresh_config();    // Shares the config prefix: the conversation faces' option.
		Hires_body::refresh_config();    // ... and the full-body options.
		if (Custom_bar* bar = Custom_bar::get()) {
			bar->refresh();
		}
		if (Game_window* gwin = Game_window::get_instance()) {
			gwin->set_all_dirty();
		}
	}

	const Report& report() {
		return last;
	}

	void clear_report() {
		last = Report();
	}
}    // namespace Hires_overlay
