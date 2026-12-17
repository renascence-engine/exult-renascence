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

#include "Gump_skin.h"

#include "Mui_font.h"
#include "Mui_router.h"
#include "font.h"
#include "game.h"
#include "gamewin.h"
#include "gumpinf.h"
#include "ibuf8.h"
#include "shapeid.h"
#include "vgafile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <tuple>

namespace {
	// The sizes in mui_fonts.vga (see Mui_font.cc).
	constexpr std::array<int, 7> skin_font_sizes = {13, 16, 20, 24, 30, 36, 48};

	// Theme metrics are pixels at a 720-px display, where the 200-line
	// game is 3.6 display pixels per game pixel.
	constexpr float metric_game_px = 3.6f;

	// The close control's tab when the checkmark has none, in game pixels.
	constexpr int default_tab_w = 30;
	constexpr int default_tab_h = 35;

	// Frame ring outside the panel, in game pixels (inside the layer's
	// 4-pixel margin).
	constexpr int frame_ring = 3;

	int classic_height(int fontnum) {
		auto font = Shape_manager::get_instance()->get_font(fontnum);
		return font ? font->get_text_height() : 8;
	}
}    // namespace

namespace Gump_theme {
	std::shared_ptr<const Mui_theme> current() {
		Game_window* gwin = Game_window::get_instance();
		if (!gwin || gwin->is_in_exult_menu()) {
			return nullptr;
		}
		const std::string style = Mui::window_style("inventory");
		if (style == "classic") {
			return nullptr;
		}
		// Mui_theme::load parses the theme file: only on a style change.
		static std::string                      cached_name;
		static std::shared_ptr<const Mui_theme> cached;
		if (style != cached_name) {
			cached_name = style;
			cached      = Mui_theme::load(style);
		}
		return cached;
	}

	std::shared_ptr<const Mui_theme> modern() {
		static std::shared_ptr<const Mui_theme> cached;
		static bool                             tried = false;
		if (!tried) {
			tried  = true;
			cached = Mui_theme::load("modern");
		}
		return cached;
	}

	bool wants(const Gump_info* info, bool list_view) {
		if (info && info->theme_mode == 0) {
			return false;
		}
		if (info && info->theme_mode == 1) {
			return true;
		}
		if (list_view) {
			return true;
		}
		return info && !info->has_snap_zones()
			   && (info->has_dynamic_buttons() || info->has_dynamic_texts() || info->has_dynamic_shapes()
				   || info->has_dynamic_sliders() || info->has_dynamic_lists());
	}
}    // namespace Gump_theme

/*
 *  The layer.
 */

Gump_skin::~Gump_skin() {
	// Game_window may already be gone at exit.
	Game_window* gwin = Game_window::get_instance();
	if (layer >= 0 && gwin) {
		gwin->destroy_layer(layer);
	}
	if (bg_layer >= 0 && gwin) {
		gwin->destroy_layer(bg_layer);
	}
}

bool Gump_skin::begin(const Mui_theme& th, const TileRect& b, int dx, int dy, int dw, int dh, int z) {
	Game_window* gwin = Game_window::get_instance();
	if (!gwin || dw <= 0 || dh <= 0 || b.w <= 0 || b.h <= 0) {
		return false;
	}
	if (layer < 0 || w != dw || h != dh) {
		if (layer >= 0) {
			gwin->destroy_layer(layer);
		}
		// The panel layer has the same size: make it again below.
		if (bg_layer >= 0) {
			gwin->destroy_layer(bg_layer);
			bg_layer = -1;
			bg_buf   = nullptr;
		}
		layer    = gwin->create_layer("gump skin", dw, dh, 255, 0, z);
		has_base = false;
		if (layer < 0) {
			w = h = 0;
			return false;
		}
		gwin->layer_set_ui_kind(layer, Image_window::UiLayerMenus);
		w = dw;
		h = dh;
	}
	gwin->layer_set_z(layer, z);
	gwin->layer_set_dest(layer, dx, dy, dw, dh);
	buf = gwin->get_layer_ibuf(layer);
	if (!buf) {
		return false;
	}
	buf->clear_clip();
	buf->fill8(255);
	// Below 100% the panel and wells go to their own layer under this one,
	// and the opacity fades that layer only (as Mui_window's "mui bg").
	const int opa = Mui::menu_opacity(th.opacity);
	if (opa != opacity || (opa < 100) != (bg_layer >= 0)) {
		if (bg_layer >= 0) {
			gwin->destroy_layer(bg_layer);
			bg_layer = -1;
		}
		bg_buf   = nullptr;
		has_base = false;
		opacity  = opa;
		if (opa < 100) {
			bg_layer = gwin->create_layer("gump skin bg", dw, dh, 255, 0, z - 1);
			if (bg_layer >= 0) {
				gwin->layer_set_ui_kind(bg_layer, Image_window::UiLayerMenus);
			}
		}
	}
	bg_paint.reset();
	if (bg_layer >= 0) {
		gwin->layer_set_z(bg_layer, z - 1);
		gwin->layer_set_dest(bg_layer, dx, dy, dw, dh);
		gwin->layer_set_alpha(bg_layer, static_cast<unsigned char>(opacity * 255 / 100));
		bg_buf = gwin->get_layer_ibuf(bg_layer);
		if (bg_buf) {
			bg_buf->clear_clip();
			bg_buf->fill8(255);
		}
	}
	bounds     = b;
	ox         = b.x;
	oy         = b.y;
	sx         = static_cast<float>(dw) / static_cast<float>(b.w);
	sy         = static_cast<float>(dh) / static_cast<float>(b.h);
	theme_ptr  = &th;
	panel_game = b;
	paint      = std::make_unique<Mui_painter>(buf, th, sy / metric_game_px);
	if (bg_buf) {
		bg_paint = std::make_unique<Mui_painter>(bg_buf, th, sy / metric_game_px);
	}
	return true;
}

/*
 *  Paint the art over the skin, scaled like Mui_painter::blit_scaled:
 *  rows of the art with nothing in them are skipped.
 */

void Gump_skin::compose(Image_buffer8* art) {
	if (!art || !buf || w <= 0 || h <= 0) {
		return;
	}
	const int            aw     = static_cast<int>(art->get_width());
	const int            ah     = static_cast<int>(art->get_height());
	const int            apitch = static_cast<int>(art->get_line_width());
	const int            dpitch = static_cast<int>(buf->get_line_width());
	const unsigned char* src    = art->get_bits();
	unsigned char*       dst    = buf->get_bits();
	if (aw <= 0 || ah <= 0 || !src || !dst) {
		return;
	}
	std::vector<char> used(static_cast<size_t>(ah), 0);
	for (int y = 0; y < ah; y++) {
		const unsigned char* row     = src + y * apitch;
		used[static_cast<size_t>(y)] = std::any_of(row, row + aw, [](unsigned char pix) {
			return pix != 255;
		});
	}
	std::vector<int> xmap(static_cast<size_t>(w));
	for (int x = 0; x < w; x++) {
		xmap[static_cast<size_t>(x)] = x * aw / w;
	}
	for (int y = 0; y < h; y++) {
		const int srcy = y * ah / h;
		if (!used[static_cast<size_t>(srcy)]) {
			continue;
		}
		const unsigned char* row  = src + srcy * apitch;
		unsigned char*       drow = dst + y * dpitch;
		for (int x = 0; x < w; x++) {
			const unsigned char pix = row[xmap[static_cast<size_t>(x)]];
			if (pix != 255) {
				drow[x] = pix;
			}
		}
	}
}

void Gump_skin::end() {
	Game_window* gwin = Game_window::get_instance();
	if (layer >= 0 && gwin) {
		if (buf) {
			buf->clear_clip();
		}
		gwin->layer_set_visible(layer, true);
		gwin->layer_set_dirty(layer);
		if (bg_layer >= 0) {
			if (bg_buf) {
				bg_buf->clear_clip();
			}
			gwin->layer_set_visible(bg_layer, true);
			gwin->layer_set_dirty(bg_layer);
		}
	}
}

void Gump_skin::hide() {
	Game_window* gwin = Game_window::get_instance();
	if (layer >= 0 && gwin) {
		gwin->layer_set_visible(layer, false);
	}
	if (bg_layer >= 0 && gwin) {
		gwin->layer_set_visible(bg_layer, false);
	}
}

/*
 *  Geometry.
 */

int Gump_skin::gx(int x) const {
	return static_cast<int>(std::lround(static_cast<float>(x - ox) * sx));
}

int Gump_skin::gy(int y) const {
	return static_cast<int>(std::lround(static_cast<float>(y - oy) * sy));
}

TileRect Gump_skin::to_skin(const TileRect& game) const {
	const int x0 = gx(game.x);
	const int y0 = gy(game.y);
	return TileRect(x0, y0, gx(game.x + game.w) - x0, gy(game.y + game.h) - y0);
}

TileRect Gump_skin::to_game(const TileRect& r) const {
	const float fx = sx > 0 ? sx : 1.0f;
	const float fy = sy > 0 ? sy : 1.0f;
	const int   x0 = ox + static_cast<int>(std::floor(static_cast<float>(r.x) / fx));
	const int   y0 = oy + static_cast<int>(std::floor(static_cast<float>(r.y) / fy));
	const int   x1 = ox + static_cast<int>(std::ceil(static_cast<float>(r.x + r.w) / fx));
	const int   y1 = oy + static_cast<int>(std::ceil(static_cast<float>(r.y + r.h) / fy));
	return TileRect(x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0));
}

bool Gump_skin::layers_match() const {
	Game_window* gwin = Game_window::get_instance();
	if (bg_layer < 0 || !gwin) {
		return true;
	}
	Image_buffer8* fb = gwin->get_layer_ibuf(layer);
	Image_buffer8* bb = gwin->get_layer_ibuf(bg_layer);
	return fb && bb && fb->get_width() == bb->get_width() && fb->get_height() == bb->get_height()
		   && static_cast<int>(bb->get_width()) == w && static_cast<int>(bb->get_height()) == h;
}

int Gump_skin::pixel(bool background, int x, int y) const {
	Image_buffer8* b = background ? bg_buf : buf;
	if (!b || x < 0 || y < 0 || x >= w || y >= h) {
		return -1;
	}
	return b->get_pixel8(x, y);
}

TileRect Gump_skin::tab_rect(const TileRect& check_rect, const TileRect& check_tab) const {
	if (check_tab.w > 0 && check_tab.h > 0) {
		return check_tab;
	}
	if (check_rect.w <= 0 || check_rect.h <= 0) {
		return TileRect(0, 0, 0, 0);
	}
	const TileRect tab(
			check_rect.x + check_rect.w / 2 - default_tab_w / 2, check_rect.y + check_rect.h / 2 - default_tab_h / 2, default_tab_w,
			default_tab_h);
	return tab.intersect(bounds);
}

/*
 *  The panel cache.
 */

bool Gump_skin::base_valid(const TileRect& panel_rect, const TileRect& tab_rect, const TileRect& well_rect) {
	panel_game        = panel_rect;
	pending_key.theme = theme_ptr;
	pending_key.name  = theme_ptr ? theme_ptr->name : std::string();
	pending_key.w     = w;
	pending_key.h     = h;
	pending_key.panel = to_skin(panel_rect);
	pending_key.tab   = to_skin(tab_rect);
	pending_key.well  = to_skin(well_rect);
	if (!buf || !has_base || !(base_key == pending_key) || base.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) {
		return false;
	}
	Image_buffer8* dst   = bg_buf ? bg_buf : buf;
	const int      pitch = static_cast<int>(dst->get_line_width());
	for (int y = 0; y < h; y++) {
		std::memcpy(
				dst->get_bits() + y * pitch, base.data() + static_cast<size_t>(y) * static_cast<size_t>(w), static_cast<size_t>(w));
	}
	return true;
}

void Gump_skin::store_base() {
	if (!buf) {
		return;
	}
	base.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
	Image_buffer8* src   = bg_buf ? bg_buf : buf;
	const int      pitch = static_cast<int>(src->get_line_width());
	for (int y = 0; y < h; y++) {
		std::memcpy(
				base.data() + static_cast<size_t>(y) * static_cast<size_t>(w), src->get_bits() + y * pitch, static_cast<size_t>(w));
	}
	base_key = pending_key;
	has_base = true;
}

/*
 *  Painting helpers.
 */

void Gump_skin::panel(const TileRect& r, const TileRect& tab) {
	panel_game = r;
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	Mui_painter&   p     = bg_paint ? *bg_paint : *paint;
	const auto&    th    = *theme_ptr;
	const TileRect page  = to_skin(r);
	TileRect       outer = page;
	outer.enlarge(static_cast<int>(std::lround(frame_ring * std::min(sx, sy))));
	const int bev = std::max(1, p.px(2));
	if (th.frame_stone) {
		const uint8 base_c = th.colour(Mui_colour::frame);
		const uint8 light  = th.colour(Mui_colour::frame_light);
		const uint8 dark   = th.colour(Mui_colour::frame_dark);
		const uint8 mortar = th.colour(Mui_colour::window);
		// The tab hangs out from under the frame.
		if (tab.w > 0 && tab.h > 0) {
			const TileRect t = to_skin(tab);
			p.texture_stone(t, base_c, light, dark, mortar);
			p.bevel(t, bev, light, dark);
		}
		p.texture_stone(outer, base_c, light, dark, mortar);
		p.bevel(outer, bev, light, dark);
		// Gold rule round the page, as Mui_window::paint_frame.
		TileRect rule = page;
		rule.enlarge(bev);
		p.frame_rect(rule, std::max(1, p.px(1.5f)), th.colour(Mui_colour::accent));
		p.texture_parchment(page, th.colour(Mui_colour::panel), th.colour(Mui_colour::panel), th.colour(Mui_colour::panel_alt));
		p.bevel(page, bev, dark, light);
	} else {
		const int rad = p.px(th.metrics.radius * 2);
		p.rounded_fill(outer, rad, th.colour(Mui_colour::window));
		p.rounded_frame(outer, rad, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
		p.rounded_fill(page, p.px(th.metrics.radius), th.colour(Mui_colour::panel));
	}
}

void Gump_skin::well(const TileRect& r) {
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	Mui_painter&   p  = bg_paint ? *bg_paint : *paint;
	const auto&    th = *theme_ptr;
	const TileRect t  = to_skin(r);
	if (th.frame_stone) {
		p.fill_rect(t, th.colour(Mui_colour::panel_alt));
		p.bevel(t, std::max(1, p.px(2)), th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
	} else {
		p.rounded_fill(t, p.px(th.metrics.radius), th.colour(Mui_colour::panel_alt));
		p.rounded_frame(t, p.px(th.metrics.radius), std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
	}
}

void Gump_skin::fill(const TileRect& r, Mui_colour c) {
	paint->fill_rect(to_skin(r), theme_ptr->colour(c));
}

/*
 *  The theme face for a classic font's role (taller than font 2 =
 *  heading, shorter = small, else body), in the largest size that is no
 *  taller than the classic font on the display.
 */

Mui_font_role Gump_skin::role_for(int classic_font) {
	const int ch     = classic_height(classic_font);
	const int body_h = classic_height(2);
	if (ch > body_h) {
		return Mui_font_role::heading;
	}
	return ch < body_h ? Mui_font_role::small : Mui_font_role::body;
}

const Mui_text_font* Gump_skin::font_for(int classic_font, Mui_font_role role) const {
	const int            ch    = classic_height(classic_font);
	const Mui_face       face  = theme_ptr->font(role).face;
	const int            limit = static_cast<int>(static_cast<float>(ch) * sy);
	const Mui_text_font* best  = nullptr;
	const Mui_text_font* small = nullptr;
	for (const int size : skin_font_sizes) {
		const Mui_text_font* f = Mui_fonts::get().pick(face, size);
		if (!f) {
			continue;
		}
		if (!small) {
			small = f;
		}
		if (f->height() <= limit) {
			best = f;
		}
	}
	return best ? best : small;
}

int Gump_skin::text(
		const std::string& s, int ax, int ay, int halign, int valign, int classic_font, Mui_colour fg, Mui_colour bg,
		const TileRect* lim) {
	return text(s, ax, ay, halign, valign, classic_font, role_for(classic_font), fg, bg, lim);
}

int Gump_skin::text(
		const std::string& s, int ax, int ay, int halign, int valign, int classic_font, Mui_font_role role, Mui_colour fg,
		Mui_colour bg, const TileRect* lim) {
	const Mui_text_font* f  = nullptr;
	int                  px = 0;
	if (!s.empty() && role_fonts) {
		Game_window* gw = Game_window::get_instance();
		const float  us
				= Mui_theme::ui_scale(gw->get_win()->get_display_width(), gw->get_win()->get_display_height(), Mui::menu_scale());
		px = std::max(1, static_cast<int>(std::lround(static_cast<float>(theme_ptr->font(role).px) * us * Mui_theme::text_mul())));
		f  = Mui_fonts::get().pick(theme_ptr->font(role).face, px);
	} else if (!s.empty()) {
		f  = font_for(classic_font, role);
		px = f ? f->height() : 0;    // A classic-matched size (not a role size).
	}
	if (!f) {
		return 0;
	}
	Mui_painter::note_font(role, px);
	const TileRect& r = lim ? *lim : panel_game;
	int             avail;
	if (halign == 1) {
		avail = ax - r.x;
	} else if (halign == 2) {
		avail = 2 * std::min(ax - r.x, r.x + r.w - ax);
	} else {
		avail = r.x + r.w - ax;
	}
	const int         max_w = std::max(0, static_cast<int>(static_cast<float>(avail) * sx));
	const std::string t     = f->width(s) <= max_w ? s : f->elide(s, max_w);
	const int         tw    = f->width(t);
	int               x     = gx(ax);
	int               y     = gy(ay);
	if (halign == 1) {
		x -= tw;
	} else if (halign == 2) {
		x -= tw / 2;
	}
	if (valign == 1) {
		y -= f->height();
	} else if (valign == 2) {
		y -= f->height() / 2;
	}
	f->draw(buf, t, x, y, theme_ptr->colour(fg), theme_ptr->colour(bg));
	return static_cast<int>(std::ceil(static_cast<float>(tw) / sx));
}

void Gump_skin::plate(const TileRect& r, bool pushed) {
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	Mui_painter&   p  = *paint;
	const auto&    th = *theme_ptr;
	const TileRect t  = to_skin(r);
	if (th.frame_stone) {
		const uint8 light = th.colour(Mui_colour::frame_light);
		const uint8 dark  = th.colour(Mui_colour::frame_dark);
		p.fill_rect(t, th.colour(pushed ? Mui_colour::accent_hover : Mui_colour::frame));
		p.bevel(t, std::max(1, p.px(2)), pushed ? dark : light, pushed ? light : dark);
	} else {
		const int rad = p.px(th.metrics.radius);
		p.rounded_fill(t, rad, th.colour(pushed ? Mui_colour::accent_hover : Mui_colour::panel_alt));
		p.rounded_frame(t, rad, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
	}
}

void Gump_skin::arrow(const TileRect& r, Mui_icon which, bool pushed) {
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	plate(r, pushed);
	const auto& th  = *theme_ptr;
	Mui_colour  ink = Mui_colour::text;
	if (th.frame_stone) {
		ink = pushed ? Mui_colour::text_on_accent : Mui_colour::title_text;
	}
	paint->icon(which, to_skin(r), th.colour(ink));
}

void Gump_skin::groove(const TileRect& r, bool vertical) {
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	Mui_painter& p  = *paint;
	const auto&  th = *theme_ptr;
	TileRect     t  = to_skin(r);
	// A thin groove along the middle of the track.
	if (vertical) {
		const int thick = std::min(t.w, std::max(p.px(6), t.w / 3));
		t               = TileRect(t.x + (t.w - thick) / 2, t.y, thick, t.h);
	} else {
		const int thick = std::min(t.h, std::max(p.px(6), t.h / 3));
		t               = TileRect(t.x, t.y + (t.h - thick) / 2, t.w, thick);
	}
	if (th.frame_stone) {
		p.fill_rect(t, th.colour(Mui_colour::panel_alt));
		p.bevel(t, std::max(1, p.px(1)), th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
	} else {
		const int rad = std::min(t.w, t.h) / 2;
		p.rounded_fill(t, rad, th.colour(Mui_colour::panel_alt));
		p.rounded_frame(t, rad, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame_dark));
	}
}

void Gump_skin::knob(const TileRect& r) {
	if (r.w <= 0 || r.h <= 0) {
		return;
	}
	Mui_painter&   p  = *paint;
	const auto&    th = *theme_ptr;
	const TileRect t  = to_skin(r);
	if (th.frame_stone) {
		p.fill_rect(t, th.colour(Mui_colour::accent));
		p.bevel(t, std::max(1, p.px(2)), th.colour(Mui_colour::accent_hover), th.colour(Mui_colour::frame_dark));
	} else {
		p.rounded_fill(t, std::min(t.w, t.h) / 2, th.colour(Mui_colour::accent));
	}
}

void Gump_skin::close_control(const TileRect& check_rect, bool pushed, bool as_x) {
	if (check_rect.w <= 0 || check_rect.h <= 0) {
		return;
	}
	Mui_painter&   p    = *paint;
	const auto&    th   = *theme_ptr;
	const TileRect t    = to_skin(check_rect);
	const int      side = std::max(t.w, t.h);
	const TileRect sq(t.x + (t.w - side) / 2, t.y + (t.h - side) / 2, side, side);
	if (th.frame_stone) {
		const uint8 light = th.colour(Mui_colour::frame_light);
		const uint8 dark  = th.colour(Mui_colour::frame_dark);
		p.fill_rect(sq, th.colour(Mui_colour::frame));
		p.bevel(sq, std::max(1, p.px(2)), pushed ? dark : light, pushed ? light : dark);
		p.icon(as_x ? Mui_icon::close : Mui_icon::check, sq,
			   th.colour(
					   as_x     ? Mui_colour::text
					   : pushed ? Mui_colour::accent_hover
								: Mui_colour::accent));
	} else {
		// The classic gump's checkmark stays a tick (as in Classic); only the
		// windows of the UI Standard (as_x) have the X.
		p.rounded_fill(sq, side / 2, th.colour(pushed ? Mui_colour::accent_hover : Mui_colour::panel_alt));
		p.rounded_frame(sq, side / 2, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
		p.icon(as_x ? Mui_icon::close : Mui_icon::check, sq, th.colour(as_x ? Mui_colour::text : Mui_colour::accent));
	}
	last_close_tick = !as_x;
}

/*
 *  The opaque pixels' bounding box of a frame: painted into a scratch
 *  buffer filled with the transparent index, then scanned.
 */

/*
 *  The checkmark's strip of a classic gump picture: a textured band behind
 *  the picture, reaching out past it where the tick sits. It is found by a
 *  flood from the tick's centre through neighbouring pixels of similar
 *  colour (the texture), which stops at the picture's outline and at
 *  colours unlike the strip's; then from the far end of the strip's rows,
 *  for its part on the other side of the picture. The strip's dark border
 *  lines go with it where nothing but the strip is behind them.
 */
Gump_skin::Art_band Gump_skin::find_band(const ShapeID& sid, int cx, int cy) {
	static std::map<std::tuple<int, int, int, int, int>, Art_band> cache;
	const auto key = std::make_tuple(static_cast<int>(sid.get_shapefile()), sid.get_shapenum(), sid.get_framenum(), cx, cy);
	auto       it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	Art_band     band;
	Shape_frame* frame = sid.get_shape();
	const int    fw    = frame ? frame->get_width() : 0;
	const int    fh    = frame ? frame->get_height() : 0;
	if (fw <= 0 || fh <= 0) {
		cache[key] = band;
		return band;
	}
	Image_buffer8 tmp{static_cast<unsigned>(fw), static_cast<unsigned>(fh)};
	tmp.fill8(255);
	if (frame->is_rle()) {
		frame->paint_rle(&tmp, frame->get_xleft(), frame->get_yabove());
	} else {
		frame->paint(&tmp, frame->get_xleft(), frame->get_yabove());
	}
	const unsigned char* bits  = tmp.get_bits();
	const int            pitch = static_cast<int>(tmp.get_line_width());
	auto                 pix   = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < fw && y < fh ? int(bits[y * pitch + x]) : 255;
	};
	auto rgb = [](int c, int& r, int& g, int& b) {
		const uint32 v = Mui_theme::index_rgb(uint8(c));
		r              = int((v >> 16) & 0xFF);
		g              = int((v >> 8) & 0xFF);
		b              = int(v & 0xFF);
	};
	// The black outlines: every channel dark (a dark blue is still a colour).
	auto dark = [&](int c) {
		int r;
		int g;
		int b;
		rgb(c, r, g, b);
		return std::max({r, g, b}) < 48;
	};
	auto light = [&](int x, int y) {
		const int c = pix(x, y);
		return c != 255 && !dark(c);
	};
	auto like = [&](int c1, int c2) {
		int r1;
		int g1;
		int b1;
		int r2;
		int g2;
		int b2;
		rgb(c1, r1, g1, b1);
		rgb(c2, r2, g2, b2);
		const int dr = r1 - r2;
		const int dg = g1 - g2;
		const int db = b1 - b2;
		return dr * dr + dg * dg + db * db < 75 * 75;
	};
	std::vector<unsigned char> mask(size_t(fw) * size_t(fh), 0);
	// Grow the mask from seeds (or from all of it) to light neighbours in
	// rows top to bottom that `joins` accepts (neighbour colour, own colour).
	auto grow = [&](std::vector<std::pair<int, int>> todo, int top, int bottom, const std::function<bool(int, int)>& joins) {
		for (const auto& [sx, sy] : std::vector<std::pair<int, int>>(todo)) {
			if (light(sx, sy)) {
				mask[size_t(sy * fw + sx)] = 1;
			}
		}
		while (!todo.empty()) {
			const auto [x, y] = todo.back();
			todo.pop_back();
			const int here = pix(x, y);
			for (const auto& [nx, ny] : {
						 std::pair{x + 1,     y},
                         std::pair{x - 1,     y},
                         std::pair{    x, y + 1},
                         std::pair{    x, y - 1}
            }) {
				if (ny < top || ny > bottom || !light(nx, ny) || mask[size_t(ny * fw + nx)] || !joins(pix(nx, ny), here)) {
					continue;
				}
				mask[size_t(ny * fw + nx)] = 1;
				todo.emplace_back(nx, ny);
			}
		}
	};
	auto flood = [&](const std::vector<std::pair<int, int>>& seeds, int top, int bottom) {
		std::vector<std::pair<int, int>> todo;
		for (const auto& s : seeds) {
			if (light(s.first, s.second) && !mask[size_t(s.second * fw + s.first)]) {
				todo.push_back(s);
			}
		}
		grow(todo, top, bottom, like);
	};
	auto masked = [&] {
		std::vector<std::pair<int, int>> out;
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				if (mask[size_t(y * fw + x)]) {
					out.emplace_back(x, y);
				}
			}
		}
		return out;
	};
	// The seed: the light pixel nearest the tick's centre.
	int sx = -1;
	int sy = -1;
	for (int r = 0; r <= 4 && sx < 0; r++) {
		for (int dy = -r; dy <= r && sx < 0; dy++) {
			for (int dx = -r; dx <= r && sx < 0; dx++) {
				if (light(cx + dx, cy + dy)) {
					sx = cx + dx;
					sy = cy + dy;
				}
			}
		}
	}
	if (sx >= 0) {
		flood(
				{
						{sx, sy}
        },
				0, fh - 1);
		int top    = fh;
		int bottom = -1;
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				if (mask[size_t(y * fw + x)]) {
					top    = std::min(top, y);
					bottom = std::max(bottom, y);
				}
			}
		}
		// The strip's far end: the last pixels of its rows (inside a border line).
		std::vector<std::pair<int, int>> far_pts;
		for (int y = top; y <= bottom; y++) {
			int x = fw - 1;
			while (x >= 0 && pix(x, y) == 255) {
				x--;
			}
			for (int k = 0; k < 3 && x >= 0 && pix(x, y) != 255 && dark(pix(x, y)); k++) {
				x--;
			}
			if (x < 0 || !light(x, y) || mask[size_t(y * fw + x)]) {
				continue;
			}
			// Only where it looks like the strip found so far.
			bool similar = false;
			for (int yy = top; yy <= bottom && !similar; yy++) {
				for (int xx = 0; xx < fw && !similar; xx++) {
					similar = mask[size_t(yy * fw + xx)] && like(pix(xx, yy), pix(x, y));
				}
			}
			if (similar) {
				far_pts.emplace_back(x, y);
			}
		}
		flood(far_pts, top, bottom);
		// The strip's own colours (exactly), joined to it, a row past its edges.
		const auto        strip = masked();
		std::vector<bool> colours(256, false);
		long              sum_r = 0;
		long              sum_g = 0;
		long              sum_b = 0;
		for (const auto& [mx, my] : strip) {
			const int c        = pix(mx, my);
			colours[size_t(c)] = true;
			int r;
			int g;
			int b;
			rgb(c, r, g, b);
			sum_r += r;
			sum_g += g;
			sum_b += b;
		}
		const int top2    = std::max(0, top - 1);
		const int bottom2 = std::min(fh - 1, bottom + 1);
		grow(strip, top2, bottom2, [&](int c, int) {
			return bool(colours[size_t(c)]);
		});
		// A blue strip (water, the paperdoll's) has darker and lighter blues
		// than the flood joins: take any blue next to it.
		const long n = std::max<long>(1, long(strip.size()));
		if (sum_b / n > sum_r / n + 60 && sum_b / n > sum_g / n + 60) {
			grow(masked(), top2, bottom2, [&](int c, int here) {
				int r1;
				int g1;
				int b1;
				int r2;
				int g2;
				int b2;
				rgb(c, r1, g1, b1);
				rgb(here, r2, g2, b2);
				const int d = (r1 - r2) * (r1 - r2) + (g1 - g2) * (g1 - g2) + (b1 - b2) * (b1 - b2);
				return b1 > r1 + 40 && d < 150 * 150;
			});
		}
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				if (mask[size_t(y * fw + x)]) {
					top    = std::min(top, y);
					bottom = std::max(bottom, y);
				}
			}
		}
		// The strip's border lines: a rim of up to three pixels between the
		// strip and the outside (nothing of the picture behind it).
		for (int pass = 0; pass < 3; pass++) {
			std::vector<int> add;
			for (int y = 0; y < fh; y++) {
				for (int x = 0; x < fw; x++) {
					if (!mask[size_t(y * fw + x)]) {
						continue;
					}
					for (const auto& [dx, dy] : {
								 std::pair{ 1,  0},
                                 std::pair{-1,  0},
                                 std::pair{ 0,  1},
                                 std::pair{ 0, -1}
                    }) {
						const int px = x + dx;
						const int py = y + dy;
						const int c  = pix(px, py);
						if (c == 255 || mask[size_t(py * fw + px)]) {
							continue;
						}
						const int qx = x + 2 * dx;
						const int qy = y + 2 * dy;
						if (pix(qx, qy) == 255 || (qx >= 0 && qy >= 0 && qx < fw && qy < fh && mask[size_t(qy * fw + qx)])) {
							add.push_back(py * fw + px);
						}
					}
				}
			}
			for (const int i : add) {
				mask[size_t(i)] = 1;
			}
		}
		// Thin lines left of the strip's border (up to two pixels thick, with
		// the outside or the strip on both sides), in and next to its rows.
		auto gone = [&](int x, int y) {
			return pix(x, y) == 255 || (x >= 0 && y >= 0 && x < fw && y < fh && mask[size_t(y * fw + x)]);
		};
		for (int pass = 0; pass < 4; pass++) {
			std::vector<int> add;
			for (int y = std::max(0, top - 2); y <= std::min(fh - 1, bottom + 2); y++) {
				for (int x = 0; x < fw; x++) {
					if (gone(x, y)) {
						continue;
					}
					const bool across
							= (gone(x, y - 1) && (gone(x, y + 1) || gone(x, y + 2))) || (gone(x, y + 1) && gone(x, y - 2));
					const bool along = (gone(x - 1, y) && (gone(x + 1, y) || gone(x + 2, y))) || (gone(x + 1, y) && gone(x - 2, y));
					if (across || along) {
						add.push_back(y * fw + x);
					}
				}
			}
			for (const int i : add) {
				mask[size_t(i)] = 1;
			}
		}
		// Pieces of the strip the flood could not reach because the picture's
		// outline cuts them off (the orange behind an open flap): groups of its
		// exact colours, in its rows, of more than a speckle.
		{
			std::vector<unsigned char> seen(size_t(fw) * size_t(fh), 0);
			// The strip's colours: exactly those it has, or near their mean (its highlights).
			const long cn       = std::max<long>(1, long(strip.size()));
			const int  mr       = int(sum_r / cn);
			const int  mg       = int(sum_g / cn);
			const int  mb       = int(sum_b / cn);
			auto       stripish = [&](int c) {
                if (c == 255) {
                    return false;
                }
                if (colours[size_t(c)]) {
                    return true;
                }
                int r;
                int g;
                int b;
                rgb(c, r, g, b);
                return (r - mr) * (r - mr) + (g - mg) * (g - mg) + (b - mb) * (b - mb) < 70 * 70;
			};
			for (int y0 = top2; y0 <= bottom2; y0++) {
				for (int x0 = 0; x0 < fw; x0++) {
					const auto start = size_t(y0 * fw + x0);
					if (seen[start] || mask[start] || !stripish(pix(x0, y0))) {
						continue;
					}
					std::vector<std::pair<int, int>> group;
					std::vector<std::pair<int, int>> todo{
							{x0, y0}
                    };
					seen[start] = 1;
					while (!todo.empty()) {
						const auto [cx2, cy2] = todo.back();
						todo.pop_back();
						group.emplace_back(cx2, cy2);
						for (const auto& [dx, dy] : {
									 std::pair{ 1,  0},
                                     std::pair{-1,  0},
                                     std::pair{ 0,  1},
                                     std::pair{ 0, -1}
                        }) {
							const int nx = cx2 + dx;
							const int ny = cy2 + dy;
							if (nx < 0 || ny < top2 || nx >= fw || ny > bottom2) {
								continue;
							}
							const auto ni = size_t(ny * fw + nx);
							if (seen[ni] || mask[ni] || !stripish(pix(nx, ny))) {
								continue;
							}
							seen[ni] = 1;
							todo.emplace_back(nx, ny);
						}
					}
					// A group of its exact colours goes whatever its size (its last speckles);
					// one of near colours only when it is more than a speckle.
					const bool exact_only = std::all_of(group.begin(), group.end(), [&](const std::pair<int, int>& g) {
						return colours[size_t(pix(g.first, g.second))];
					});
					if (group.size() >= 6 || exact_only) {
						for (const auto& [gx, gy] : group) {
							mask[size_t(gy * fw + gx)] = 1;
						}
					}
				}
			}
			// What is left of its colours in its rows (the tests expect none).
			for (int y0 = top2; y0 <= bottom2; y0++) {
				for (int x0 = 0; x0 < fw; x0++) {
					if (!mask[size_t(y0 * fw + x0)] && pix(x0, y0) != 255 && colours[size_t(pix(x0, y0))]) {
						band.leftover++;
					}
				}
			}
		}
		// The picture's own columns: what is left.
		int keep_l = fw;
		int keep_r = 0;
		int erased = 0;
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				if (mask[size_t(y * fw + x)]) {
					erased++;
				} else if (pix(x, y) != 255) {
					keep_l = std::min(keep_l, x);
					keep_r = std::max(keep_r, x + 1);
				}
			}
		}
		// A flood that took most of the picture found no strip.
		int opaque = 0;
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				opaque += pix(x, y) != 255;
			}
		}
		if (erased > 0 && keep_r > keep_l && erased * 2 < opaque) {
			band.top    = top;
			band.bottom = bottom + 1;
			band.keep_l = keep_l;
			band.keep_r = keep_r;
			band.w      = fw;
			band.mask   = std::make_shared<const std::vector<unsigned char>>(std::move(mask));
		}
	}
	cache[key] = band;
	return band;
}

void Gump_skin::tick_centre(int& dx, int& dy) {
	dx                = 0;
	dy                = 0;
	Shape_frame* tick = game ? ShapeID(game->get_shape("gumps/check"), 0, SF_GUMPS_VGA).get_shape() : nullptr;
	if (tick) {
		dx = tick->get_width() / 2 - tick->get_xleft();
		dy = tick->get_height() / 2 - tick->get_yabove();
	}
}

void Gump_skin::erase_band(Image_buffer8* ib, const ShapeID& sid, int hx, int hy, int cx, int cy) {
	const Art_band band  = find_band(sid, cx, cy);
	Shape_frame*   frame = sid.get_shape();
	if (!ib || !frame || band.top < 0 || !band.mask) {
		return;
	}
	const int x0   = hx - frame->get_xleft();
	const int y0   = hy - frame->get_yabove();
	const int rows = int(band.mask->size()) / std::max(1, band.w);
	for (int y = 0; y < rows; y++) {
		for (int x = 0; x < band.w; x++) {
			if ((*band.mask)[size_t(y * band.w + x)]) {
				ib->fill8(255, 1, 1, x0 + x, y0 + y);
			}
		}
	}
}

TileRect Gump_skin::art_bounds(const ShapeID& sid) {
	static std::map<std::tuple<int, int, int>, TileRect> cache;
	const auto key = std::make_tuple(static_cast<int>(sid.get_shapefile()), sid.get_shapenum(), sid.get_framenum());
	auto       it  = cache.find(key);
	if (it != cache.end()) {
		return it->second;
	}
	TileRect     r(0, 0, 0, 0);
	Shape_frame* frame = sid.get_shape();
	const int    fw    = frame ? frame->get_width() : 0;
	const int    fh    = frame ? frame->get_height() : 0;
	if (fw > 0 && fh > 0) {
		Image_buffer8 tmp{static_cast<unsigned>(fw), static_cast<unsigned>(fh)};
		tmp.fill8(255);
		if (frame->is_rle()) {
			frame->paint_rle(&tmp, frame->get_xleft(), frame->get_yabove());
		} else {
			frame->paint(&tmp, frame->get_xleft(), frame->get_yabove());
		}
		const unsigned char* bits  = tmp.get_bits();
		const int            pitch = static_cast<int>(tmp.get_line_width());
		int                  x0    = fw;
		int                  y0    = fh;
		int                  x1    = -1;
		int                  y1    = -1;
		for (int y = 0; y < fh; y++) {
			for (int x = 0; x < fw; x++) {
				if (bits[y * pitch + x] != 255) {
					x0 = std::min(x0, x);
					x1 = std::max(x1, x);
					y0 = std::min(y0, y);
					y1 = std::max(y1, y);
				}
			}
		}
		if (x1 >= 0) {
			r = TileRect(x0 - frame->get_xleft(), y0 - frame->get_yabove(), x1 - x0 + 1, y1 - y0 + 1);
		}
	}
	cache[key] = r;
	return r;
}
