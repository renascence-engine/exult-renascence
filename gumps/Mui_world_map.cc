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
#include "Mui_world_map.h"

#include "Configuration.h"
#include "Mui_router.h"
#include "Mui_selftest.h"
#include "Mui_theme.h"
#include "Mui_world_icons.h"
#include "Pad_logic.h"
#include "actors.h"
#include "effects.h"
#include "fnames.h"
#include "game.h"
#include "gamemap.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "pngio.h"
#include "questlog.h"
#include "scale_xbr.h"
#include "shapeid.h"
#include "utils.h"
#include "vgafile.h"
#include "worldmap.h"
#include "worldmap_art.h"
#include "worldmap_hires.h"
#include "worldmap_render.h"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <sstream>
#include <tuple>

namespace {
	// Strings (registry block 0x11D0-0x11EF, data/exultmsg.txt).
	std::string msg(int id, const char* english) {
		return Mui_window::message_or(id, english);
	}

	std::string title_text() {
		return msg(0x11D2, "World map");
	}

	std::string replace1(std::string s, const std::string& v) {
		const auto at = s.find("%1");
		if (at != std::string::npos) {
			s.replace(at, 2, v);
		}
		return s;
	}

	// The legacy picture (mods without worldmap_<game>.txt, and the other games): <PATCH>/minimaps.vga frame for
	// the map, else the game's sprites/cheatmap frame 1 (cheat.cc Cheat_map), 1:1 as 8-bit.
	constexpr int pic_border = 2;

	bool read_frame(Shape_frame* frame, std::vector<uint8_t>& pix, int& w, int& h) {
		pix.clear();
		w = h = 0;
		if (!frame || frame->get_width() <= 0 || frame->get_height() <= 0) {
			return false;
		}
		w = frame->get_width();
		h = frame->get_height();
		Image_buffer8 tmp{unsigned(w), unsigned(h)};
		tmp.fill8(255);
		if (frame->is_rle()) {
			frame->paint_rle(&tmp, frame->get_xleft(), frame->get_yabove());
		} else {
			frame->paint(&tmp, frame->get_xleft(), frame->get_yabove());
		}
		pix.resize(size_t(w) * size_t(h));
		for (int y = 0; y < h; y++) {
			const unsigned char* row = tmp.get_bits() + size_t(y) * tmp.get_line_width();
			std::copy(row, row + w, pix.begin() + size_t(y) * size_t(w));
		}
		return true;
	}

	void load_cheatmap(int mapnum, std::vector<uint8_t>& pix, int& w, int& h) {
		std::unique_ptr<Vga_file> mini;
		Shape_frame*              frame = nullptr;
		if (U7exists(PATCH_MINIMAPS)) {
			mini = std::make_unique<Vga_file>(PATCH_MINIMAPS);
			if (!(frame = mini->get_shape(0, mapnum))) {
				frame = mini->get_shape(0, 0);
			}
		} else {
			const ShapeID mapid(game->get_shape("sprites/cheatmap"), 1, SF_GAME_FLX);
			frame = mapid.get_shape();
		}
		read_frame(frame, pix, w, h);
	}

	// The day palette as the art passes want it (built once).
	const Art_palette& art_palette() {
		static Art_palette pal;
		static bool        ready = false;
		if (!ready) {
			for (int i = 0; i < 256; i++) {
				pal.rgb[i] = Mui_theme::index_rgb(uint8(i));
			}
			ready = true;
		}
		return pal;
	}

	// The style the map is painted in: the menu style (Classic, Enhanced = "ultima", Modern and any mod theme).
	Art_style art_style() {
		const std::string s = Mui::window_style("worldmap");
		return s == "classic" ? Art_style::classic : s == "ultima" ? Art_style::enhanced : Art_style::modern;
	}

	// A picture ready to draw: built once per game, map and style (one upscale and grade per game), kept for
	// every later opening. 'fogged' is the picture under the fog as last composed.
	struct Map_picture {
		int                  w = 0, h = 0;
		std::vector<uint8_t> graded;                 // w x h, palette indices.
		int                  ss          = 3;        // Fog image scale over the picture.
		int                  blur        = 1;        // Fog edge softness, box radius in picture pixels.
		bool                 illustrated = false;    // The game's illustrated map (or a <PATCH> picture), not the cheat map.
		bool                 custom      = false;    // A picture from <PATCH>: shown as given.
		World_geo            legacy;                 // The cheat map's layout (border pixels), when not illustrated.
		std::vector<uint8_t> fogged;
		unsigned             fog_rev   = ~0u;
		int                  fog_index = -1;
		Art_style            fog_style = Art_style::classic;
		std::vector<uint8_t> fog_seen;       // Revealed per chunk when 'fogged' was composed.
		unsigned             fog_gen = 0;    // Counts every change of 'fogged' (the minified copy follows it).
	};

	constexpr int custom_max_side = 1608;    // A <PATCH> picture larger than this is averaged down (whole factors).

	// <PATCH>/worldmap_<game>.png as 0x00RRGGBB, or false.
	bool load_custom_png(std::vector<uint32_t>& rgb, int& w, int& h) {
#ifdef HAVE_PNG_H
		if (Game::get_game_type() != SERPENT_ISLE || !is_system_path_defined("<PATCH>") || !U7exists("<PATCH>/worldmap_si.png")) {
			return false;
		}
		int            pw = 0, ph = 0, rb = 0, xo = 0, yo = 0;
		unsigned char* px = nullptr;
		if (!Import_png32(get_system_path("<PATCH>/worldmap_si.png").c_str(), pw, ph, rb, xo, yo, px, false) || !px) {
			std::cerr << "World map: cannot read <PATCH>/worldmap_si.png" << std::endl;
			return false;
		}
		const int f = std::max(1, (std::max(pw, ph) + custom_max_side - 1) / custom_max_side);
		w           = pw / f;
		h           = ph / f;
		rgb.assign(size_t(w) * size_t(h), 0);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				int r = 0, g = 0, b = 0;
				for (int dy = 0; dy < f; dy++) {
					for (int dx = 0; dx < f; dx++) {
						const unsigned char* c = px + size_t(y * f + dy) * size_t(rb) + size_t(x * f + dx) * 4;
						r += c[0];
						g += c[1];
						b += c[2];
					}
				}
				rgb[size_t(y) * w + x] = (uint32_t(r / (f * f)) << 16) | (uint32_t(g / (f * f)) << 8) | uint32_t(b / (f * f));
			}
		}
		delete[] px;
		return w > 0 && h > 0;
#else
		ignore_unused(rgb, w, h);
		return false;
#endif
	}

	void upscale4(const std::vector<uint8_t>& raw_in, int w, int h, std::vector<uint32_t>& big) {
		big.assign(size_t(16) * size_t(w) * size_t(h), 0);
		// Transparent pixels (the picture's rounded corners) take the colour of the nearest opaque pixel in their
		// row, so the scaler does not blend the transparent index into the frame.
		std::vector<uint8_t> raw(raw_in);
		for (int y = 0; y < h; y++) {
			uint8_t* row = raw.data() + size_t(y) * w;
			for (int x = 0; x < w; x++) {
				if (row[x] == 255) {
					for (int d = 1; d < w; d++) {
						if (x - d >= 0 && raw_in[size_t(y) * w + x - d] != 255) {
							row[x] = raw_in[size_t(y) * w + x - d];
							break;
						}
						if (x + d < w && raw_in[size_t(y) * w + x + d] != 255) {
							row[x] = raw_in[size_t(y) * w + x + d];
							break;
						}
					}
				}
			}
		}
#ifdef USE_XBR_SCALER
		Xbr4_upscale_8to32(raw.data(), w, h, art_palette().rgb, big.data());
		for (size_t i = 0; i < big.size(); i++) {
			const int x = int(i % size_t(4 * w)) / 4;
			const int y = int(i / size_t(4 * w)) / 4;
			big[i] |= raw_in[size_t(y) * w + x] == 255 ? 0x01000000u : 0u;
		}
#else
		for (int y = 0; y < 4 * h; y++) {
			for (int x = 0; x < 4 * w; x++) {
				big[size_t(y) * 4 * w + x] = art_palette().rgb[raw[size_t(y / 4) * w + x / 4]]
											 | (raw_in[size_t(y / 4) * w + x / 4] == 255 ? 0x01000000u : 0u);
			}
		}
#endif
	}

	// Whether <PATCH>/worldmap_si.png is there: looked up when a game loads and when the window opens, not on
	// every paint.
	bool custom_png_found = false;

	void look_for_custom_png() {
		custom_png_found
				= Game::get_game_type() == SERPENT_ISLE && is_system_path_defined("<PATCH>") && U7exists("<PATCH>/worldmap_si.png");
	}

	bool custom_png_exists() {
		return custom_png_found;
	}

	double last_build_ms = 0;    // The last picture built (upscale and grade), for the self-test.

	double ms_since(uint64_t t0) {
		return double(SDL_GetPerformanceCounter() - t0) * 1000.0 / double(SDL_GetPerformanceFrequency());
	}

	Map_picture& map_picture(int mapnum, Art_style style) {
		static std::map<std::tuple<int, int, int>, std::unique_ptr<Map_picture>> cache;
		World_map&                                                               wm           = World_map::get();
		const bool                                                               illustrated  = wm.geo().valid() && mapnum == 0;
		const bool                                                               wants_custom = illustrated && custom_png_exists();
		const auto key = std::make_tuple(int(Game::get_game_type()), mapnum, wants_custom ? -1 : int(style));
		auto       at  = cache.find(key);
		if (at != cache.end()) {
			return *at->second;
		}
		std::vector<uint32_t> png;
		int                   pw = 0, ph = 0;
		const bool            custom = wants_custom && load_custom_png(png, pw, ph);
		const uint64_t        t0     = SDL_GetPerformanceCounter();
		auto                  m      = std::make_unique<Map_picture>();
		std::vector<uint8_t>  raw;
		int                   rw = 0, rh = 0;
		if (custom) {
			m->w = pw;
			m->h = ph;
			grade_backdrop_rgb(png.data(), pw, ph, art_palette(), Art_style::classic, m->graded);
			m->ss          = 1;
			m->blur        = std::max(1, pw / 400);
			m->illustrated = m->custom = true;
		} else if (illustrated) {
			const ShapeID mapid(game->get_shape("sprites/map"), 0, SF_SPRITES_VGA);
			if (read_frame(mapid.get_shape(), raw, rw, rh)) {
				m->illustrated = true;
				if (style == Art_style::classic) {
					// As stored; the fog is 3x as before.
					m->w      = rw;
					m->h      = rh;
					m->graded = raw;
					m->ss     = 3;
					m->blur   = 1;
				} else {
					std::vector<uint32_t> big;
					upscale4(raw, rw, rh, big);
					m->w = 4 * rw;
					m->h = 4 * rh;
					grade_backdrop_rgb(big.data(), m->w, m->h, art_palette(), style, m->graded);
					m->ss   = 1;
					m->blur = 2;
				}
			}
		}
		if (!m->illustrated) {
			// The cheat map's picture, graded as before.
			m->legacy.legacy_border = pic_border;
			load_cheatmap(mapnum, raw, m->w, m->h);
			grade_backdrop(raw.data(), m->w, m->h, art_palette(), style, m->graded);
		}
		last_build_ms = ms_since(t0);
		return *cache.emplace(key, std::move(m)).first->second;
	}

	// The picture pixels a chunk rectangle (cx0..cx1, cy0..cy1 inclusive) covers, with a pixel to spare; a rectangle
	// on the world's edge runs to the picture's edge (pixels beyond the world take the nearest chunk).
	void chunk_pixels(
			const Map_picture& m, const World_geo& geo, int cx0, int cy0, int cx1, int cy1, int& x0, int& y0, int& x1, int& y1) {
		constexpr int tpc  = World_store::tiles_per_chunk;
		constexpr int last = World_store::chunks_per_side - 1;
		const int     t0x  = cx0 * tpc;
		const int     t0y  = cy0 * tpc;
		const int     t1x  = (cx1 + 1) * tpc;
		const int     t1y  = (cy1 + 1) * tpc;
		float         fx0 = 0, fy0 = 0, fx1 = 0, fy1 = 0;
		if (geo.valid()) {
			fx0 = fy0 = 1e9f;
			fx1 = fy1 = -1e9f;
			for (const int tx : {t0x, t1x}) {
				for (const int ty : {t0y, t1y}) {
					float px = 0;
					float py = 0;
					geo.to_picture(tx, ty, m.w, m.h, px, py);
					fx0 = std::min(fx0, px);
					fy0 = std::min(fy0, py);
					fx1 = std::max(fx1, px);
					fy1 = std::max(fy1, py);
				}
			}
		} else {
			const int   b  = geo.legacy_border;
			const float sx = float(std::max(1, m.w - 2 * b)) / float(World_store::tiles_per_side);
			const float sy = float(std::max(1, m.h - 2 * b)) / float(World_store::tiles_per_side);
			fx0            = float(b) + float(t0x) * sx;
			fy0            = float(b) + float(t0y) * sy;
			fx1            = float(b) + float(t1x) * sx;
			fy1            = float(b) + float(t1y) * sy;
		}
		x0 = cx0 == 0 ? 0 : int(std::floor(fx0)) - 2;
		y0 = cy0 == 0 ? 0 : int(std::floor(fy0)) - 2;
		x1 = cx1 == last ? m.w : int(std::ceil(fx1)) + 2;
		y1 = cy1 == last ? m.h : int(std::ceil(fy1)) + 2;
	}

	// Bring the fogged picture up to date: the whole of it when the fog colour or style changed or it was never
	// composed, else only the pixels of the chunks whose state changed (with the margin blocks' reach round them).
	void update_fog(Map_picture& m, int mapnum, Art_style style, uint8_t fog) {
		World_map& wm = World_map::get();
		if (m.fog_rev == wm.revision() && m.fog_index == fog && m.fog_style == style) {
			return;
		}
		constexpr int        side = World_store::chunks_per_side;
		const World_geo&     geo  = m.illustrated ? wm.geo() : m.legacy;
		std::vector<uint8_t> seen(size_t(side) * side);
		for (int cy = 0; cy < side; cy++) {
			for (int cx = 0; cx < side; cx++) {
				seen[size_t(cy) * side + cx] = wm.store().revealed(mapnum, cx, cy) ? 1 : 0;
			}
		}
		const bool whole = m.fogged.empty() || m.fog_index != fog || m.fog_style != style || m.fog_seen.size() != seen.size();
		if (whole) {
			compose_fog_soft(m.graded.data(), m.w, m.h, geo, wm.store(), mapnum, style, art_palette(), fog, m.ss, m.blur, m.fogged);
			m.fog_gen++;
		} else {
			int cx0 = side;
			int cy0 = side;
			int cx1 = -1;
			int cy1 = -1;
			for (int cy = 0; cy < side; cy++) {
				for (int cx = 0; cx < side; cx++) {
					if (seen[size_t(cy) * side + cx] != m.fog_seen[size_t(cy) * side + cx]) {
						cx0 = std::min(cx0, cx);
						cy0 = std::min(cy0, cy);
						cx1 = std::max(cx1, cx);
						cy1 = std::max(cy1, cy);
					}
				}
			}
			if (cx1 >= 0) {
				constexpr int spill = 3;    // compose_fog_soft: a margin block clears with a neighbour this near.
				int           x0 = 0, y0 = 0, x1 = 0, y1 = 0;
				chunk_pixels(
						m, geo, std::max(0, cx0 - spill), std::max(0, cy0 - spill), std::min(side - 1, cx1 + spill),
						std::min(side - 1, cy1 + spill), x0, y0, x1, y1);
				compose_fog_soft_rect(
						m.graded.data(), m.w, m.h, geo, wm.store(), mapnum, style, art_palette(), fog, m.ss, m.blur, x0, y0,
						x1 - x0, y1 - y0, m.fogged);
				m.fog_gen++;
			}
		}
		m.fog_seen  = std::move(seen);
		m.fog_rev   = wm.revision();
		m.fog_index = fog;
		m.fog_style = style;
	}

	// The detailed map's look applies (Modern, the world map on, config/video/worldmap/detail on): coloured markers
	// with a glyph for each kind of place, and the word "Landmark".
	bool marker_style() {
		return World_hires::wanted();
	}
	// Marker colour per kind and role (theme roles, so every style draws).
	Mui_colour item_colour(const Mui_world_map_window::Item& it) {
		using Kind = Mui_world_map_window::Item::Kind;
		if (it.kind == Kind::place) {
			return Mui_colour::title_text;
		}
		if (it.kind == Kind::pin) {
			return Mui_colour::danger;
		}
		if (it.role == "giver") {
			return Mui_colour::accent;
		}
		if (it.role == "target") {
			return Mui_colour::warning;
		}
		return Mui_colour::success;    // step and region rows.
	}
}    // namespace

namespace {
	// The chunk a picture pixel belongs to; false for the painted frame, the decoration, the world's edge and the
	// margin blocks (shown by their own rule, see compose_fog_soft).
	bool pixel_chunk(const World_geo& geo, int w, int h, int x, int y, int& cx, int& cy) {
		if (geo.valid()) {
			int tx = 0;
			int ty = 0;
			geo.to_tile(float(x) + 0.5f, float(y) + 0.5f, w, h, tx, ty);
			if (!geo.in_world_pixel(x, y, w, h) || tx < 0 || ty < 0 || tx >= World_store::tiles_per_side
				|| ty >= World_store::tiles_per_side || geo.in_decor(x, y, w, h)
				|| geo.in_block(tx / World_store::tiles_per_chunk, ty / World_store::tiles_per_chunk)) {
				return false;
			}
			cx = tx / World_store::tiles_per_chunk;
			cy = ty / World_store::tiles_per_chunk;
			return true;
		}
		const int b = geo.legacy_border;
		const int t = World_store::tiles_per_side;
		cx          = std::clamp((x - b) * t / std::max(1, w - 2 * b), 0, t - 1) / World_store::tiles_per_chunk;
		cy          = std::clamp((y - b) * t / std::max(1, h - 2 * b), 0, t - 1) / World_store::tiles_per_chunk;
		return true;
	}
}    // namespace

/*
 *  The map itself: the fogged picture in the largest square that fits, and
 *  the places, markers, pins and the Avatar on it. Paints only when the
 *  window is dirty; the fogged picture is composed again only when the
 *  explored area changed (World_map::revision()).
 */
class World_map_view : public Mui_widget {
public:
	explicit World_map_view(Mui_world_map_window& w) : Mui_widget("worldmap.view"), owner(w) {
		use_picture(art_style());
	}

	void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
		ignore_unused(p);
		w = avail_w;
		h = avail_w;
	}

	void paint(Mui_painter& p) override;
	bool on_mouse_down(int x, int y, int button) override;
	bool on_mouse_move(int x, int y, bool held) override;
	bool on_mouse_up(int x, int y, int button, bool inside) override;
	bool on_hover_move(int x, int y) override;

	bool on_wheel(int x, int y, int dy) override;
	bool on_scroll(int x, int y, float dx, float dy) override;
	bool on_pinch(int x, int y, float scale) override;

	// Picture pixel of a tile (the picture's own coordinates, fractions kept).
	void to_picture(int tx, int ty, float& px, float& py) const {
		const World_geo& geo = World_map::get().geo();
		if (hires) {
			px = float(tx * Wmr::base_ppt + Wmr::base_ppt / 2 - hx);
			py = float(ty * Wmr::base_ppt + Wmr::base_ppt / 2 - hy);
		} else if (pic && pic->illustrated) {
			geo.to_picture(tx, ty, bw, bh, px, py);
		} else {
			px = float(pic_border) + float(tx) * float(bw - 2 * pic_border) / float(World_store::tiles_per_side) + 0.5f;
			py = float(pic_border) + float(ty) * float(bh - 2 * pic_border) / float(World_store::tiles_per_side) + 0.5f;
		}
	}

	// Screen position of a tile. The picture is drawn at 'scale' screen pixels per picture pixel, as now shown
	// (cox, coy is the picture pixel at the top left, so a move in progress is followed).
	bool to_screen(int tx, int ty, int& sx, int& sy) const {
		if (bw <= 0 || bh <= 0 || scale <= 0) {
			return false;
		}
		float px = 0;
		float py = 0;
		to_picture(tx, ty, px, py);
		sx = origin_x + int((px - cox) * scale);
		sy = origin_y + int((py - coy) * scale);
		return true;
	}

	void zoom_to(int zoom, int sx, int sy);
	void pan(int dx, int dy);
	void center_on(int tx, int ty, int min_zoom = 1);
	// Advance the move toward the target (the window calls it every frame); true when the picture changed.
	bool step(uint32_t now);

	bool moving() const {
		return animating || dragging;
	}

	const TileRect& get_square() const {
		return square;
	}

	bool picture_info(int& w, int& h) const {
		w = bw;
		h = bh;
		return pic && pic->illustrated;
	}

	bool has_picture() const {
		return bw > 0 && bh > 0;
	}

	bool detailed() const {
		return hires;
	}

	// Self-test: see Mui_world_map_window::fog_check.
	bool fog_check(std::string& got);
	// Self-test: a point on the map with no item near it, and the screen position of an item.
	bool free_point(int& x, int& y) const;
	bool item_screen(int index, int& sx, int& sy) const;
	// Self-test: how far the Avatar is from the middle of the view, in screen pixels (-1: not on the map).
	int avatar_offset() const;

	constexpr static uint32_t move_ms = 160;    // The camera reaches its target within this.

private:
	struct Shown {
		float z, ox, oy;
	};

	Mui_world_map_window& owner;
	Map_picture*          pic = nullptr;    // The picture for the style now shown (cached for the game).
	std::vector<uint8_t>  small;            // The minified view while the zoom moves.
	std::vector<uint8_t>  mini;             // The whole fogged picture minified to the scale shown (mini_w x mini_h).
	const Map_picture*    mini_pic = nullptr;
	unsigned              mini_gen = 0;
	int                   mini_w = 0, mini_h = 0;
	int                   bw = 0, bh = 0;
	bool                  centre_done = false;
	void                  use_picture(Art_style style);
	TileRect              square{0, 0, 0, 0};
	int                   hover_item = -1;
	float                 base       = 0;                // Screen pixels per picture pixel at zoom 1.
	float                 tscale     = 0;                // Scale at the target zoom.
	float                 scale      = 0;                // Screen pixels per picture pixel as shown.
	int                   origin_x = 0, origin_y = 0;    // Screen position of picture pixel (cox, coy).
	// The camera as shown. It equals owner.cam unless a move or a drag is in progress.
	float    cz = 1, cox = 0, coy = 0;
	bool     animating = false;
	float    from_z = 1, from_ox = 0, from_oy = 0;
	uint32_t t0       = 0;
	bool     dragging = false;
	int      drag_x = 0, drag_y = 0;
	void     fit_target(const TileRect& r);
	void     fit(const TileRect& r);
	void     animate_from(const Shown& before);
	int      item_at(int x, int y) const;
	float    swipe_x = 0, swipe_y = 0;    // Trackpad pan not yet a whole picture pixel.
	float    pinch_acc = 1;               // Pinch scale since the last zoom step.
	/*
	 *  The detailed map (World_hires): the picture is the world part of the overworld in level 0 pixels (4 to a
	 *  tile), read tile by tile from the cache, with the fog laid over it as the view is composed. Zoom steps are
	 *  1.55x each here (whole steps of 1 in the plain picture).
	 */
	constexpr static float hires_zoom_step = 1.55f;
	bool                   hires           = false;
	int                    hx = 0, hy = 0;    // Level 0 pixel of the picture's top left corner.
	Wmr::Fog_mask          hfog;
	unsigned               hfog_rev = ~0u;
	unsigned               hfog_gen = 0;
	std::vector<uint8_t>   hbuf;

	struct Hkey {
		float    x0 = -1, y0 = -1, scale = 0;
		int      w = 0, h = 0;
		unsigned gen = ~0u;

		bool operator==(const Hkey& o) const {
			return x0 == o.x0 && y0 == o.y0 && scale == o.scale && w == o.w && h == o.h && gen == o.gen;
		}
	};

	Hkey hkey;
	void paint_detail(Mui_painter& p);
	void update_hires_fog();

	float zoom_factor(float z) const {
		return hires ? std::pow(hires_zoom_step, z - 1.0f) : z;
	}

	bool hires_fog_check(std::string& got);
};

// The target: zoom 1 fits the island in the view (letterboxed, never stretched); more zoom fills the view and
// clamps the pan so the view stays on the picture.
void World_map_view::fit_target(const TileRect& r) {
	auto& cam = owner.cam;
	cam.zoom  = std::clamp(cam.zoom, 1, Mui_world_map_window::max_zoom);
	if (bw <= 0 || bh <= 0 || r.w <= 0 || r.h <= 0) {
		base = tscale = 0;
		return;
	}
	base           = std::min(float(r.w) / float(bw), float(r.h) / float(bh));
	tscale         = base * zoom_factor(float(cam.zoom));
	const float pw = float(bw) * tscale;
	const float ph = float(bh) * tscale;
	if (pw <= float(r.w)) {
		cam.ox = 0;
	} else {
		cam.ox = std::clamp(cam.ox, 0, std::max(0, bw - int(float(r.w) / tscale)));
	}
	if (ph <= float(r.h)) {
		cam.oy = 0;
	} else {
		cam.oy = std::clamp(cam.oy, 0, std::max(0, bh - int(float(r.h) / tscale)));
	}
}

// The camera as shown now: the target, or part of the way to it.
void World_map_view::fit(const TileRect& r) {
	fit_target(r);
	if (tscale <= 0) {
		scale = 0;
		return;
	}
	auto& cam = owner.cam;
	if (!animating && !dragging) {
		cz  = float(cam.zoom);
		cox = float(cam.ox);
		coy = float(cam.oy);
	}
	scale          = base * zoom_factor(cz);
	const float pw = float(bw) * scale;
	const float ph = float(bh) * scale;
	cox            = pw <= float(r.w) ? 0.0f : std::clamp(cox, 0.0f, std::max(0.0f, float(bw) - float(r.w) / scale));
	coy            = ph <= float(r.h) ? 0.0f : std::clamp(coy, 0.0f, std::max(0.0f, float(bh) - float(r.h) / scale));
	origin_x       = r.x + (pw < float(r.w) ? (r.w - int(pw)) / 2 : 0);
	origin_y       = r.y + (ph < float(r.h) ? (r.h - int(ph)) / 2 : 0);
}

// The target changed (owner.cam): move there from what was shown, over move_ms.
void World_map_view::animate_from(const Shown& before) {
	auto& cam = owner.cam;
	fit_target(rect);
	if (before.z == float(cam.zoom) && before.ox == float(cam.ox) && before.oy == float(cam.oy)) {
		animating = false;
		return;
	}
	from_z = cz = before.z;
	from_ox = cox = before.ox;
	from_oy = coy = before.oy;
	t0            = SDL_GetTicks();
	animating     = true;
	owner.set_dirty();
}

bool World_map_view::step(uint32_t now) {
	if (!animating) {
		return false;
	}
	const auto& cam = owner.cam;
	const float t   = float(now - t0) / float(move_ms);
	if (t >= 1.0f) {
		animating = false;
		cz        = float(cam.zoom);
		cox       = float(cam.ox);
		coy       = float(cam.oy);
		return true;    // One last paint at the target.
	}
	const float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);    // Ease out.
	cz            = from_z + (float(cam.zoom) - from_z) * e;
	cox           = from_ox + (float(cam.ox) - from_ox) * e;
	coy           = from_oy + (float(cam.oy) - from_oy) * e;
	return true;
}

// The cached picture for 'style'. A different size (Classic is 1x, the others 4x) resets the view.
void World_map_view::use_picture(Art_style style) {
	pic             = &map_picture(owner.map_num(), style);
	int        w    = pic->w;
	int        h    = pic->h;
	int        ox   = 0;
	int        oy   = 0;
	const bool want = style == Art_style::modern && owner.map_num() == 0 && World_hires::wanted() && World_hires::get().ready();
	if (want) {
		// The world part of the overworld, in whole chunks.
		const World_geo& geo = World_map::get().geo();
		int              t0x = 0, t0y = 0, t1x = 0, t1y = 0;
		geo.to_tile(float(geo.inner_x0), float(geo.inner_y0), geo.picture_w, geo.picture_h, t0x, t0y);
		geo.to_tile(float(geo.inner_x1), float(geo.inner_y1), geo.picture_w, geo.picture_h, t1x, t1y);
		constexpr int c = Wmr::chunk_tiles;
		t0x             = std::clamp(t0x / c * c, 0, Wmr::world_tiles);
		t0y             = std::clamp(t0y / c * c, 0, Wmr::world_tiles);
		t1x             = std::clamp((t1x + c - 1) / c * c, t0x + c, Wmr::world_tiles);
		t1y             = std::clamp((t1y + c - 1) / c * c, t0y + c, Wmr::world_tiles);
		ox              = t0x * Wmr::base_ppt;
		oy              = t0y * Wmr::base_ppt;
		w               = (t1x - t0x) * Wmr::base_ppt;
		h               = (t1y - t0y) * Wmr::base_ppt;
	}
	if (want != hires || w != bw || h != bh) {
		hires = want;
		hx    = ox;
		hy    = oy;
		bw    = w;
		bh    = h;
		if (animating || dragging) {
			animating = dragging = false;
		}
		owner.cam = Mui_world_map_window::Camera();
		owner.set_dirty();
	}
}

// The fog over the detailed map: one flag for each chunk, softened in the compose pass.
void World_map_view::update_hires_fog() {
	World_map& wm = World_map::get();
	if (hfog_rev == wm.revision() && hfog_gen != 0) {
		return;
	}
	std::vector<uint8_t> seen(size_t(Wmr::world_chunks) * size_t(Wmr::world_chunks), 0);
	for (int cy = 0; cy < Wmr::world_chunks; cy++) {
		for (int cx = 0; cx < Wmr::world_chunks; cx++) {
			seen[size_t(cy) * Wmr::world_chunks + size_t(cx)] = wm.store().revealed(owner.map_num(), cx, cy) ? 1 : 0;
		}
	}
	hfog.build(seen, 2);
	hfog_rev = wm.revision();
	hfog_gen++;
}

// The part of the detailed map on show, composed from the cache's tiles with the fog over it, and blitted 1:1.
// The composed pixels are kept while the camera, the size and the fog stay as they are.
void World_map_view::paint_detail(Mui_painter& p) {
	World_hires& hr = World_hires::get();
	update_hires_fog();
	TileRect dest(origin_x, origin_y, 0, 0);
	dest.w = std::min(rect.x + rect.w - origin_x, int((float(bw) - cox) * scale));
	dest.h = std::min(rect.y + rect.h - origin_y, int((float(bh) - coy) * scale));
	if (dest.w <= 0 || dest.h <= 0) {
		return;
	}
	Hkey key;
	key.x0    = float(hx) + cox;
	key.y0    = float(hy) + coy;
	key.scale = scale;
	key.w     = dest.w;
	key.h     = dest.h;
	key.gen   = hfog_gen;
	if (!(key == hkey) || hbuf.size() != size_t(dest.w) * size_t(dest.h)) {
		Wmr::View v;
		v.w     = dest.w;
		v.h     = dest.h;
		v.x0    = key.x0;
		v.y0    = key.y0;
		v.scale = scale;
		Wmr::compose_view(hr.tiles(), hr.cache_palette(), art_palette(), hfog, v, hbuf);
		hkey = key;
	}
	p.push_clip(rect);
	p.blit_scaled(hbuf.data(), dest.w, dest.h, dest.w, dest);
	p.pop_clip();
	square = dest;
}

// The spoiler rule for the detailed map: compose the view again over scrambled tiles. Every pixel of an unrevealed
// chunk must come out the same, so none of them carries a map pixel.
namespace {
	class Scrambled_tiles : public Wmr::Tile_source {
	public:
		explicit Scrambled_tiles(Wmr::Tile_source& real) : src(real) {}

		const uint8_t* tile(int level, int tx, int ty) override {
			const uint8_t* t = src.tile(level, tx, ty);
			if (!t) {
				return nullptr;
			}
			mix.resize(size_t(Wmr::tile_px) * Wmr::tile_px);
			for (size_t i = 0; i < mix.size(); i++) {
				mix[i] = uint8_t((i * 7 + 3 + t[i]) % Art_palette::usable);
			}
			return mix.data();
		}

	private:
		Wmr::Tile_source&    src;
		std::vector<uint8_t> mix;
	};
}    // namespace

bool World_map_view::hires_fog_check(std::string& got) {
	World_hires& hr = World_hires::get();
	update_hires_fog();
	Wmr::View v;
	// The whole world part at a scale that gives a few thousand pixels on a side.
	v.scale = std::min(1.0f, 1600.0f / float(std::max(bw, bh)));
	v.w     = int(float(bw) * v.scale);
	v.h     = int(float(bh) * v.scale);
	v.x0    = float(hx);
	v.y0    = float(hy);
	std::vector<uint8_t> a;
	std::vector<uint8_t> b;
	Wmr::compose_view(hr.tiles(), hr.cache_palette(), art_palette(), hfog, v, a);
	Scrambled_tiles scrambled(hr.tiles());
	Wmr::compose_view(scrambled, hr.cache_palette(), art_palette(), hfog, v, b);
	long fogs = 0;
	long bad  = 0;
	long soft = 0;
	for (int y = 0; y < v.h; y++) {
		for (int x = 0; x < v.w; x++) {
			const float  wx = v.x0 + (float(x) + 0.5f) / v.scale;
			const float  wy = v.y0 + (float(y) + 0.5f) / v.scale;
			const int    cx = int(wx) / (Wmr::base_ppt * Wmr::chunk_tiles);
			const int    cy = int(wy) / (Wmr::base_ppt * Wmr::chunk_tiles);
			const size_t at = size_t(y) * size_t(v.w) + size_t(x);
			if (!hfog.chunk_revealed(cx, cy)) {
				fogs++;
				bad += a[at] != b[at] ? 1 : 0;
			} else if (a[at] != b[at]) {
				soft++;
			}
		}
	}
	got = "fog pixels " + std::to_string(fogs) + ", carrying backdrop " + std::to_string(bad) + ", clear " + std::to_string(soft);
	return bad == 0;
}
void World_map_view::zoom_to(int zoom, int sx, int sy) {
	// Keep the picture pixel under (sx, sy) where it is.
	fit(rect);
	if (scale <= 0) {
		return;
	}
	auto&       cam    = owner.cam;
	const Shown before = {cz, cox, coy};
	const float fx     = cox + float(sx - origin_x) / scale;
	const float fy     = coy + float(sy - origin_y) / scale;
	cam.zoom           = std::clamp(zoom, 1, Mui_world_map_window::max_zoom);
	const float ns     = base * zoom_factor(float(cam.zoom));
	const float pw     = float(bw) * ns;
	const float ph     = float(bh) * ns;
	const int   ox0    = rect.x + (pw < float(rect.w) ? (rect.w - int(pw)) / 2 : 0);
	const int   oy0    = rect.y + (ph < float(rect.h) ? (rect.h - int(ph)) / 2 : 0);
	cam.ox             = int(fx - float(sx - ox0) / ns);
	cam.oy             = int(fy - float(sy - oy0) / ns);
	animate_from(before);
	owner.set_dirty();
}

void World_map_view::pan(int dx, int dy) {
	fit(rect);
	if (tscale <= 0) {
		return;
	}
	const Shown before = {cz, cox, coy};
	const int   step   = std::max(1, int(float(std::min(rect.w, rect.h)) / 4 / tscale));
	owner.cam.ox += dx * step;
	owner.cam.oy += dy * step;
	animate_from(before);
	owner.set_dirty();
}

void World_map_view::center_on(int tx, int ty, int min_zoom) {
	if (bw <= 0) {
		return;
	}
	fit(rect);
	if (tscale <= 0) {
		return;
	}
	const Shown before = {cz, cox, coy};
	if (owner.cam.zoom < min_zoom) {
		owner.cam.zoom = min_zoom;
		fit_target(rect);
	}
	float px = 0;
	float py = 0;
	to_picture(tx, ty, px, py);
	owner.cam.ox = int(px - float(rect.w) / 2 / tscale);
	owner.cam.oy = int(py - float(rect.h) / 2 / tscale);
	animate_from(before);
	owner.set_dirty();
}

bool World_map_view::on_wheel(int x, int y, int dy) {
	zoom_to(owner.cam.zoom + (dy > 0 ? 1 : -1), x, y);
	return true;
}

// A trackpad two-finger swipe pans the map with the fingers, in any direction. One notch is 10 screen pixels, the
// amount SDL gives for 10 points of finger travel. The camera eases toward the new target as for the keys.
bool World_map_view::on_scroll(int x, int y, float dx, float dy) {
	ignore_unused(x, y);
	fit(rect);
	if (tscale <= 0) {
		return true;
	}
	constexpr float px_per_notch = 10.0f;
	swipe_x += dx * px_per_notch / tscale;
	swipe_y -= dy * px_per_notch / tscale;
	const int mx = int(swipe_x);
	const int my = int(swipe_y);
	swipe_x -= float(mx);
	swipe_y -= float(my);
	if (mx == 0 && my == 0) {
		return true;
	}
	const Shown before = {cz, cox, coy};
	owner.cam.ox += mx;
	owner.cam.oy += my;
	animate_from(before);
	owner.set_dirty();
	return true;
}

// A trackpad pinch zooms one level about the pointer for each 1.3x of pinch (the zoom levels are whole steps;
// the camera eases between them). scale 0 means the gesture began or ended.
bool World_map_view::on_pinch(int x, int y, float scale) {
	if (scale <= 0) {
		pinch_acc = 1;
		return true;
	}
	constexpr float step = 1.3f;
	pinch_acc *= scale;
	if (pinch_acc >= step) {
		pinch_acc = 1;
		zoom_to(owner.cam.zoom + 1, x, y);
	} else if (pinch_acc <= 1.0f / step) {
		pinch_acc = 1;
		zoom_to(owner.cam.zoom - 1, x, y);
	}
	return true;
}

namespace {
	// The zoom from which a place's name is drawn: large regions at once, small ones when zoomed in.
	int name_zoom(int span) {
		return span >= 300 ? 1 : span >= 150 ? 2 : span >= 80 ? 3 : 4;
	}

	Mui_colour icon_colour(Map_icon icon) {
		switch (icon) {
		case Map_icon::quest_giver:
			return Mui_colour::accent;
		case Map_icon::quest_target:
			return Mui_colour::warning;
		case Map_icon::quest_step:
			return Mui_colour::success;
		case Map_icon::pin:
			return Mui_colour::danger;
		default:
			return Mui_colour::title_text;
		}
	}
}    // namespace

void World_map_view::paint(Mui_painter& p) {
	const uint64_t paint_t0 = SDL_GetPerformanceCounter();
	if (bw > 0) {
		use_picture(art_style());    // The detailed map may have become ready: the picture's size changes.
	}
	fit(rect);
	owner.note_paint();
	owner.names_drawn = 0;
	owner.halos_drawn = 0;
	const uint8 fog   = p.col(Mui_colour::frame_dark);
	p.fill_rect(rect, fog);
	if (has_picture()) {
		// The part of the picture on show.
		const int sw = std::min(bw - int(cox), int(float(rect.x + rect.w - origin_x) / scale) + 1);
		const int sh = std::min(bh - int(coy), int(float(rect.y + rect.h - origin_y) / scale) + 1);
		square       = TileRect(origin_x, origin_y, int(float(sw) * scale), int(float(sh) * scale));
	} else {
		square = rect;
	}
	if (has_picture()) {
		const Art_style style = art_style();
		use_picture(style);
		if (owner.centre_pending && !centre_done) {
			// Opened below ground: start on the entrance the party used.
			centre_done          = true;
			owner.centre_pending = false;
			int tx = 0, ty = 0;
			if (owner.avatar_map_tile(tx, ty)) {
				float px = 0, py = 0;
				to_picture(tx, ty, px, py);
				fit_target(rect);
				owner.cam.zoom = std::max(owner.cam.zoom, 2);
				fit_target(rect);
				owner.cam.ox = int(px - float(rect.w) / 2 / tscale);
				owner.cam.oy = int(py - float(rect.h) / 2 / tscale);
				animating    = false;
				fit(rect);
			}
		}
		if (hires) {
			paint_detail(p);
		} else {
			update_fog(*pic, owner.map_num(), style, uint8_t(fog));
			const int fog_ss = pic->ss;
			// Source from a whole fog pixel; the rest of the offset shifts the picture on screen.
			const float    fpx  = cox * float(fog_ss);
			const float    fpy  = coy * float(fog_ss);
			const int      sx0  = int(fpx);
			const int      sy0  = int(fpy);
			const float    unit = scale / float(fog_ss);    // Screen pixels per fog pixel.
			const int      shx  = int((fpx - float(sx0)) * unit);
			const int      shy  = int((fpy - float(sy0)) * unit);
			const int      srcw = std::min(bw * fog_ss - sx0, int(float(rect.x + rect.w - origin_x + shx) / unit) + 1);
			const int      srch = std::min(bh * fog_ss - sy0, int(float(rect.y + rect.h - origin_y + shy) / unit) + 1);
			const TileRect dest(origin_x - shx, origin_y - shy, int(float(srcw) * unit + 0.5f), int(float(srch) * unit + 0.5f));
			const uint8_t* from = pic->fogged.data() + size_t(sy0) * size_t(bw * fog_ss) + size_t(sx0);
			p.push_clip(rect);
			// The whole picture at the scale shown, kept while the scale and the fog stay (a pan only blits from it).
			const int  mw      = int(float(bw) * scale + 0.5f);
			const int  mh      = int(float(bh) * scale + 0.5f);
			const bool zooming = animating && cz != float(owner.cam.zoom);
			if (style != Art_style::classic && unit < 0.75f && !zooming && mw > 0 && mh > 0 && mw < 4096 && mh < 4096) {
				// Drawn smaller than it is: average, so the dither and the fine paint do not shimmer.
				if (mini_pic != pic || mini_gen != pic->fog_gen || mini_w != mw || mini_h != mh) {
					minify_8(pic->fogged.data(), bw * fog_ss, bh * fog_ss, bw * fog_ss, mw, mh, art_palette(), mini);
					mini_pic = pic;
					mini_gen = pic->fog_gen;
					mini_w   = mw;
					mini_h   = mh;
				}
				const float mx = cox * float(mw) / float(bw);
				const float my = coy * float(mh) / float(bh);
				const int   x0 = std::clamp(int(mx), 0, mw - 1);
				const int   y0 = std::clamp(int(my), 0, mh - 1);
				const int   dx = origin_x - int(mx - float(x0));
				const int   dy = origin_y - int(my - float(y0));
				const int   cw = std::min(mw - x0, rect.x + rect.w - dx);
				const int   ch = std::min(mh - y0, rect.y + rect.h - dy);
				if (cw > 0 && ch > 0) {
					p.blit_scaled(mini.data() + size_t(y0) * size_t(mw) + size_t(x0), cw, ch, mw, TileRect(dx, dy, cw, ch), 255);
				}
			} else if (style != Art_style::classic && unit < 0.75f && dest.w > 0 && dest.h > 0 && dest.w < 4096 && dest.h < 4096) {
				// While the zoom moves: the part on show only.
				minify_8(from, srcw, srch, bw * fog_ss, dest.w, dest.h, art_palette(), small);
				p.blit_scaled(small.data(), dest.w, dest.h, dest.w, dest, 255);
			} else {
				p.blit_scaled(from, srcw, srch, bw * fog_ss, dest, 255);
			}
			p.pop_clip();
		}
	}
	p.frame_rect(rect, std::max(1, p.px(1)), p.col(Mui_colour::frame));
	p.push_clip(rect);
	const int   isize   = map_icon_size(p);
	const bool  markers = marker_style();
	const int   below   = markers ? isize * 5 / 8 : isize / 2;    // Where a name starts under a marker.
	const int   focus_i = owner.panel_index();
	const auto& items   = owner.items();
	// Places first (names), then quest markers and pins on top.
	for (int pass = 0; pass < 2; pass++) {
		for (size_t i = 0; i < items.size(); i++) {
			const auto& it       = items[i];
			const bool  is_place = it.kind == Mui_world_map_window::Item::Kind::place;
			if (is_place != (pass == 0)) {
				continue;
			}
			int sx = 0;
			int sy = 0;
			if (!to_screen(it.tx, it.ty, sx, sy)) {
				continue;
			}
			const Mui_colour col = item_colour(it);
			if (owner.is_tracked(it)) {
				// The followed quest: two rings round each marker the journal's rule shows.
				const TileRect ring(sx - isize, sy - isize, 2 * isize, 2 * isize);
				p.rounded_frame(ring, isize, std::max(2, p.px(2)), p.col(Mui_colour::warning));
				p.rounded_frame(
						TileRect(ring.x + p.px(2), ring.y + p.px(2), ring.w - 2 * p.px(2), ring.h - 2 * p.px(2)), isize - p.px(2),
						1, p.col(Mui_colour::frame_dark));
				owner.halos_drawn++;
			}
			if (markers && is_place && map_marker_icon(it.icon)) {
				draw_map_marker(p, it.icon, sx, sy, isize);
			} else {
				draw_map_icon(p, it.icon, sx, sy, isize, col, Mui_colour::frame_dark, Mui_colour::text);
			}
			// A name shows from the zoom its region's size asks for; the chosen place always shows.
			if (is_place && (owner.cam.zoom >= name_zoom(it.span) || int(i) == focus_i)) {
				// The name sits under the glyph.
				const int tw = p.text_width(it.label, Mui_font_role::small);
				const int th = p.line_height(Mui_font_role::small);
				TileRect  box(sx - tw / 2 - p.px(3), sy + below + p.px(1), tw + p.px(6), th);
				p.rounded_fill(box, p.px(3), fog);
				p.text_idx(it.label, box.x + p.px(3), box.y, Mui_font_role::small, p.col(col), fog);
				owner.names_drawn++;
			}
			if (int(i) == owner.selected_index()) {
				const int top = it.icon == Map_icon::pin ? sy - isize / 2 : sy;
				p.focus_ring(TileRect(sx - isize, top - isize, 2 * isize, 2 * isize), isize);
			}
		}
	}
	// The Avatar: an arrow that points the way the Avatar faces.
	Game_window* gwin = Game_window::get_instance();
	Actor*       av   = gwin->get_main_actor();
	int          ax   = 0;
	int          ay   = 0;
	int          atx  = 0;
	int          aty  = 0;
	if (av && owner.avatar_map_tile(atx, aty) && to_screen(atx, aty, ax, ay)) {
		draw_map_avatar(p, ax, ay, isize + isize / 4, av->get_dir_facing());
	}
	if (!hires && markers && owner.map_num() == 0) {
		// The detailed map is being drawn: say how far it has got (the plain picture stays until it is ready).
		const World_hires& hr = World_hires::get();
		if (hr.state() == World_hires::State::gathering || hr.state() == World_hires::State::rendering) {
			const std::string text = replace1(msg(0x13B2, "Drawing the detailed map: %1%"), std::to_string(hr.percent()));
			const int         tw   = p.text_width(text, Mui_font_role::small);
			const int         th   = p.line_height(Mui_font_role::small);
			const TileRect box(rect.x + (rect.w - tw) / 2 - p.px(8), rect.y + rect.h - th - p.px(14), tw + p.px(16), th + p.px(6));
			p.rounded_fill(box, p.px(4), fog);
			p.rounded_frame(box, p.px(4), 1, p.col(Mui_colour::frame));
			p.text_idx(text, box.x + p.px(8), box.y + p.px(3), Mui_font_role::small, p.col(Mui_colour::text), fog);
		}
	}
	p.pop_clip();
	owner.last_paint_ms = ms_since(paint_t0);
	if (owner.first_paint_ms < 0) {
		owner.first_paint_ms = owner.last_paint_ms;
	}
}

// The spoiler rule, measured: compose the fog again over a different picture and compare. Every pixel of an
// unexplored chunk must be the same, so none of them carries a backdrop pixel. 'got' tells the counts.
bool World_map_view::fog_check(std::string& got) {
	if (hires) {
		return hires_fog_check(got);
	}
	if (!pic || pic->fogged.empty() || bw <= 0) {
		got = "no fog image";
		return false;
	}
	std::vector<uint8_t> other(pic->graded.size());
	for (size_t i = 0; i < other.size(); i++) {
		other[i] = uint8_t((i * 7 + 3) % Art_palette::usable);
	}
	World_map&           wm  = World_map::get();
	const World_geo&     geo = pic->illustrated ? wm.geo() : pic->legacy;
	std::vector<uint8_t> again;
	compose_fog_soft(
			other.data(), bw, bh, geo, wm.store(), owner.map_num(), pic->fog_style, art_palette(), uint8_t(pic->fog_index), pic->ss,
			pic->blur, again);
	const int   fog_ss = pic->ss;
	const int   W      = bw * fog_ss;
	long        fogs   = 0;
	long        bad    = 0;
	long        soft   = 0;
	const auto& mine   = pic->graded;
	for (int y = 0; y < bh * fog_ss; y++) {
		const int py = y / fog_ss;
		for (int x = 0; x < W; x++) {
			const int px = x / fog_ss;
			int       cx = 0;
			int       cy = 0;
			if (!pixel_chunk(geo, bw, bh, px, py, cx, cy)) {
				continue;    // The painted frame and the margin blocks always show.
			}
			const size_t at = size_t(y) * W + x;
			if (!wm.store().revealed(owner.map_num(), cx, cy)) {
				fogs++;
				bad += pic->fogged[at] != again[at] ? 1 : 0;
				if (pic->fog_style == Art_style::classic) {
					bad += pic->fogged[at] != uint8_t(pic->fog_index) ? 1 : 0;
				}
			} else if (pic->fogged[at] != mine[size_t(py) * bw + px]) {
				soft++;
			}
		}
	}
	got = "fog pixels " + std::to_string(fogs) + ", carrying backdrop " + std::to_string(bad) + ", soft edge "
		  + std::to_string(soft);
	return bad == 0;
}

bool Mui_world_map_window::fog_check(std::string& got) {
	return view ? view->fog_check(got) : (got = "no view", false);
}

bool World_map_view::free_point(int& x, int& y) const {
	// Try a grid of points across the view; the first with no item near it.
	for (int gy = 1; gy < 9; gy++) {
		for (int gx = 1; gx < 9; gx++) {
			const int tx = rect.x + rect.w * gx / 9;
			const int ty = rect.y + rect.h * gy / 9;
			if (item_at(tx, ty) < 0) {
				x = tx;
				y = ty;
				return true;
			}
		}
	}
	return false;
}

bool World_map_view::item_screen(int index, int& sx, int& sy) const {
	const auto& items = owner.items();
	return index >= 0 && index < int(items.size()) && to_screen(items[size_t(index)].tx, items[size_t(index)].ty, sx, sy);
}

int World_map_view::avatar_offset() const {
	int ax  = 0;
	int ay  = 0;
	int atx = 0;
	int aty = 0;
	if (!owner.avatar_map_tile(atx, aty) || !to_screen(atx, aty, ax, ay)) {
		return -1;
	}
	return std::max(std::abs(ax - (rect.x + rect.w / 2)), std::abs(ay - (rect.y + rect.h / 2)));
}

int World_map_view::item_at(int x, int y) const {
	const auto& items = owner.items();
	int         best  = -1;
	int         bestd = 0;
	const int   reach = std::max(8, std::min(rect.w, rect.h) / 40);
	for (size_t i = 0; i < items.size(); i++) {
		int sx = 0;
		int sy = 0;
		if (!to_screen(items[i].tx, items[i].ty, sx, sy)) {
			continue;
		}
		const int d = std::max(std::abs(sx - x), std::abs(sy - y));
		if (d <= reach && (best < 0 || d < bestd)) {
			best  = int(i);
			bestd = d;
		}
	}
	return best;
}

bool World_map_view::on_mouse_down(int x, int y, int button) {
	if (button != 1) {
		return false;
	}
	const int i = item_at(x, y);
	if (i >= 0) {
		owner.select(i);
		return true;
	}
	// On empty map: drag to pan.
	fit(rect);
	if (animating) {
		animating = false;
		fit(rect);
	}
	dragging = true;
	drag_x   = x;
	drag_y   = y;
	return true;
}

bool World_map_view::on_mouse_move(int x, int y, bool held) {
	if (!held || !dragging || scale <= 0) {
		return false;
	}
	auto& cam = owner.cam;
	cox -= float(x - drag_x) / scale;
	coy -= float(y - drag_y) / scale;
	drag_x = x;
	drag_y = y;
	// Clamped as fit() does, so the picture stays under the view.
	const float pw = float(bw) * scale;
	const float ph = float(bh) * scale;
	cox            = pw <= float(rect.w) ? 0.0f : std::clamp(cox, 0.0f, std::max(0.0f, float(bw) - float(rect.w) / scale));
	coy            = ph <= float(rect.h) ? 0.0f : std::clamp(coy, 0.0f, std::max(0.0f, float(bh) - float(rect.h) / scale));
	cam.ox         = int(cox);
	cam.oy         = int(coy);
	owner.set_dirty();
	return true;
}

bool World_map_view::on_mouse_up(int x, int y, int button, bool inside) {
	ignore_unused(x, y, button, inside);
	if (dragging) {
		dragging     = false;
		owner.cam.ox = int(cox + 0.5f);
		owner.cam.oy = int(coy + 0.5f);
		fit(rect);
	}
	return true;
}

bool World_map_view::on_hover_move(int x, int y) {
	const int i = x < 0 ? -1 : item_at(x, y);
	if (i == hover_item) {
		return false;
	}
	hover_item = i;
	help       = i >= 0 ? owner.items()[size_t(i)].label : std::string();
	owner.set_hover(i);
	return true;
}

namespace {
	// The body: the map on the left, filling the height, and the list beside it.
	class Map_body : public Mui_box {
	public:
		Map_body() : Mui_box(Dir::horizontal, "worldmap.body") {}

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = viewport(p);
		}

		void layout(Mui_painter& p) override {
			if (children.size() < 2) {
				return;
			}
			const int g       = gap_px(p);
			const int list_w  = std::clamp(rect.w * 24 / 100, std::min(p.px(190), rect.w / 2), p.px(320));
			const int map_w   = std::max(1, rect.w - list_w - g);
			children[0]->rect = TileRect(rect.x, rect.y, map_w, rect.h);
			children[0]->layout(p);
			children[1]->rect = TileRect(rect.x + map_w + g, rect.y, rect.w - map_w - g, rect.h);
			children[1]->layout(p);
		}

	private:
		int viewport(Mui_painter& p) const {
			const Mui_widget* top = this;
			while (top->parent) {
				top = top->parent;
			}
			int pad = 0;
			if (const auto* box = dynamic_cast<const Mui_box*>(parent)) {
				pad = p.px(box->pad) * 2;
			}
			return top->rect.h > 0 ? std::max(p.px(200), top->rect.h - pad) : p.px(480);
		}
	};

	// What the pointer is over, or else what is chosen: name, kind, quest and whether it is followed. The size
	// is fixed so the column does not jump as the text changes.
	class Map_panel : public Mui_widget {
	public:
		explicit Map_panel(Mui_world_map_window& w) : Mui_widget("worldmap.panel"), owner(w) {}

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = p.line_height(Mui_font_role::body) + 3 * p.line_height(Mui_font_role::small) + 2 * p.px(6);
		}

		void paint(Mui_painter& p) override {
			p.rounded_fill(rect, p.px(4), p.col(Mui_colour::panel_alt));
			p.rounded_frame(rect, p.px(4), 1, p.col(Mui_colour::frame));
			const auto lines = owner.panel_lines();
			int        y     = rect.y + p.px(6);
			const int  x     = rect.x + p.px(8);
			for (size_t i = 0; i < lines.size() && i < 4; i++) {
				const Mui_font_role role = i == 0 ? Mui_font_role::body : Mui_font_role::small;
				const Mui_colour    col  = i == 0 ? Mui_colour::text : i == 3 ? Mui_colour::warning : Mui_colour::text_dim;
				p.text_in(
						lines[i], TileRect(x, y, std::max(1, rect.w - p.px(16)), p.line_height(role)), role, col,
						Mui_colour::panel_alt, Mui_align::left);
				y += p.line_height(role);
			}
		}

	private:
		Mui_world_map_window& owner;
	};

	// The glyphs on the map, one entry for each kind shown, with its label. Flows over as many lines as it needs.
	class Map_legend : public Mui_widget {
	public:
		explicit Map_legend(Mui_world_map_window& w) : Mui_widget("worldmap.legend"), owner(w) {}

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = flow(p, avail_w, false);
		}

		void paint(Mui_painter& p) override {
			flow(p, rect.w, true);
		}

	private:
		Mui_world_map_window& owner;

		// Lay the entries out; paints them when 'draw' is set. Returns the height.
		int flow(Mui_painter& p, int width, bool draw) {
			const int d    = std::max(map_icon_min, p.px(12));
			const int lh   = std::max(d, p.line_height(Mui_font_role::small)) + p.px(2);
			const int gapx = p.px(10);
			int       x    = 0;
			int       y    = 0;
			for (const auto& e : owner.legend()) {
				const int ew = d + p.px(4) + p.text_width(e.second, Mui_font_role::small);
				if (x > 0 && x + ew > width) {
					x = 0;
					y += lh;
				}
				if (draw) {
					const int cx = rect.x + x + d / 2;
					const int cy = rect.y + y + lh / 2;
					if (e.first == Map_icon::avatar) {
						draw_map_avatar(p, cx, cy, d, 0);
					} else if (marker_style() && map_marker_icon(e.first)) {
						draw_map_marker(p, e.first, cx, cy, d);
					} else {
						draw_map_icon(
								p, e.first, cx, e.first == Map_icon::pin ? cy + d / 2 : cy, d, icon_colour(e.first),
								Mui_colour::frame_dark, Mui_colour::text);
					}
					p.text_in(
							e.second,
							TileRect(rect.x + x + d + p.px(4), rect.y + y, p.text_width(e.second, Mui_font_role::small) + 2, lh),
							Mui_font_role::small, Mui_colour::text_dim, Mui_colour::panel, Mui_align::left);
				}
				x += ew + gapx;
			}
			return y + lh;
		}
	};

	// The side column: count line, filters, panel, legend and the list, which takes the rest. When the column is
	// short the legend goes first, then the panel, then the filters, so the list always has room.
	class List_column : public Mui_box {
	public:
		List_column() : Mui_box(Dir::vertical, "worldmap.side") {}

		void layout(Mui_painter& p) override {
			const int   g        = gap_px(p);
			const int   min_list = p.px(110);
			Mui_widget* list     = nullptr;
			for (auto& c : children) {
				if (c->id == "worldmap.list") {
					list = c.get();
				}
				c->visible = true;
			}
			std::vector<int> hs(children.size(), 0);
			for (size_t i = 0; i < children.size(); i++) {
				int cw = 0;
				children[i]->measure(p, rect.w, cw, hs[i]);
			}
			auto used = [&] {
				int sum = 0;
				for (size_t i = 0; i < children.size(); i++) {
					if (children[i]->visible && children[i].get() != list) {
						sum += hs[i] + g;
					}
				}
				return sum;
			};
			auto drop = [&](const std::string& prefix) {
				for (auto& c : children) {
					if (c->id.rfind(prefix, 0) == 0) {
						c->visible = false;
					}
				}
			};
			if (list) {
				for (const char* prefix : {"worldmap.legend", "worldmap.panel", "worldmap.filterrow"}) {
					if (rect.h - used() >= min_list) {
						break;
					}
					drop(prefix);
				}
			}
			int y = rect.y;
			for (size_t i = 0; i < children.size(); i++) {
				if (!children[i]->visible) {
					children[i]->rect = TileRect(rect.x, y, 0, 0);
					continue;
				}
				int ch = hs[i];
				if (children[i].get() == list) {
					ch = std::max(1, rect.y + rect.h - y);
				}
				children[i]->rect = TileRect(rect.x, y, rect.w, ch);
				children[i]->layout(p);
				y += ch + g;
			}
		}
	};
}    // namespace

Mui_world_map_window::Mui_world_map_window() : Mui_window(title_text(), "worldmap") {
	Game_window* gwin = Game_window::get_instance();
	mapnum            = gwin->get_map() ? gwin->get_map()->get_num() : 0;
	look_for_custom_png();
	load_items();
	centre_pending = below_ground();
	if (World_hires::wanted()) {
		World_hires::get().start();    // Opens the cache if it is there, else starts making it.
	}
}

void Mui_world_map_window::prepare() {
	Game_window* gwin = Game_window::get_instance();
	if (!World_map::enabled() || !gwin || !gwin->get_main_actor()) {
		return;
	}
	auto theme = Mui_theme::load(Mui::window_style("worldmap"));
	if (!theme) {
		theme = Mui_theme::load("modern");
	}
	if (!theme) {
		return;
	}
	look_for_custom_png();
	const int       mapnum = gwin->get_map() ? gwin->get_map()->get_num() : 0;
	const Art_style style  = art_style();
	Map_picture&    m      = map_picture(mapnum, style);
	if (m.w > 0 && m.h > 0) {
		update_fog(m, mapnum, style, theme->colour(Mui_colour::frame_dark));
	}
}

bool Mui_world_map_window::avatar_map_tile(int& tx, int& ty) const {
	Actor* av = Game_window::get_instance()->get_main_actor();
	if (!av || av->get_map_num() != mapnum) {
		return false;
	}
	const Tile_coord t = av->get_tile();
	return World_map::get().surface_for(mapnum, t.tx, t.ty, tx, ty);
}

bool Mui_world_map_window::below_ground() const {
	Actor* av = Game_window::get_instance()->get_main_actor();
	if (!av || av->get_map_num() != mapnum) {
		return false;
	}
	const Tile_coord t = av->get_tile();
	return !World_map::get().overworld(mapnum, t.tx, t.ty);
}

Mui_world_map_window::~Mui_world_map_window() = default;

const TileRect& Mui_world_map_window::view_rect() const {
	static const TileRect none(0, 0, 0, 0);
	return view ? view->rect : none;
}

bool Mui_world_map_window::picture_info(int& w, int& h) const {
	return view ? view->picture_info(w, h) : (w = h = 0, false);
}

bool Mui_world_map_window::detail_view() const {
	return view && view->detailed();
}
bool Mui_world_map_window::has_terrain() const {
	return view && view->has_picture();
}

void Mui_world_map_window::preferred_size(float& w, float& h) const {
	// The whole display (the shell clamps it).
	w = 100000;
	h = 100000;
}

std::string Mui_world_map_window::default_help() const {
	return msg(0x11DF, "Drag: pan   Wheel, +/-: zoom   C: centre   T: track quest   P: pin   Esc: close");
}

// A place, quest row or pin below ground is drawn at the surface entrance that leads to it (data: the
// entrance lines of worldmap_<game>.txt); with none known it stays where it is.
static Map_icon icon_for_kind(Place_kind kind) {
	switch (kind) {
	case Place_kind::town:
		return Map_icon::town;
	case Place_kind::dungeon:
		return Map_icon::dungeon;
	case Place_kind::shrine:
		return Map_icon::shrine;
	case Place_kind::poi:
		return Map_icon::poi;
	case Place_kind::gate:
		return Map_icon::gate;
	case Place_kind::dock:
		return Map_icon::dock;
	case Place_kind::place:
		break;
	}
	return Map_icon::place;
}

static void at_entrance(const World_map& wm, Mui_world_map_window::Item& it) {
	if (wm.overworld(0, it.tx, it.ty)) {
		return;
	}
	int sx = 0;
	int sy = 0;
	if (wm.geo().nearest_entrance(it.tx, it.ty, sx, sy)) {
		it.tx    = sx;
		it.ty    = sy;
		it.below = true;
	}
}

void Mui_world_map_window::load_items() {
	Item       prev;
	const bool had = selected >= 0 && selected < int(all.size());
	if (had) {
		prev = all[size_t(selected)];
	}
	everything.clear();
	World_map& wm = World_map::get();
	// Places the Avatar has visited, in file order (regions are on map 0).
	if (mapnum == 0) {
		for (const Region_row& r : wm.places().regions()) {
			if (wm.store().visited(r.name)) {
				Item it;
				it.kind  = Item::Kind::place;
				it.label = r.name;
				it.name  = r.name;
				it.tx    = r.cx;
				it.ty    = r.cy;
				it.span  = std::max(r.x1 - r.x0, r.y1 - r.y0);
				at_entrance(wm, it);
				it.icon = icon_for_kind(r.kind);
				everything.push_back(it);
			}
		}
		// Points of interest found in the game's map (merged with the mod's places), once visited.
		for (const Poi& poi : wm.pois()) {
			if (wm.poi_visited(poi)) {
				Item it;
				it.kind  = Item::Kind::place;
				it.label = poi.name;
				it.name  = poi.name;
				it.tx    = poi.tx;
				it.ty    = poi.ty;
				it.span  = 2 * poi.radius;
				it.icon  = icon_for_kind(poi.kind);
				everything.push_back(it);
			}
		}
	}
	// Quest markers the journal's rule allows.
	const Quest_defs& defs = Quest_log::get_instance().get_defs();
	for (const Place_row* row : wm.markers()) {
		if (row->map != mapnum) {
			continue;
		}
		Item             it;
		const Quest_def* def = defs.find(row->quest);
		it.kind              = Item::Kind::quest;
		it.label             = def && !def->title.empty() ? def->title + ": " + row->label : row->label;
		it.name              = row->label;
		it.quest_id          = row->quest;
		it.quest_title       = def ? def->title : std::string();
		it.role              = row->role;
		it.tx                = row->x;
		it.ty                = row->y;
		at_entrance(wm, it);
		it.area = row->fix == "region";
		it.icon = it.area || (row->role != "giver" && row->role != "target") ? Map_icon::quest_step
				  : row->role == "giver"                                     ? Map_icon::quest_giver
																			 : Map_icon::quest_target;
		everything.push_back(it);
	}
	const auto& pins = wm.store().pins();
	for (size_t i = 0; i < pins.size(); i++) {
		if (pins[i].map != mapnum) {
			continue;
		}
		Item it;
		it.kind      = Item::Kind::pin;
		it.icon      = Map_icon::pin;
		it.label     = pins[i].label;
		it.name      = pins[i].label;
		it.tx        = pins[i].tx;
		it.ty        = pins[i].ty;
		it.pin_index = int(i);
		at_entrance(wm, it);
		everything.push_back(it);
	}
	// The filters hide quests and each kind of place; pins always show.
	all.clear();
	for (const Item& it : everything) {
		const bool show = it.kind == Item::Kind::pin || filters[int(filter_for(it))];
		if (show) {
			all.push_back(it);
		}
	}
	// Keep the chosen row if it is still listed.
	selected = -1;
	hovered  = -1;
	for (size_t i = 0; had && i < all.size(); i++) {
		if (all[i].kind == prev.kind && all[i].label == prev.label && all[i].tx == prev.tx && all[i].ty == prev.ty) {
			selected = int(i);
			break;
		}
	}
}

namespace {
	// Filter names, in the order of Mui_world_map_window::Filter (widget ids worldmap.filter.NAME, self-test words).
	const char* const filter_names[] = {"quests", "places", "poi", "towns", "gates", "shrines", "dungeons", "docks"};
}    // namespace

Mui_world_map_window::Filter Mui_world_map_window::filter_for(const Item& it) {
	if (it.kind == Item::Kind::quest) {
		return Filter::quests;
	}
	switch (it.icon) {
	case Map_icon::poi:
		return Filter::poi;
	case Map_icon::town:
		return Filter::towns;
	case Map_icon::gate:
		return Filter::gates;
	case Map_icon::shrine:
		return Filter::shrines;
	case Map_icon::dungeon:
		return Filter::dungeons;
	case Map_icon::dock:
		return Filter::docks;
	default:
		return Filter::places;
	}
}

void Mui_world_map_window::set_filter(Filter f, bool on) {
	if (f == Filter::count || filters[int(f)] == on) {
		return;
	}
	filters[int(f)]      = on;
	const std::string id = std::string("worldmap.filter.") + filter_names[int(f)];
	post([this, id] {
		load_items();
		rebuild(id);
	});
	set_dirty();
}

void Mui_world_map_window::set_hover(int index) {
	if (index != hovered) {
		hovered = index;
		set_dirty();
	}
}

int Mui_world_map_window::panel_index() const {
	if (hovered >= 0 && hovered < int(all.size())) {
		return hovered;
	}
	return selected >= 0 && selected < int(all.size()) ? selected : -1;
}

// Some place of the game or of the mod is of kind shrine (a mod's own region; Serpent Isle's rules have none).
bool Mui_world_map_window::has_shrines() const {
	const World_map& wm = World_map::get();
	for (const Region_row& r : wm.places().regions()) {
		if (r.kind == Place_kind::shrine) {
			return true;
		}
	}
	for (const Poi& poi : wm.pois()) {
		if (poi.kind == Place_kind::shrine) {
			return true;
		}
	}
	return false;
}
bool Mui_world_map_window::is_tracked(const Item& it) const {
	return !it.quest_id.empty() && it.quest_id == World_map::get().tracked();
}

std::string Mui_world_map_window::kind_label(Map_icon icon) const {
	if (icon == Map_icon::poi && marker_style()) {
		return msg(0x13B3, "Landmark");    // No type words on the detailed map (James, 16 Dec).
	}
	// One string, the labels in the order of Map_icon, split at '|'.
	const std::string all_labels = msg(
			0x11EB, "Town|Dungeon|Shrine|Point of interest|Quest giver|Quest target|Quest step|Pin|You|Place|Serpent Gate|Dock");
	size_t from = 0;
	for (int i = 0;; i++) {
		const size_t bar = all_labels.find('|', from);
		if (i == int(icon)) {
			return all_labels.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
		}
		if (bar == std::string::npos) {
			return std::string();
		}
		from = bar + 1;
	}
}

std::vector<std::pair<Map_icon, std::string>> Mui_world_map_window::legend() const {
	bool present[int(Map_icon::count)] = {};
	for (const Item& it : all) {
		present[int(it.icon)] = true;
	}
	present[int(Map_icon::avatar)] = true;
	std::vector<std::pair<Map_icon, std::string>> out;
	for (int i = 0; i < int(Map_icon::count); i++) {
		if (present[i]) {
			out.emplace_back(Map_icon(i), kind_label(Map_icon(i)));
		}
	}
	return out;
}

std::vector<std::string> Mui_world_map_window::panel_lines() const {
	std::vector<std::string> out;
	const int                i = panel_index();
	if (i < 0) {
		return out;
	}
	const Item& it = all[size_t(i)];
	out.push_back(it.name);
	out.push_back(kind_label(it.icon));
	if (it.below) {
		out.push_back(msg(0x11ED, "Below ground: shown at its entrance"));
	}
	if (!it.quest_id.empty()) {
		out.push_back(it.quest_title.empty() ? it.quest_id : it.quest_title);
		if (is_tracked(it)) {
			out.push_back(msg(0x11E9, "Tracked on map"));
		}
	}
	return out;
}

void Mui_world_map_window::update_track_button() {
	auto* b = dynamic_cast<Mui_button*>(find("worldmap.track"));
	if (!b) {
		return;
	}
	const bool quest = selected >= 0 && selected < int(all.size()) && !all[size_t(selected)].quest_id.empty();
	b->enabled       = quest;
	b->text          = quest && is_tracked(all[size_t(selected)]) ? msg(0x11E8, "Stop tracking") : msg(0x11E7, "Track on map");
	relayout();
}

void Mui_world_map_window::toggle_track() {
	if (selected < 0 || selected >= int(all.size()) || all[size_t(selected)].quest_id.empty()) {
		return;
	}
	World_map&        wm = World_map::get();
	const std::string id = all[size_t(selected)].quest_id;
	wm.set_tracked(wm.tracked() == id ? std::string() : id);
	update_track_button();
	set_dirty();
}

void Mui_world_map_window::centre_on_party() {
	int tx = 0;
	int ty = 0;
	if (view && avatar_map_tile(tx, ty)) {
		// From the whole island there is nothing to centre: zoom in to 2 as well.
		view->center_on(tx, ty, 2);
	}
}

bool Mui_world_map_window::on_pad_secondary() {
	centre_on_party();
	return true;
}

bool Mui_world_map_window::on_pad_tertiary() {
	if (selected < 0 || selected >= int(all.size()) || all[size_t(selected)].quest_id.empty()) {
		return false;
	}
	toggle_track();
	return true;
}

bool Mui_world_map_window::run() {
	if (view && view->step(SDL_GetTicks())) {
		set_dirty();
	}
	if (World_hires::wanted()) {
		// The detailed map: this window's loop runs the work too, and repaints as it advances.
		World_hires& hr = World_hires::get();
		hr.tick(SDL_GetTicks());
		const int key = int(hr.state()) * 1000 + hr.percent();
		if (key != detail_key) {
			detail_key = key;
			set_dirty();
		}
	}
	return Mui_window::run();
}

bool Mui_world_map_window::pad_action(Pad_logic::Win_action a) {
	using Win_action = Pad_logic::Win_action;
	if (view && !has_overlay()) {
		const TileRect& r = view->rect;
		switch (a) {
		case Win_action::scroll_up:
		case Win_action::scroll_down:
			view->pan(0, a == Win_action::scroll_up ? -1 : 1);
			return true;
		case Win_action::page_up:
		case Win_action::page_down:
			view->zoom_to(cam.zoom + (a == Win_action::page_down ? 1 : -1), r.x + r.w / 2, r.y + r.h / 2);
			return true;
		case Win_action::left:
		case Win_action::right:
			if (cam.zoom > 1) {
				view->pan(a == Win_action::left ? -1 : 1, 0);
				return true;
			}
			break;
		default:
			break;
		}
	}
	return Mui_window::pad_action(a);
}

void Mui_world_map_window::select(int index) {
	selected = index >= 0 && index < int(all.size()) ? index : -1;
	if (auto* list = dynamic_cast<Mui_list*>(find("worldmap.list"))) {
		list->set_selected(selected, false);
	}
	if (auto* unpin = find("worldmap.unpin")) {
		unpin->enabled = selected >= 0 && all[size_t(selected)].kind == Item::Kind::pin;
	}
	update_track_button();
	set_dirty();
}

void Mui_world_map_window::refresh(const std::string& focus_id) {
	load_items();
	rebuild(focus_id);
}

void Mui_world_map_window::build(Mui_box& body) {
	auto* mb                           = body.add<Map_body>();
	mb->gap                            = 12;
	view                               = static_cast<World_map_view*>(mb->add_widget(std::make_unique<World_map_view>(*this)));
	auto* col                          = mb->add<List_column>();
	col->gap                           = 6;
	int                      counts[3] = {0, 0, 0};
	std::vector<std::string> rows;
	for (const Item& it : all) {
		counts[int(it.kind)]++;
		rows.push_back(it.label);
	}
	auto* count = col->add<Mui_label>(
			msg(0x11D3, "Places") + " " + std::to_string(counts[0]) + "   " + msg(0x11D4, "Quests") + " "
					+ std::to_string(counts[1]) + "   " + msg(0x11D5, "Pins") + " " + std::to_string(counts[2]),
			Mui_font_role::small, Mui_colour::text_dim);
	count->id = "worldmap.count";
	if (below_ground()) {
		auto* below = col->add<Mui_label>(
				msg(0x11EC, "Below ground. The map shows the entrance you used."), Mui_font_role::small, Mui_colour::warning, true);
		below->id = "worldmap.below";
	}

	// Filters: what the map and the list show (this window only), two to a row: quests, then one per kind of place.
	std::vector<Filter> order = {Filter::quests,  Filter::places,   Filter::towns, Filter::gates,
								 Filter::shrines, Filter::dungeons, Filter::docks, Filter::poi};
	if (marker_style() && !has_shrines()) {
		// Serpent Isle has no shrines: no filter for them.
		order.erase(std::find(order.begin(), order.end(), Filter::shrines));
	}
	auto         label   = [this](Filter f) {
        switch (f) {
        case Filter::quests:
            return msg(0x11D4, "Quests");
        case Filter::places:
            return msg(0x11D3, "Places");
        case Filter::towns:
            return kind_label(Map_icon::town);
        case Filter::gates:
            return kind_label(Map_icon::gate);
        case Filter::shrines:
            return kind_label(Map_icon::shrine);
        case Filter::dungeons:
            return kind_label(Map_icon::dungeon);
        case Filter::docks:
            return kind_label(Map_icon::dock);
        default:
			return marker_style() ? kind_label(Map_icon::poi) : msg(0x11EA, "Points of interest");
		}
	};
	Mui_box* row = nullptr;
	for (size_t i = 0; i < order.size(); i++) {
		const Filter which = order[i];
		const char*  name  = filter_names[int(which)];
		if (i % 2 == 0) {
			row      = col->add<Mui_box>(Mui_box::Dir::horizontal, std::string("worldmap.filterrow.") + name);
			row->gap = 6;
		}
		row->add<Mui_toggle>(std::string("worldmap.filter.") + name, filters[int(which)], [this, which](bool on) {
			set_filter(which, on);
		});
		auto* text    = row->add<Mui_label>(label(which), Mui_font_role::small, Mui_colour::text);
		text->stretch = true;
	}
	if (all.empty()) {
		auto* note = col->add<Mui_label>(
				msg(0x11D8, "Unexplored land is hidden. Visit a place to see it here."), Mui_font_role::body, Mui_colour::text_dim,
				true);
		note->id = "worldmap.empty";
		return;
	}
	col->add<Map_panel>(*this);
	col->add<Map_legend>(*this);
	auto* list         = col->add<Mui_list>("worldmap.list", rows, selected);
	list->visible_rows = 12;
	list->help         = default_help();
	list->on_select    = [this](int i) {
        select(i);
        if (auto* unpin = find("worldmap.unpin")) {
            unpin->enabled = i >= 0 && all[size_t(i)].kind == Item::Kind::pin;
        }
	};
	list->paint_row = [this](Mui_painter& p, int i, const TileRect& r, bool sel) {
		const Item& it   = all[size_t(i)];
		const uint8 fill = sel ? p.col(Mui_colour::accent) : p.col(Mui_colour::panel);
		const int   d    = std::max(map_icon_min, std::min(map_icon_size(p), r.h));
		const int   x    = r.x + p.px(6);
		if (marker_style() && it.kind == Item::Kind::place && map_marker_icon(it.icon)) {
			draw_map_marker(p, it.icon, x + d / 2, r.y + r.h / 2, d);
		} else {
			draw_map_icon(
					p, it.icon, x + d / 2, it.icon == Map_icon::pin ? r.y + (r.h + d) / 2 : r.y + r.h / 2, d, item_colour(it),
					Mui_colour::frame_dark, Mui_colour::text);
		}
		TileRect tr(x + d + p.px(8), r.y, std::max(1, r.w - d - p.px(20)), r.h);
		p.text_in_idx(
				it.label, tr, Mui_font_role::body, p.col(sel ? Mui_colour::text_on_accent : Mui_colour::text), fill,
				Mui_align::left);
	};
}

void Mui_world_map_window::build_footer(Mui_box& footer) {
	auto* pin      = footer.add<Mui_button>("worldmap.pin", msg(0x11D6, "Pin"), Mui_button::Style::secondary, [this] {
        post([this] {
            ask_pin();
        });
    });
	pin->help      = msg(0x11D1, "Pin the map here");
	auto* unpin    = footer.add<Mui_button>("worldmap.unpin", msg(0x11E5, "Remove pin"), Mui_button::Style::secondary, [this] {
        post([this] {
            ask_remove();
        });
    });
	unpin->help    = msg(0x11DA, "Remove this pin?");
	unpin->enabled = selected >= 0 && all[size_t(selected)].kind == Item::Kind::pin;
	auto* centre = footer.add<Mui_button>("worldmap.centre", msg(0x11E6, "Centre on party"), Mui_button::Style::secondary, [this] {
		post([this] {
			centre_on_party();
		});
	});
	centre->help = msg(0x11E6, "Centre on party");
	const bool quest = selected >= 0 && !all[size_t(selected)].quest_id.empty();
	auto*      track = footer.add<Mui_button>(
            "worldmap.track",
            quest && is_tracked(all[size_t(selected)]) ? msg(0x11E8, "Stop tracking") : msg(0x11E7, "Track on map"),
            Mui_button::Style::secondary, [this] {
                post([this] {
                    toggle_track();
                });
            });
	track->help    = msg(0x11E7, "Track on map");
	track->enabled = quest;
	add_standard_buttons(footer, Footer_kind::action);
}

void Mui_world_map_window::ask_pin() {
	World_map& wm = World_map::get();
	Actor*     av = Game_window::get_instance()->get_main_actor();
	if (!av) {
		return;
	}
	const Tile_coord  t    = av->get_tile();
	const Region_row* here = wm.place_at(av->get_map_num(), t.tx, t.ty);
	const std::string def  = here ? here->name : replace1(msg(0x11DB, "Pin %1"), std::to_string(wm.store().pins().size() + 1));
	const int         map  = av->get_map_num();
	show_prompt(msg(0x11D9, "Pin name") + " (" + def + ")", std::string(), [this, def, map, t](bool ok, const std::string& text) {
		if (!ok) {
			return;
		}
		const std::string label = text.empty() ? def : text;
		if (!World_map::get().add_pin(map, t.tx, t.ty, label)) {
			Game_window::get_instance()->get_effects()->center_text(msg(0x11DC, "Too many pins").c_str());
			return;
		}
		post([this] {
			selected = -1;
			load_items();
			selected = int(all.size()) - 1;
			rebuild("worldmap.list");
		});
	});
}

void Mui_world_map_window::ask_remove() {
	if (selected < 0 || all[size_t(selected)].kind != Item::Kind::pin) {
		return;
	}
	const int index = all[size_t(selected)].pin_index;
	show_confirm(msg(0x11DA, "Remove this pin?"), true, [this, index](bool yes) {
		if (yes && World_map::get().remove_pin(index)) {
			post([this] {
				selected = -1;
				refresh("worldmap.list");
			});
		}
	});
}

bool Mui_world_map_window::key_down(SDL_Keycode chr, SDL_Keycode unicode) {
	Mui_widget* f      = get_focus();
	const bool  typing = f && f->wants_text();
	if (!has_overlay() && !typing && chr != SDLK_UNKNOWN && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
		switch (chr) {
		case SDLK_P:
			post([this] {
				ask_pin();
			});
			set_dirty();
			return true;
		case SDLK_C:
			post([this] {
				centre_on_party();
			});
			set_dirty();
			return true;
		case SDLK_T:
			post([this] {
				toggle_track();
			});
			set_dirty();
			return true;
		case SDLK_DELETE:
		case SDLK_BACKSPACE:
			post([this] {
				ask_remove();
			});
			set_dirty();
			return true;
		case SDLK_PLUS:
		case SDLK_EQUALS:
		case SDLK_KP_PLUS:
		case SDLK_MINUS:
		case SDLK_KP_MINUS:
		case SDLK_Z:
			if (view) {
				const int       dir = (chr == SDLK_MINUS || chr == SDLK_KP_MINUS) ? -1 : 1;
				const TileRect& r   = view->rect;
				// Z cycles 1, 2, 4, 8 and back (one key for a pad).
				const int z = chr == SDLK_Z ? (cam.zoom >= max_zoom ? 1 : cam.zoom * 2) : cam.zoom + dir;
				view->zoom_to(z, r.x + r.w / 2, r.y + r.h / 2);
			}
			return true;
		case SDLK_LEFT:
		case SDLK_RIGHT:
			if (view && cam.zoom > 1) {
				view->pan(chr == SDLK_LEFT ? -1 : 1, 0);
				return true;
			}
			break;
		case SDLK_UP:
		case SDLK_DOWN:
			if (view && cam.zoom > 1 && (SDL_GetModState() & SDL_KMOD_SHIFT)) {
				view->pan(0, chr == SDLK_UP ? -1 : 1);
				return true;
			}
			[[fallthrough]];
		case SDLK_HOME:
		case SDLK_END:
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: {
			// Choose from the list wherever the focus is.
			Mui_widget* list = find("worldmap.list");
			if (list && f != list) {
				list->on_key(chr, int(unicode));
				set_dirty();
				return true;
			}
			break;
		}
		default:
			break;
		}
	}
	return Mui_window::key_down(chr, unicode);
}

namespace {
	// "N" exact or ">N".
	bool count_ok(const std::string& want, int got) {
		if (!want.empty() && want[0] == '>') {
			return got > std::atoi(want.c_str() + 1);
		}
		return !want.empty() && got == std::atoi(want.c_str());
	}

	// Split "NAME WITH SPACES last" into the name and the last word.
	void split_last(const std::string& rest, std::string& name, std::string& last) {
		const auto sp = rest.find_last_of(' ');
		name          = sp == std::string::npos ? std::string() : rest.substr(0, sp);
		last          = sp == std::string::npos ? rest : rest.substr(sp + 1);
	}

	int      last_result = 0;
	unsigned paint_mark  = 0;
	int      cam_mark[2] = {0, 0};
}    // namespace

bool Mui_world_map_window::run_command(const std::string& cmd, const std::string& rest, Mui_window* win) {
	if (cmd.rfind("worldmap", 0) != 0 && cmd.rfind("map-", 0) != 0 && cmd.rfind("expect-map", 0) != 0 && cmd != "avatar-goto"
		&& cmd != "avatar-walk" && cmd != "expect-worldmap-file") {
		return false;
	}
	std::istringstream args(rest);
	World_map&         wm     = World_map::get();
	Game_window*       gwin   = Game_window::get_instance();
	Main_actor*        av     = gwin->get_main_actor();
	auto*              mw     = dynamic_cast<Mui_world_map_window*>(win);
	auto               report = [&](bool ok, const std::string& got) {
        Mui_selftest::report(ok, cmd + " " + rest, got);
	};
	auto done = [&](int n) {
		last_result = n;
		std::cout << "MUI-TEST info " << cmd << " returned " << n << std::endl;
	};
	auto poi_kind_ok = [](const Poi& poi, const std::string& kind) {
		return kind == "all" || kind == poi_kind_word(poi.kind);
	};
	if (cmd == "map-detail-start") {
		// map-detail-start: begin making (or open) the detailed map's cache now.
		World_hires::get().start();
	} else if (cmd == "map-detail-forget") {
		// map-detail-forget: drop the cache file and the state, so the next start makes it again.
		World_hires::get().forget_cache();
	} else if (cmd == "map-detail-wait") {
		// map-detail-wait SECONDS: carry on when the detailed map is ready or has failed, or after SECONDS.
		static uint32_t deadline = 0;
		World_hires&    hr       = World_hires::get();
		const uint32_t  now      = SDL_GetTicks();
		if (deadline == 0) {
			int secs = 60;
			args >> secs;
			deadline = now + uint32_t(std::max(1, secs)) * 1000u;
		}
		hr.tick(now);
		const bool busy = hr.state() == World_hires::State::gathering || hr.state() == World_hires::State::rendering;
		if (busy && now < deadline) {
			Mui_selftest::repeat_command(250);
		} else {
			deadline = 0;
			std::cout << "MUI-TEST info detail " << int(hr.state()) << " " << hr.percent() << "% render_ms " << hr.render_ms()
					  << " effects_skipped " << hr.effects_skipped() << std::endl;
		}
	} else if (cmd == "expect-map-detail") {
		// expect-map-detail idle|gathering|rendering|ready|failed|wanted|unwanted
		static const char* const names[] = {"idle", "gathering", "rendering", "ready", "failed"};
		World_hires&             hr      = World_hires::get();
		const std::string        got     = names[int(hr.state())];
		if (rest == "wanted" || rest == "unwanted") {
			report(World_hires::wanted() == (rest == "wanted"), World_hires::wanted() ? "wanted" : "unwanted");
		} else {
			report(rest == got, got);
		}
	} else if (cmd == "expect-map-detail-view") {
		// expect-map-detail-view yes|no: the open window draws the detailed map.
		report(mw && mw->detail_view() == (rest == "yes"), mw && mw->detail_view() ? "yes" : "no");
	} else if (cmd == "expect-map-marker-style") {
		// expect-map-marker-style yes|no: the coloured markers (and the word Landmark) are in use.
		report(marker_style() == (rest == "yes"), marker_style() ? "yes" : "no");
	} else if (cmd == "expect-map-detail-reads") {
		// expect-map-detail-reads >N|N: tiles read from the cache file so far.
		report(count_ok(rest, World_hires::get().tiles_read()), std::to_string(World_hires::get().tiles_read()));
	} else if (cmd == "expect-map-pois") {
		// expect-map-pois KIND|all N|>N [visited]: points of interest found (or only those visited).
		std::string kind;
		std::string want;
		std::string which;
		args >> kind >> want >> which;
		int n = 0;
		for (const Poi& poi : wm.pois()) {
			n += poi_kind_ok(poi, kind) && (which != "visited" || wm.poi_visited(poi)) ? 1 : 0;
		}
		report(count_ok(want, n), std::to_string(n));
	} else if (cmd == "expect-map-poi") {
		// expect-map-poi NAME yes|no: a point of interest is called NAME.
		std::string name;
		std::string want;
		split_last(rest, name, want);
		bool found = false;
		for (const Poi& poi : wm.pois()) {
			found = found || poi.name == name;
		}
		report(found == (want == "yes"), found ? "yes" : "no");
	} else if (cmd == "expect-map-poi-kind") {
		// expect-map-poi-kind NAME KIND: the POI called NAME is of KIND.
		std::string name;
		std::string kind;
		split_last(rest, name, kind);
		std::string got = "none";
		for (const Poi& poi : wm.pois()) {
			if (poi.name == name) {
				got = poi_kind_word(poi.kind);
			}
		}
		report(got == kind, got);
	} else if (cmd == "map-poi-goto") {
		// map-poi-goto KIND N: the Avatar to the Nth (from 0) POI of KIND, as a teleport does.
		std::string kind;
		int         n = 0;
		args >> kind >> n;
		const Poi* at = nullptr;
		for (const Poi& poi : wm.pois()) {
			if (poi_kind_ok(poi, kind) && n-- == 0) {
				at = &poi;
				break;
			}
		}
		if (!at || !av) {
			report(false, "no such POI");
		} else {
			av->move(at->tx, at->ty, 0, 0);
		}
	} else if (cmd == "map-poi-list") {
		// map-poi-list: one info line per POI (kind, tile, name, visited).
		for (const Poi& poi : wm.pois()) {
			std::cout << "MUI-TEST info poi " << poi_kind_word(poi.kind) << ' ' << poi.tx << ' ' << poi.ty << ' ' << poi.count
					  << ' ' << (wm.poi_visited(poi) ? "visited " : "unvisited ") << poi.name << std::endl;
		}
		std::cout << "MUI-TEST info poi scans " << wm.poi_scans() << " last " << wm.poi_scan_ms() << " ms" << std::endl;
	} else if (cmd == "map-poi-rescan") {
		wm.rescan_pois();
	} else if (cmd == "expect-map-poi-scans") {
		// expect-map-poi-scans N|>N: times the game's objects were read for POIs.
		report(count_ok(rest, wm.poi_scans()), std::to_string(wm.poi_scans()));
	} else if (cmd == "worldmap") {
		// worldmap on|off: the option, in memory and the throwaway config.
		config->set("config/video/worldmap/enabled", rest == "on" ? "yes" : "no", true);
		wm.refresh_config();
		prepare();
	} else if (cmd == "avatar-goto") {
		// avatar-goto X Y: teleport the Avatar on its map (Main_actor::move).
		int x = 0;
		int y = 0;
		args >> x >> y;
		if (av) {
			av->move(x, y, 0, av->get_map_num());
		}
	} else if (cmd == "avatar-walk") {
		// avatar-walk DX DY N: N steps of (DX, DY) tiles, as walking does (Main_actor::step).
		int dx = 0;
		int dy = 0;
		int n  = 0;
		args >> dx >> dy >> n;
		int steps = 0;
		for (int i = 0; av && i < n; i++) {
			Tile_coord t = av->get_tile();
			t.tx += dx;
			t.ty += dy;
			steps += av->step(t, av->get_framenum(), true) ? 1 : 0;
		}
		done(steps);
	} else if (cmd == "map-quest-reset") {
		// map-quest-reset: forget the quest log (the throwaway gamedat keeps it between runs).
		U7remove(QUESTLOGTXT);
		Quest_log::get_instance().load();
	} else if (cmd == "expect-map-cell") {
		int         map = 0;
		int         cx  = 0;
		int         cy  = 0;
		std::string want;
		args >> map >> cx >> cy >> want;
		const bool got = wm.store().revealed(map, cx, cy);
		report(got == (want == "revealed"), got ? "revealed" : "fogged");
	} else if (cmd == "expect-map-avatar") {
		// expect-map-avatar revealed|fogged: the chunk the Avatar stands in.
		const Tile_coord t   = av ? av->get_tile() : Tile_coord(0, 0, 0);
		const bool       got = av && wm.store().revealed(av->get_map_num(), t.tx / 16, t.ty / 16);
		report(got == (rest == "revealed"),
			   (got ? "revealed at " : "fogged at ") + std::to_string(t.tx) + "," + std::to_string(t.ty));
	} else if (cmd == "expect-map-count") {
		int         map = 0;
		std::string want;
		args >> map >> want;
		const int got = wm.store().revealed_count(map);
		report(count_ok(want, got), std::to_string(got));
	} else if (cmd == "expect-map-place") {
		std::string name;
		std::string want;
		split_last(rest, name, want);
		const bool got = wm.store().visited(name);
		report(got == (want == "visited"), got ? "visited" : "unvisited");
	} else if (cmd == "expect-map-markers") {
		std::string want;
		args >> want;
		const auto               rows = wm.markers();
		std::vector<std::string> want_ids;
		for (std::string id; args >> id;) {
			want_ids.push_back(id);
		}
		std::string got = std::to_string(rows.size());
		bool        ok  = count_ok(want, int(rows.size()));
		for (const Place_row* r : rows) {
			got += " " + r->quest;
			if (!want_ids.empty() && std::find(want_ids.begin(), want_ids.end(), r->quest) == want_ids.end()) {
				ok = false;
			}
		}
		report(ok, got);
	} else if (cmd == "expect-map-pins") {
		std::string want;
		args >> want;
		report(count_ok(want, int(wm.store().pins().size())), std::to_string(wm.store().pins().size()));
	} else if (cmd == "map-reveal-area") {
		int map = 0;
		int x0  = 0;
		int y0  = 0;
		int x1  = 0;
		int y1  = 0;
		args >> map >> x0 >> y0 >> x1 >> y1;
		done(wm.reveal_area(map, x0, y0, x1, y1));
	} else if (cmd == "map-reveal-place") {
		done(wm.reveal_place(rest));
	} else if (cmd == "map-reveal-quests") {
		done(wm.reveal_quests());
	} else if (cmd == "expect-map-last") {
		report(count_ok(rest, last_result), std::to_string(last_result));
	} else if (cmd == "map-pin-add") {
		int         tx = 0;
		int         ty = 0;
		std::string label;
		args >> tx >> ty;
		std::getline(args, label);
		const auto lb = label.find_first_not_of(' ');
		label         = lb == std::string::npos ? std::string() : label.substr(lb);
		done(wm.add_pin(av ? av->get_map_num() : 0, tx, ty, label) ? 1 : 0);
	} else if (cmd == "map-pin-remove") {
		int i = 0;
		args >> i;
		done(wm.remove_pin(i) ? 1 : 0);
	} else if (cmd == "expect-worldmap-file") {
		const bool got = U7exists(GAMEDAT_WORLDMAP);
		report(got == (rest == "present"), got ? "present" : "absent");
	} else if (cmd == "map-track") {
		// map-track ID|none: follow a quest on the map (the store only; markers still follow the journal's rule).
		wm.set_tracked(rest == "none" ? std::string() : rest);
	} else if (cmd == "expect-map-tracked") {
		const std::string got = wm.tracked().empty() ? std::string("none") : wm.tracked();
		report(got == rest, got);
	} else if (cmd == "expect-map-overworld") {
		// expect-map-overworld TX TY yes|no: the tile is on the overworld picture (worldmap_<game>.txt).
		int         tx = 0;
		int         ty = 0;
		std::string want;
		args >> tx >> ty >> want;
		const bool got = wm.overworld(0, tx, ty);
		report(got == (want == "yes"), got ? "overworld" : "below ground");
	} else if (!mw) {
		report(false, "no world map window");
	} else if (cmd == "map-select") {
		int i = 0;
		args >> i;
		mw->select(i);
	} else if (cmd == "expect-map-selected") {
		const int   i   = mw->selected_index();
		const auto& it  = mw->items();
		std::string got = i >= 0 && i < int(it.size()) ? it[size_t(i)].label : std::string("none");
		report(got == rest, got);
	} else if (cmd == "expect-map-list") {
		// expect-map-list TEXT yes|no: a list row that contains TEXT.
		std::string text;
		std::string want;
		split_last(rest, text, want);
		bool found = false;
		for (const Item& it : mw->items()) {
			found = found || it.label.find(text) != std::string::npos;
		}
		report(found == (want == "yes"), found ? "listed" : "not listed");
	} else if (cmd == "map-zoom") {
		mw->cam.zoom = std::clamp(std::atoi(rest.c_str()), 1, Mui_world_map_window::max_zoom);
		mw->set_dirty();
	} else if (cmd == "expect-map-zoom") {
		report(mw->cam.zoom == std::atoi(rest.c_str()), std::to_string(mw->cam.zoom));
	} else if (cmd == "expect-map-terrain") {
		// expect-map-terrain yes|no: a backdrop picture is loaded and, with nothing explored, still part visible.
		report(mw->has_terrain() == (rest == "yes"), mw->has_terrain() ? "terrain" : "no terrain");
	} else if (cmd == "expect-map-below") {
		// expect-map-below yes|no: the window shows the below-ground note (the Avatar is off the overworld).
		const bool got = mw->find("worldmap.below") != nullptr;
		report(got == (rest == "yes") && mw->below_ground() == got, got ? "note shown" : "no note");
	} else if (cmd == "expect-map-paint-ms") {
		// expect-map-paint-ms MAX: the map view's first paint since the window opened and its last paint each took at
		// most MAX ms; prints the picture build time too.
		const double want = std::atof(rest.c_str());
		std::cout << "MUI-TEST info map first paint " << mw->first_paint_ms << " ms, last paint " << mw->last_paint_ms
				  << " ms, picture built in " << last_build_ms << " ms" << std::endl;
		report(mw->first_paint_ms <= want && mw->last_paint_ms <= want,
			   "first paint " + std::to_string(mw->first_paint_ms) + " ms, paint " + std::to_string(mw->last_paint_ms)
					   + " ms, picture built in " + std::to_string(last_build_ms) + " ms");
	} else if (cmd == "expect-map-picture") {
		// expect-map-picture W H illustrated|cheat: the picture the view draws, in pixels.
		int         w = 0;
		int         h = 0;
		std::string kind;
		args >> w >> h >> kind;
		int        gw  = 0;
		int        gh  = 0;
		const bool ill = mw->picture_info(gw, gh);
		report(gw == w && gh == h && ill == (kind == "illustrated"),
			   std::to_string(gw) + "x" + std::to_string(gh) + (ill ? " illustrated" : " cheat"));
	} else if (cmd == "expect-map-fog") {
		// expect-map-fog clean|soft: no unexplored pixel carries a backdrop pixel (clean); and, for soft, some
		// explored pixel next to the fog is between fog and land.
		std::string got;
		bool        ok = mw->fog_check(got);
		if (rest == "soft") {
			ok = ok && got.find("soft edge 0") == std::string::npos;
		}
		report(ok, got);
	} else if (cmd == "expect-map-icon") {
		// expect-map-icon LABEL town|dungeon|shrine|poi|giver|target|step|pin|place: the glyph a list row uses.
		std::string name;
		std::string want;
		split_last(rest, name, want);
		static const char* const names[]
				= {"town", "dungeon", "shrine", "poi", "giver", "target", "step", "pin", "avatar", "place"};
		std::string got = "not listed";
		for (const Item& it : mw->items()) {
			if (it.label.find(name) != std::string::npos) {
				got = names[int(it.icon)];
				break;
			}
		}
		report(got == want, got);
	} else if (cmd == "map-drag") {
		// map-drag DX DY: press on empty map, move in steps, release (screen pixels).
		int dx = 0;
		int dy = 0;
		args >> dx >> dy;
		int x = 0;
		int y = 0;
		if (!mw->view || !mw->view->free_point(x, y)) {
			report(false, "no empty spot on the map");
		} else {
			mw->view->on_mouse_down(x, y, 1);
			for (int i = 1; i <= 4; i++) {
				mw->view->on_mouse_move(x + dx * i / 4, y + dy * i / 4, true);
			}
			mw->view->on_mouse_up(x + dx, y + dy, 1, true);
		}
	} else if (cmd == "map-select-label") {
		// map-select-label TEXT: choose the first listed row whose label has TEXT.
		const auto& it = mw->items();
		bool        ok = false;
		for (size_t i = 0; !ok && i < it.size(); i++) {
			if (it[i].label.find(rest) != std::string::npos) {
				mw->select(int(i));
				ok = true;
			}
		}
		if (!ok) {
			report(false, "not listed");
		}
	} else if (cmd == "map-cam-mark") {
		cam_mark[0] = mw->cam.ox;
		cam_mark[1] = mw->cam.oy;
	} else if (cmd == "expect-map-cam-delta") {
		// expect-map-cam-delta X Y: each of + - 0, the way the camera's target moved since map-cam-mark.
		std::string wx;
		std::string wy;
		args >> wx >> wy;
		auto sign = [](int d) {
			return d > 0 ? "+" : d < 0 ? "-" : "0";
		};
		const std::string got = std::string(sign(mw->cam.ox - cam_mark[0])) + " " + sign(mw->cam.oy - cam_mark[1]);
		report(got == wx + " " + wy, got);
	} else if (cmd == "map-wheel") {
		// map-wheel DY: one wheel step (positive zooms in) at the middle of the view.
		const TileRect& r = mw->view_rect();
		if (mw->view) {
			mw->view->on_wheel(r.x + r.w / 2, r.y + r.h / 2, std::atoi(rest.c_str()));
		}
	} else if (cmd == "map-swipe" || cmd == "map-pinch" || cmd == "map-notch") {
		// map-swipe DX DY: a trackpad two-finger swipe (fractional wheel events through the SDL queue, as SDL reports
		// it) at the middle of the view; DX, DY in notches (dy > 0 up, dx > 0 right).
		// map-pinch SCALE: a trackpad pinch (SDL pinch events, SDL 3.4+) at the middle of the view.
		// map-notch DY: a real mouse wheel notch (a whole-number wheel event through the SDL queue), DY > 0 up.
		float a = 0;
		float b = 0;
		args >> a >> b;
		const TileRect& r  = mw->view_rect();
		float           wx = 0;
		float           wy = 0;
		if (!mw->view || !Mui_selftest::layer_point_to_window(mw, r.x + r.w / 2, r.y + r.h / 2, wx, wy)) {
			report(false, "the view is not mapped to the window");
		} else if (cmd == "map-swipe") {
			Mui_selftest::swipe_window(wx, wy, a, b);
		} else if (cmd == "map-notch") {
			Mui_selftest::wheel_window(wx, wy, int(a));
		} else if (!Mui_selftest::pinch_window(wx, wy, a)) {
			// This SDL has no pinch events (before 3.4): drive the widget the way the window would.
			const TileRect& vr = mw->view_rect();
			mw->view->on_pinch(0, 0, 0);
			mw->view->on_pinch(vr.x + vr.w / 2, vr.y + vr.h / 2, a);
			mw->view->on_pinch(0, 0, 0);
		}
	} else if (cmd == "map-pan") {
		int dx = 0;
		int dy = 0;
		args >> dx >> dy;
		if (mw->view) {
			mw->view->pan(dx, dy);
		}
	} else if (cmd == "map-centre") {
		mw->centre_on_party();
	} else if (cmd == "map-pad") {
		// map-pad ACTION [unused]: a window pad action (SCROLL_UP, PAGE_DOWN, LEFT, SECONDARY...); "unused" expects
		// the window to leave it.
		std::string name;
		std::string want;
		args >> name >> want;
		const auto a = Pad_logic::win_action_from_name(name);
		report(a != Pad_logic::Win_action::none && mw->pad_action(a) == (want != "unused"), name);
	} else if (cmd == "map-paint-mark") {
		paint_mark = mw->paints();
	} else if (cmd == "expect-map-paints") {
		// expect-map-paints N|>N: window repaints since map-paint-mark.
		const int got = int(mw->paints() - paint_mark);
		report(count_ok(rest, got), std::to_string(got));
	} else if (cmd == "expect-map-settled") {
		report(mw->view && !mw->view->moving(), mw->view && mw->view->moving() ? "moving" : "settled");
	} else if (cmd == "expect-map-centred") {
		// expect-map-centred PX: the Avatar is within PX screen pixels of the middle of the view.
		const int off = mw->view ? mw->view->avatar_offset() : -1;
		report(off >= 0 && off <= std::atoi(rest.c_str()), std::to_string(off));
	} else if (cmd == "expect-map-names") {
		// expect-map-names N|>N: place names the last paint drew.
		mw->force_paint();
		report(count_ok(rest, mw->names_drawn), std::to_string(mw->names_drawn));
	} else if (cmd == "expect-map-halos") {
		// expect-map-halos N|>N: markers drawn with the tracking rings in the last paint.
		mw->force_paint();
		report(count_ok(rest, mw->halos_drawn), std::to_string(mw->halos_drawn));
	} else if (cmd == "map-hover") {
		// map-hover TEXT|none: the pointer goes over the first item whose label has TEXT (none: leaves the map).
		int         at = -1;
		int         sx = 0;
		int         sy = 0;
		const auto& it = mw->items();
		for (size_t i = 0; rest != "none" && i < it.size() && at < 0; i++) {
			if (it[i].label.find(rest) != std::string::npos) {
				at = int(i);
			}
		}
		if (rest == "none") {
			mw->view->on_hover_move(-1, -1);
		} else if (at < 0 || !mw->view->item_screen(at, sx, sy)) {
			report(false, "not listed or off the view");
		} else {
			mw->view->on_hover_move(sx, sy);
		}
	} else if (cmd == "expect-map-panel") {
		// expect-map-panel TEXT yes|no: a line of the panel contains TEXT.
		std::string text;
		std::string want;
		split_last(rest, text, want);
		std::string all_lines;
		bool        found = false;
		for (const std::string& l : mw->panel_lines()) {
			all_lines += l + " | ";
			found = found || (!text.empty() && l.find(text) != std::string::npos);
		}
		report(found == (want == "yes"), all_lines.empty() ? "empty" : all_lines);
	} else if (cmd == "expect-map-legend") {
		// expect-map-legend TEXT yes|no: the legend has an entry with TEXT.
		std::string text;
		std::string want;
		split_last(rest, text, want);
		std::string all_labels;
		bool        found = false;
		for (const auto& e : mw->legend()) {
			all_labels += e.second + " | ";
			found = found || e.second.find(text) != std::string::npos;
		}
		report(found == (want == "yes"), all_labels);
	} else if (cmd == "expect-map-filter") {
		// expect-map-filter quests|places|poi|towns|gates|shrines|dungeons|docks on|off
		std::string which;
		std::string want;
		args >> which >> want;
		int f = 0;
		while (f < int(Filter::count) && which != filter_names[f]) {
			f++;
		}
		const bool got = f < int(Filter::count) && mw->filter_on(Filter(f));
		report(f < int(Filter::count) && got == (want == "on"), got ? "on" : "off");
	} else if (cmd == "expect-map-view") {
		// expect-map-view PCT: the map view takes at least PCT% of the window's height and 55% of its width.
		int pct = 0;
		args >> pct;
		const TileRect& vr = mw->view_rect();
		const TileRect& fr = mw->get_frame_rect();
		report(fr.h > 0 && vr.h * 100 >= pct * fr.h && vr.w * 100 >= 55 * fr.w,
			   std::to_string(vr.w) + "x" + std::to_string(vr.h) + " in " + std::to_string(fr.w) + "x" + std::to_string(fr.h));
	} else if (cmd == "expect-map-fill") {
		// expect-map-fill PCT: the window covers at least PCT% of the display each way.
		int pct = 0;
		args >> pct;
		const TileRect& fr = mw->get_frame_rect();
		Image_window*   iw = gwin->get_win();
		const int       dw = iw->get_display_width();
		const int       dh = iw->get_display_height();
		const bool      ok = dw > 0 && dh > 0 && fr.w * 100 >= pct * dw && fr.h * 100 >= pct * dh;
		report(ok, std::to_string(fr.w) + "x" + std::to_string(fr.h) + " of " + std::to_string(dw) + "x" + std::to_string(dh));
	} else {
		report(false, "unknown world map command");
	}
	return true;
}
