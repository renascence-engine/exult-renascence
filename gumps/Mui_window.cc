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

#include "Mui_window.h"

#include "Configuration.h"
#include "Controller.h"
#include "Custom_bar.h"
#include "Gump_manager.h"
#include "Mui_font.h"
#include "Mui_router.h"
#include "Mui_selftest.h"
#include "Pad_logic.h"
#include "Yesno_gump.h"
#include "exult.h"
#include "exult_flx.h"
#include "game.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "items.h"
#include "mouse.h"
#include "shapeid.h"
#include "touchui.h"
#include "ui_frame_timing.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <typeinfo>

namespace {
	class Strings : public GumpStrings {
	public:
		static auto Close() {
			return get_text_msg(0xC07 - msg_file_start);
		}

		static auto KeyboardHint() {
			return get_text_msg(0xC08 - msg_file_start);
		}

		static auto OK() {
			return get_text_msg(0xC09 - msg_file_start);
		}

		static auto Cancel() {
			return get_text_msg(0xC0A - msg_file_start);
		}

		static auto CloseHelp() {
			return get_text_msg(0xC1C - msg_file_start);
		}

		static auto ResetPage() {
			return get_text_msg(0xC2B - msg_file_start);
		}

		static auto Apply() {
			return get_text_msg(0xC2C - msg_file_start);
		}

		static auto DiscardQuestion() {
			return get_text_msg(0x1040 - msg_file_start);
		}

		static auto Discard() {
			return get_text_msg(0x1041 - msg_file_start);
		}

		static auto KeepEditing() {
			return get_text_msg(0x1042 - msg_file_start);
		}

		static auto Confirm() {
			return get_text_msg(0xD2A - msg_file_start);
		}

		static auto HowMany() {
			return get_text_msg(0xD2B - msg_file_start);
		}
	};

	// Where the user dragged each kind of window to (offset from the centred
	// place, layer pixels), for this session only.
	std::map<std::string, std::pair<int, int>>& saved_positions() {
		static std::map<std::string, std::pair<int, int>> positions;
		return positions;
	}

	// Themed windows open: the classic questions use the themed dialog.
	int open_windows = 0;

	bool themed_ask(const std::string& text, int timeout) {
		return Mui_dialog_window::ask(text, timeout);
	}

	bool themed_number(int minv, int maxv, int step, int defval, bool can_escape, int& value) {
		return Mui_dialog_window::ask_number(minv, maxv, step, defval, can_escape, value);
	}

	Image_window* iwin() {
		return Game_window::get_instance()->get_win();
	}

	std::vector<Mui_window*>& live_list() {
		static std::vector<Mui_window*> windows;
		return windows;
	}
}    // namespace

Mui_window::Mui_window(std::string title_, const char* window_key) : Modal_gump(nullptr, -1), title(std::move(title_)) {
	theme_ptr = Mui_theme::load(Mui::window_style(window_key));
	if (!theme_ptr) {
		theme_ptr = Mui_theme::load("modern");
	}
	if (open_windows++ == 0) {
		Yesno_gump::themed_ask           = &themed_ask;
		Gump_manager::themed_number_hook = &themed_number;
	}
}

Mui_window::~Mui_window() {
	if (live_mode) {
		auto& v = live_list();
		v.erase(std::remove(v.begin(), v.end(), this), v.end());
	}
	if (--open_windows == 0) {
		Yesno_gump::themed_ask           = nullptr;
		Gump_manager::themed_number_hook = nullptr;
	}
	Mui_selftest::forget(this);
	TextInput::stop(this);
	destroy_layers();
}

/*
 *  Layers: one full-display 8-bit layer for the window and a 1x1 scrim
 *  stretched over the display below it.
 */

bool Mui_window::ensure_layers() {
	Image_window* w  = iwin();
	const int     dw = w->get_display_width();
	const int     dh = w->get_display_height();
	if (dw <= 0 || dh <= 0) {
		return false;
	}
	const int pct = Mui::menu_scale();
	const int opa = Mui::menu_opacity(theme_ptr->opacity);
	if (layer >= 0 && dw == layer_w && dh == layer_h && opa == opacity_pct) {
		const int tpct = Mui_theme::text_percent();
		if (pct != scale_percent || tpct != text_percent) {
			// The menu size or the text size was changed in Options.
			scale_percent = pct;
			text_percent  = tpct;
			scale         = Mui_theme::ui_scale(dw, dh, pct);
			dirty         = true;
			reset_position();
			if (!need_build) {
				rebuild();
			}
		}
		return true;
	}
	destroy_layers();
	layer_w     = dw;
	layer_h     = dh;
	opacity_pct = opa;
	// Layers from the bottom: scrim, frame and fills (only below 100%), text
	// and controls. At 100% the frame is painted into the top layer as before.
	// A live window leaves the world undimmed: no scrim.
	if (!live_mode) {
		scrim = w->create_layer("mui scrim", 1, 1, 255, 0, z_hint - 2);
	}
	if (opacity_pct < 100) {
		bg_layer = w->create_layer("mui bg", dw, dh, 255, 0, z_hint - 1);
	}
	layer = w->create_layer("mui", dw, dh, 255, 0, z_hint);
	if (layer < 0 || (scrim < 0 && !live_mode) || (opacity_pct < 100 && bg_layer < 0)) {
		destroy_layers();
		return false;
	}
	w->layer_set_ui_kind(layer, Image_window::UiLayerMenus);
	w->layer_set_dest(layer, 0, 0, dw, dh);
	if (bg_layer >= 0) {
		w->layer_set_ui_kind(bg_layer, Image_window::UiLayerMenus);
		w->layer_set_dest(bg_layer, 0, 0, dw, dh);
		w->layer_set_alpha(bg_layer, static_cast<unsigned char>(opacity_pct * 255 / 100));
	}
	if (scrim >= 0) {
		w->layer_set_ui_kind(scrim, Image_window::UiLayerMenus);
		w->layer_set_dest(scrim, 0, 0, dw, dh);
		w->layer_set_alpha(scrim, static_cast<unsigned char>(theme_ptr->backdrop_alpha));
		w->get_layer_ibuf(scrim)->fill8(theme_ptr->colour(Mui_colour::backdrop));
		w->layer_set_dirty(scrim);
	}
	scale_percent = pct;
	text_percent  = Mui_theme::text_percent();
	scale         = Mui_theme::ui_scale(dw, dh, pct);
	dirty         = true;
	// Size changed: relayout (the widget tree is kept).
	if (!need_build) {
		layout_all();
	}
	return true;
}

void Mui_window::destroy_layers() {
	Image_window* w = iwin();
	if (layer >= 0) {
		w->destroy_layer(layer);
	}
	if (bg_layer >= 0) {
		w->destroy_layer(bg_layer);
	}
	if (scrim >= 0) {
		w->destroy_layer(scrim);
	}
	layer = scrim = bg_layer = -1;
	layer_w = layer_h = 0;
}

void Mui_window::hide_layers() {
	Image_window* w = iwin();
	if (layer >= 0) {
		w->layer_set_visible(layer, false);
	}
	if (bg_layer >= 0) {
		w->layer_set_visible(bg_layer, false);
	}
	if (scrim >= 0) {
		w->layer_set_visible(scrim, false);
	}
	gwin->set_all_dirty();
}

void Mui_window::run_hidden(const std::function<void()>& fn) {
	TextInput::stop(this);
	hide_layers();
	gwin->paint();
	fn();
	dirty = true;
	gwin->set_all_dirty();
	update_text_input();
}

void Mui_window::set_layer_z_hint(int z) {
	z_hint = z;
	if (layer >= 0) {
		iwin()->layer_set_z(layer, z);
		if (scrim >= 0) {
			iwin()->layer_set_z(scrim, z - 2);
		}
		if (bg_layer >= 0) {
			iwin()->layer_set_z(bg_layer, z - 1);
		}
	}
}

bool Mui_window::display_to_local(int sx, int sy, int& lx, int& ly) const {
	if (layer < 0) {
		lx = sx;
		ly = sy;
		return true;
	}
	iwin()->screen_to_layer(layer, sx, sy, lx, ly);
	return true;
}

bool Mui_window::has_point(int x, int y) const {
	ignore_unused_variable_warning(x, y);
	// A live window takes its mouse events from live_event() (display
	// coordinates), so it never claims a game-coordinate point here.
	return !live_mode;
}

TileRect Mui_window::get_rect() const {
	return TileRect(0, 0, gwin->get_width(), gwin->get_height());
}

/*
 *  Building and layout.
 */

std::string Mui_window::default_help() const {
	if (Controller::last_input_was_pad()) {
		// The pad's buttons instead of the keys (exultmsg 0xFF2).
		return Controller::with_glyphs(
				message_or(0xFF2, "%1 select, %2 back, %3 %4 tabs and parts"),
				{Pad_button::A, Pad_button::B, Pad_button::LB, Pad_button::RB});
	}
	return Strings::KeyboardHint();
}

void Mui_window::post(std::function<void()> fn) {
	pending.push_back(std::move(fn));
}

void Mui_window::process_pending() {
	while (!pending.empty()) {
		auto todo = std::move(pending);
		pending.clear();
		for (auto& fn : todo) {
			fn();
		}
	}
	if (need_build && layer >= 0) {
		rebuild_now();
	}
}

void Mui_window::rebuild() {
	need_build = true;
	dirty      = true;
}

void Mui_window::rebuild(const std::string& focus_id) {
	requested_focus = focus_id;
	rebuild();
}

void Mui_window::clear_pointers() {
	hover     = nullptr;
	pressed   = nullptr;
	tip_owner = nullptr;
	tip_shown = false;
	if (focus) {
		focus_id_for_rebuild = focus->id;
	}
	focus = nullptr;
}

void Mui_window::rebuild_now() {
	need_build = false;
	if (!theme_adjusted) {
		theme_adjusted = true;
		auto t         = std::make_shared<Mui_theme>(*theme_ptr);
		adjust_theme(*t);
		theme_ptr = t;
	}
	clear_pointers();
	if (!requested_focus.empty()) {
		focus_id_for_rebuild = requested_focus;
		requested_focus.clear();
	}
	overlays.clear();
	// Body.
	auto box = std::make_unique<Mui_box>(Mui_box::Dir::vertical, "mui.body.box");
	box->pad = 4;    // Room for focus rings at the edges.
	body_box = box.get();
	body     = std::make_unique<Mui_scroll_view>(std::move(box), "mui.body");
	build(*body_box);
	// One command button size in every window's body (R6).
	standard_buttons(*body_box);
	// Tabs.
	const auto labels = tab_labels();
	tabs.reset();
	if (!labels.empty()) {
		tab_index  = std::clamp(tab_index, 0, int(labels.size()) - 1);
		tabs       = std::make_unique<Mui_tabs>("mui.tabs", labels, tab_index, theme_ptr->tabs_left, [this](int i) {
            post([this, i] {
                on_tab(i);
                tab_index = i;
                rebuild();
            });
        });
		tabs->keys = tab_keys();
	}
	// Optional sidebar (a tree) in place of the tabs.
	if (sidebar) {
		sidebar_scroll = sidebar->scroll;
	}
	sidebar.reset();
	if (auto content = build_sidebar()) {
		sidebar         = std::make_unique<Mui_scroll_view>(std::move(content), "mui.sidebar");
		sidebar->scroll = sidebar_scroll;    // Clamped by its layout.
	}
	// Close button in the title bar.
	close_button           = std::make_unique<Mui_button>("mui.close", "", Mui_button::Style::flat, [this] {
        post([this] {
            request_cancel();
        });
    });
	close_button->has_icon = true;
	close_button->icon     = Mui_icon::close;
	close_button->help     = Strings::CloseHelp();
	// Optional title bar widgets.
	title_bar = std::make_unique<Mui_box>(Mui_box::Dir::horizontal, "mui.titlebar");
	build_title(*title_bar);
	if (title_bar->get_children().empty()) {
		title_bar.reset();
	}
	// Footer: page buttons on the right. The menu style is chosen on the UI
	// page of Options.
	help_line = std::make_unique<Mui_help_line>();
	footer    = std::make_unique<Mui_box>(Mui_box::Dir::horizontal, "mui.footer");
	footer->add<Mui_spacer>(0, true);
	build_footer(*footer);
	standard_buttons(*footer);
	for (Mui_widget* w : roots()) {
		w->attach(this);
	}
	if (!pos_loaded) {
		pos_loaded = true;
		auto it    = saved_positions().find(typeid(*this).name());
		if (remember_position() && it != saved_positions().end()) {
			drag_dx = it->second.first;
			drag_dy = it->second.second;
		}
	}
	layout_all();
	// Restore focus by id, else the first focusable widget of the body.
	Mui_widget* f = focus_id_for_rebuild.empty() ? nullptr : find(focus_id_for_rebuild);
	if (!f || !f->focusable) {
		std::vector<Mui_widget*> all;
		body->collect(all);
		for (auto* w : all) {
			if (w->focusable && w->is_live()) {
				f = w;
				break;
			}
		}
	}
	focus_id_for_rebuild.clear();
	set_focus(f);
	dirty = true;
}

void Mui_window::layout_all() {
	if (layer < 0 || !body) {
		return;
	}
	auto*       buf = static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(layer));
	Mui_painter p(buf, *theme_ptr, scale);
	const auto& m      = theme_ptr->metrics;
	const bool  stone  = theme_ptr->bevelled();
	const int   margin = fills_display() ? 0 : p.px(16);
	float       wref;
	float       href;
	preferred_size(wref, href);
	const int fb      = frame_border(*theme_ptr, scale);
	const int title_h = p.px(m.title_h);
	// No footer strip when a window has no page buttons (only the spacer).
	const int  foot_h    = footer->get_children().size() > 1 ? p.px(m.footer_h) : 0;
	const int  help_h    = show_help_line() ? p.line_height(Mui_font_role::small) + p.px(m.gap) : 0;
	const int  pad       = p.px(m.gap * 2);
	const bool left_tabs = (tabs && theme_ptr->tabs_left) || sidebar;
	const int  tabs_h    = tabs && !left_tabs ? p.px(m.tab_h) : 0;
	const int  side_w    = left_tabs ? p.px(sidebar ? sidebar_width() : theme_ptr->sidebar_width) : 0;
	int        w         = std::min(p.px(wref), layer_w - 2 * margin);
	ignore_unused_variable_warning(stone);
	int h;
	if (href > 0) {
		h = std::min(p.px(href), layer_h - 2 * margin);
	} else {
		// Fit the content.
		int cw;
		int ch;
		body->measure(p, w - 2 * fb - side_w - 2 * pad, cw, ch);
		h = std::min(2 * fb + title_h + tabs_h + ch + 2 * pad + help_h + foot_h, layer_h - 2 * margin);
	}
	// Centred, moved by the user's drag, kept on the display.
	const int cx = (layer_w - w) / 2;
	const int cy = (layer_h - h) / 2;
	const int fx = std::clamp(cx + drag_dx, 0, std::max(0, layer_w - w));
	const int fy = std::clamp(cy + drag_dy, 0, std::max(0, layer_h - h));
	drag_dx      = fx - cx;
	drag_dy      = fy - cy;
	frame_rect   = TileRect(fx, fy, w, h);
	// The gump look has the checkmark tab of Exult's menus on the left, its
	// right part under the frame as in the classic gumps. It gets smaller
	// (whole multiples) to fit beside the window, or is left out.
	tick_rect        = TileRect(0, 0, 0, 0);
	tick_scale       = 0;
	Shape_frame* tab = theme_ptr->frame_gump && show_tick_tab() ? tick_tab_shape() : nullptr;
	if (tab && tab->get_width() > 0 && tab->get_height() > 0) {
		int k = std::max(1, int(scale * 3 + 0.5f));
		while (k > 0 && (k * tab->get_width() - fb > frame_rect.x || k * tab->get_height() + 2 * fb > h)) {
			k--;
		}
		if (k > 0) {
			tick_scale      = k;
			const int tab_w = tab->get_width() * k;
			const int tab_h = tab->get_height() * k;
			tick_rect       = TileRect(frame_rect.x + fb - tab_w, frame_rect.y + frame_rect.h - fb - tab_h, tab_w, tab_h);
		}
	}
	frame_rects       = frame_layout(*theme_ptr, scale, frame_rect, title_bar ? title_bar_width() : 0);
	const TileRect in = frame_rects.inner;
	title_rect        = frame_rects.title;
	footer_rect       = TileRect(in.x, in.y + in.h - foot_h, in.w, foot_h);
	help_rect         = TileRect(in.x, footer_rect.y - help_h, in.w, help_h);
	int top           = title_rect.y + title_h;
	if (sidebar) {
		tabs_rect     = TileRect(in.x + pad / 2, top + pad / 2, side_w - pad, help_rect.y - top - pad);
		sidebar->rect = tabs_rect;
		sidebar->layout(p);
	} else if (tabs) {
		if (left_tabs) {
			tabs_rect = TileRect(in.x + pad / 2, top + pad / 2, side_w - pad, help_rect.y - top - pad);
		} else {
			tabs_rect = TileRect(in.x + pad, top, in.w - 2 * pad, tabs_h);
			top += tabs_h;
		}
		tabs->rect = tabs_rect;
		tabs->layout(p);
		int tw;
		int th;
		tabs->measure(p, tabs_rect.w, tw, th);
	} else {
		tabs_rect = TileRect(0, 0, 0, 0);
	}
	const int bx = in.x + side_w + pad;
	body_rect    = TileRect(bx, top + pad, in.x + in.w - pad - bx, help_rect.y - top - pad - pad / 2);
	body->rect   = body_rect;
	body->layout(p);
	// Surfaces below the chrome widgets (for anti-aliased text).
	const uint8 chrome_bg = stone ? theme_ptr->colour(Mui_colour::frame) : theme_ptr->colour(Mui_colour::window);
	const uint8 page_bg   = theme_ptr->colour(Mui_colour::panel);
	if (tabs) {
		tabs->surface_override = chrome_bg;
	}
	if (sidebar) {
		sidebar->surface_override = stone ? page_bg : chrome_bg;
	}
	close_button->surface_override = chrome_bg;
	close_button->flat_ink         = stone ? Mui_colour::title_text : Mui_colour::text;
	footer->surface_override       = stone ? page_bg : chrome_bg;
	help_line->surface_override    = stone ? page_bg : chrome_bg;
	body->surface_override         = page_bg;
	close_button->rect             = frame_rects.close;
	if (title_bar) {
		title_bar->surface_override = chrome_bg;
		title_bar->rect             = frame_rects.search;
		title_bar->layout(p);
	}
	help_line->rect = TileRect(help_rect.x + pad, help_rect.y, help_rect.w - 2 * pad, help_rect.h);
	footer->rect    = TileRect(footer_rect.x + pad, footer_rect.y, footer_rect.w - 2 * pad, footer_rect.h);
	footer->layout(p);
	for (auto& o : overlays) {
		if (o.dialog) {
			int ow;
			int oh;
			o.root->measure(p, p.px(460), ow, oh);
			o.root->rect = TileRect(
					frame_rect.x + (frame_rect.w - p.px(460)) / 2, frame_rect.y + (frame_rect.h - oh) / 2, p.px(460), oh);
			o.root->layout(p);
		}
	}
	dirty = true;
}

/*
 *  Painting.
 */

Shape_frame* Mui_window::tick_tab_shape() {
	return ShapeID(EXULT_FLX_CHECKMARK_BACKGROUND_SHP, 0, SF_EXULT_FLX).get_shape();
}

void Mui_window::paint_gump_box(Mui_painter& p, const TileRect& r) {
	paint_gump_box_on(p, *theme_ptr, r);
}

void Mui_window::paint_gump_box_on(Mui_painter& p, const Mui_theme& th, const TileRect& r) {
	// As Modal_gump's procedural background: a black outline round a brown
	// body with a light top-left and dark bottom-right edge, at full
	// resolution.
	const int ol = std::max(1, p.px(1.5f));
	p.fill_rect(r, 0);
	TileRect body(r.x + ol, r.y + ol, r.w - 2 * ol, r.h - 2 * ol);
	p.fill_rect(body, th.colour(Mui_colour::window));
	const int bv = std::max(1, p.px(2));
	p.bevel(body, bv, th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark));
}

void Mui_window::paint_tick_tab(Mui_painter& p) {
	if (tick_rect.w <= 0 || tick_scale <= 0) {
		return;
	}
	// The game's own checkmark tab and tick, scaled by a whole number.
	p.blit_shape(tick_tab_shape(), tick_rect, false);
	Shape_frame* tick = ShapeID(game->get_shape("gumps/check"), 0, SF_GUMPS_VGA).get_shape();
	if (tick) {
		const int fb = p.px(theme_ptr->metrics.unit * 1.5f);
		const int tw = tick->get_width() * tick_scale;
		const int th = tick->get_height() * tick_scale;
		// Centred on the part of the tab outside the frame.
		const int vis = std::max(1, tick_rect.w - fb);
		p.blit_shape(tick, TileRect(tick_rect.x + (vis - tw) / 2, tick_rect.y + (tick_rect.h - th) / 2, tw, th), false);
	}
}

void Mui_window::paint_frame(Mui_painter& p) {
	const auto& th    = *theme_ptr;
	const bool  stone = th.bevelled();
	paint_tick_tab(p);
	const auto& m = th.metrics;
	if (stone) {
		const int fb = p.px(m.unit * 1.5f);
		TileRect  in(frame_rect.x + fb, frame_rect.y + fb, frame_rect.w - 2 * fb, frame_rect.h - 2 * fb);
		if (th.frame_stone) {
			p.texture_stone(
					frame_rect, th.colour(Mui_colour::frame), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark),
					th.colour(Mui_colour::window));
			p.bevel(frame_rect, std::max(1, p.px(2)), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark));
			// Gold rule around the inner edge.
			TileRect rule = in;
			rule.enlarge(std::max(1, p.px(2)));
			p.frame_rect(rule, std::max(1, p.px(1.5f)), th.colour(Mui_colour::accent));
		} else {
			paint_gump_box(p, frame_rect);
		}
		// Body page and footer strip, sunk into the frame.
		TileRect page(in.x, title_rect.y + title_rect.h + (tabs && !th.tabs_left && !sidebar ? tabs_rect.h : 0), in.w, 0);
		page.h = in.y + in.h - page.y;
		if (th.panel_parchment) {
			p.texture_parchment(page, th.colour(Mui_colour::panel), th.colour(Mui_colour::panel), th.colour(Mui_colour::panel_alt));
		} else {
			p.fill_rect(page, th.colour(Mui_colour::panel));
		}
		p.bevel(page, std::max(1, p.px(2)), th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
		if (show_help_line()) {
			p.divider(help_rect.x + p.px(m.gap * 2), help_rect.y - p.px(m.gap) / 2, help_rect.w - p.px(m.gap * 4));
		}
		if ((tabs && th.tabs_left) || sidebar) {
			p.vline(body_rect.x - p.px(m.gap), page.y + p.px(m.gap), body_rect.h, th.colour(Mui_colour::frame_dark));
		}
	} else {
		const int rad = p.px(m.radius * 2);
		p.rounded_fill(frame_rect, rad, th.colour(Mui_colour::window));
		p.rounded_frame(frame_rect, rad, std::max(1, p.px(m.border)), th.colour(Mui_colour::frame));
		p.hline(frame_rect.x + rad, title_rect.y + title_rect.h - 1, frame_rect.w - 2 * rad, th.colour(Mui_colour::frame));
		// Body panel.
		TileRect page = body_rect;
		page.enlarge(p.px(m.gap));
		p.rounded_fill(page, p.px(m.radius), th.colour(Mui_colour::panel));
		if (footer_rect.h > 0) {
			p.hline(frame_rect.x + rad, footer_rect.y, frame_rect.w - 2 * rad, th.colour(Mui_colour::frame));
		}
	}
}

void Mui_window::paint_title(Mui_painter& p) {
	const auto& th       = *theme_ptr;
	const auto& m        = th.metrics;
	const uint8 title_bg = th.bevelled() ? th.colour(Mui_colour::frame) : th.colour(Mui_colour::window);
	ignore_unused_variable_warning(m);
	p.text_in_idx(title, frame_rects.text, title_font(), th.colour(Mui_colour::title_text), title_bg, Mui_align::left);
}

/*
 *  The one window frame.
 */

int Mui_window::frame_border(const Mui_theme& th, float scale) {
	const auto& m = th.metrics;
	const float r = th.bevelled() ? m.unit * 1.5f : m.border;
	return r <= 0 ? 0 : std::max(1, int(std::lround(r * scale)));
}

Mui_window::Frame_rects Mui_window::frame_layout(const Mui_theme& th, float scale, const TileRect& frame, float search_ref) {
	auto px = [scale](float ref) {
		return ref <= 0 ? 0 : std::max(1, int(std::lround(ref * scale)));
	};
	const auto& m = th.metrics;
	Frame_rects r;
	r.theme           = &th;
	r.scale           = scale;
	r.frame           = frame;
	r.fb              = frame_border(th, scale);
	r.pad             = px(m.gap * 2);
	const int fb      = r.fb;
	const int pad     = r.pad;
	r.inner           = TileRect(frame.x + fb, frame.y + fb, frame.w - 2 * fb, frame.h - 2 * fb);
	const int title_h = px(m.title_h);
	r.title           = TileRect(r.inner.x, r.inner.y, r.inner.w, title_h);
	const int cb      = px(m.control_h);
	r.close           = TileRect(r.title.x + r.title.w - cb - pad / 2, r.title.y + (title_h - cb) / 2, cb, cb);
	r.search          = TileRect(0, 0, 0, 0);
	if (search_ref > 0) {
		const int tw = std::min(px(search_ref), r.title.w / 2);
		r.search     = TileRect(r.close.x - pad / 2 - tw, r.title.y + (title_h - cb) / 2, tw, cb);
	}
	r.text = TileRect(
			r.title.x + px(m.gap * 2), r.title.y,
			r.title.w - px(m.gap * 4) - r.close.w - (r.search.w > 0 ? r.search.w + px(m.gap * 2) : 0), r.title.h);
	return r;
}

void Mui_window::standard_buttons(Mui_widget& root) {
	std::vector<Mui_widget*> all;
	root.collect(all);
	for (Mui_widget* w : all) {
		auto* b = dynamic_cast<Mui_button*>(w);
		if (b && b->style != Mui_button::Style::flat && !b->text.empty()) {
			b->min_w = std::max(b->min_w, button_w_ref);
		}
	}
}

void Mui_window::main_size(int lw, int lh, float scale, int& w, int& h) {
	auto px = [scale](float ref) {
		return std::max(1, int(std::lround(ref * scale)));
	};
	const int margin = px(margin_ref);
	w                = std::min(px(main_w_ref), lw - 2 * margin);
	h                = std::min(px(main_h_ref), lh - 2 * margin);
}

void Mui_window::columns(
		int body_w, int gap, bool with_tree, bool with_detail, int& tree_w, int& list_w, int& detail_w, int list_share) {
	tree_w   = with_tree ? body_w * tree_pct / 100 : 0;
	int rest = body_w - tree_w - (with_tree ? gap : 0);
	if (!with_detail) {
		list_w   = std::max(1, rest);
		detail_w = 0;
		return;
	}
	rest -= gap;
	list_w   = std::max(1, rest * list_share / 100);
	detail_w = std::max(1, rest - list_w);
}

void Mui_window::panel_size(int lw, int lh, float scale, int& w, int& h) {
	int mw = 0;
	main_size(lw, lh, scale, mw, h);
	w = std::max(1, int(std::lround(float(mw) * panel_w_ref / main_w_ref)));
}

void Mui_window::paint_title_text(Mui_painter& p, const Frame_rects& fr, const std::string& text, Mui_font_role role) {
	const Mui_theme& th       = *fr.theme;
	const uint8      title_bg = th.bevelled() ? th.colour(Mui_colour::frame) : th.colour(Mui_colour::window);
	p.text_in_idx(text, fr.text, role, th.colour(Mui_colour::title_text), title_bg, Mui_align::left);
}

void Mui_window::paint_chrome(Mui_painter& p, const Frame_rects& fr, const TileRect& page_body, bool with_page) {
	const Mui_theme& th         = *fr.theme;
	const auto&      m          = th.metrics;
	const TileRect&  frame_rect = fr.frame;
	if (th.bevelled()) {
		const TileRect& in = fr.inner;
		if (th.frame_stone) {
			p.texture_stone(
					frame_rect, th.colour(Mui_colour::frame), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark),
					th.colour(Mui_colour::window));
			p.bevel(frame_rect, std::max(1, p.px(2)), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark));
			TileRect rule = in;
			rule.enlarge(std::max(1, p.px(2)));
			p.frame_rect(rule, std::max(1, p.px(1.5f)), th.colour(Mui_colour::accent));
		} else {
			paint_gump_box_on(p, th, frame_rect);
		}
		TileRect page(in.x, fr.title.y + fr.title.h, in.w, 0);
		page.h = in.y + in.h - page.y;
		if (!with_page) {
			return;
		}
		if (th.panel_parchment) {
			p.texture_parchment(page, th.colour(Mui_colour::panel), th.colour(Mui_colour::panel), th.colour(Mui_colour::panel_alt));
		} else {
			p.fill_rect(page, th.colour(Mui_colour::panel));
		}
		p.bevel(page, std::max(1, p.px(2)), th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
	} else {
		const int rad = p.px(m.radius * 2);
		p.rounded_fill(frame_rect, rad, th.colour(Mui_colour::window));
		p.rounded_frame(frame_rect, rad, std::max(1, p.px(m.border)), th.colour(Mui_colour::frame));
		if (!with_page) {
			return;
		}
		p.hline(frame_rect.x + rad, fr.title.y + fr.title.h - 1, frame_rect.w - 2 * rad, th.colour(Mui_colour::frame));
		TileRect page = page_body;
		page.enlarge(p.px(m.gap));
		p.rounded_fill(page, p.px(m.radius), th.colour(Mui_colour::panel));
	}
}

bool Mui_window::frame_metrics(Frame_rects& out) const {
	if (frame_rects.theme == nullptr) {
		return false;
	}
	out = frame_rects;
	TileRect fr(0, 0, 0, 0);
	if (!filter_row_id().empty() && const_cast<Mui_window*>(this)->widget_rect(filter_row_id(), fr)) {
		// Where the row is with the body scrolled to the top (a small display may scroll it).
		fr.y += body ? body->scroll : 0;
		out.filters = fr;
	}
	return true;
}

void Mui_window::paint_overlay(Mui_painter& p, Overlay& o) {
	const auto& th    = *theme_ptr;
	TileRect    r     = o.root->rect;
	const int   b     = std::max(1, p.px(th.metrics.border));
	TileRect    outer = r;
	outer.enlarge(b + (o.dialog ? p.px(th.metrics.gap) : 0));
	if (o.dialog) {
		// Dim the window below.
		for (int y = frame_rect.y; y < frame_rect.y + frame_rect.h; y += 2) {
			for (int x = frame_rect.x + (y / 2 & 1); x < frame_rect.x + frame_rect.w; x += 2) {
				p.fill_rect(TileRect(x, y, 1, 1), th.colour(Mui_colour::frame_dark));
			}
		}
	}
	if (th.frame_stone) {
		TileRect s = outer;
		s.enlarge(p.px(th.metrics.unit));
		p.texture_stone(
				s, th.colour(Mui_colour::frame), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark),
				th.colour(Mui_colour::window));
		p.texture_parchment(outer, th.colour(Mui_colour::panel), th.colour(Mui_colour::panel), th.colour(Mui_colour::panel_alt));
	} else if (th.frame_gump) {
		TileRect s = outer;
		s.enlarge(p.px(th.metrics.unit));
		paint_gump_box(p, s);
		p.fill_rect(outer, th.colour(Mui_colour::panel));
		p.bevel(outer, std::max(1, p.px(2)), th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
	} else {
		p.rounded_fill(outer, p.px(th.metrics.radius), th.colour(Mui_colour::panel_alt));
		p.rounded_frame(outer, p.px(th.metrics.radius), b, th.colour(Mui_colour::frame_light));
	}
	o.root->surface_override = th.colour(th.bevelled() ? Mui_colour::panel : Mui_colour::panel_alt);
	o.root->paint(p);
}

void Mui_window::paint() {
	if (done) {
		return;
	}
	if (!ensure_layers()) {
		return;
	}
	Image_window* w = iwin();
	w->layer_set_visible(layer, true);
	if (scrim >= 0) {
		w->layer_set_visible(scrim, true);
	}
	if (bg_layer >= 0) {
		w->layer_set_visible(bg_layer, true);
	}
	if (need_build) {
		rebuild_now();
	}
	if (!dirty) {
		return;
	}
	Ui_frame_timing::note_ui_rebuild();
	dirty     = false;
	auto* buf = static_cast<Image_buffer8*>(w->get_layer_ibuf(layer));
	buf->clear_clip();
	buf->fill8(255);
	Mui_painter p(buf, *theme_ptr, scale);
	if (bg_layer >= 0) {
		// Frame and fills go to their own layer, which the opacity fades.
		auto* bbuf = static_cast<Image_buffer8*>(w->get_layer_ibuf(bg_layer));
		bbuf->clear_clip();
		bbuf->fill8(255);
		Mui_painter bp(bbuf, *theme_ptr, scale);
		paint_frame(bp);
		bbuf->clear_clip();
		w->layer_set_dirty(bg_layer);
	} else {
		paint_frame(p);
	}
	paint_title(p);
	if (tabs) {
		tabs->paint(p);
	}
	if (sidebar) {
		sidebar->paint(p);
	}
	body->paint(p);
	close_button->paint(p);
	if (title_bar) {
		title_bar->paint(p);
	}
	if (show_help_line()) {
		help_line->paint(p);
	}
	footer->paint(p);
	for (auto& o : overlays) {
		paint_overlay(p, o);
	}
	paint_tooltip(p);
	buf->clear_clip();
	w->layer_set_dirty(layer);
}

void Mui_window::force_paint() {
	dirty = true;
	gwin->set_all_dirty();
	gwin->paint();
}

bool Mui_window::run() {
	TextInput::pumped();    // The modal loop polled events just before.
	if (done) {
		hide_layers();
		return false;
	}
	ensure_layers();
	process_pending();
	if (done) {
		hide_layers();
		return false;
	}
	// Hover follows the mouse (modal gumps only get motion while dragging).
	if (layer >= 0 && !Mouse::use_touch_input && !hover_pinned) {
		float         fx;
		float         fy;
		float         rx;
		float         ry;
		SDL_Renderer* r = SDL_GetRenderer(iwin()->get_screen_window());
		SDL_GetMouseState(&fx, &fy);
		if (r && SDL_RenderCoordinatesFromWindow(r, fx, fy, &rx, &ry)) {
			int lx;
			int ly;
			display_to_local(int(rx), int(ry), lx, ly);
			Mui_widget* h = pressed ? hover : hit_widget(lx, ly);
			if (h != hover) {
				if (hover) {
					hover->on_hover_move(-1, -1);
				}
				hover = h;
				dirty = true;
			}
			if (hover && hover->on_hover_move(lx, ly)) {
				dirty = true;
			}
		}
	}
	Mui_selftest::on_window_frame(this);
	if (done) {
		hide_layers();
		return false;
	}
	// A tooltip shows after the pointer rested 600 ms on a control with no text.
	if (hover != tip_owner) {
		tip_owner   = hover;
		hover_since = SDL_GetTicks();
		if (tip_shown) {
			tip_shown = false;
			dirty     = true;
		}
	} else if (!tip_shown && hover && !tooltip_for(hover).empty() && SDL_GetTicks() - hover_since >= 600) {
		tip_shown = true;
		dirty     = true;
	}
	// Caret blink.
	if (focus && focus->wants_text()) {
		const uint32 phase = SDL_GetTicks() / 500;
		if (phase != caret_ticks) {
			caret_ticks = phase;
			dirty       = true;
		}
	}
	// Last in the frame: the next thing the modal loop does is pump events.
	sync_text_input();
	return dirty;
}

void Mui_window::close() {
	finish();
}

/*
 *  Live mode.
 */
void Mui_window::set_live(bool on) {
	if (on == live_mode) {
		return;
	}
	live_mode = on;
	auto& v   = live_list();
	if (on) {
		v.push_back(this);
	} else {
		v.erase(std::remove(v.begin(), v.end(), this), v.end());
	}
}

const std::vector<Mui_window*>& Mui_window::live_windows() {
	return live_list();
}

bool Mui_window::live_hit(int sx, int sy) const {
	if (layer < 0) {
		return false;
	}
	int lx;
	int ly;
	display_to_local(sx, sy, lx, ly);
	if (frame_rect.has_point(lx, ly)) {
		return true;
	}
	for (const Overlay& o : overlays) {
		if (o.root->rect.has_point(lx, ly)) {
			return true;
		}
	}
	return false;
}

void Mui_window::update_gump() {
	if (!live_mode) {
		return;
	}
	const bool repaint = run();    // What the modal loop does each frame.
	if (done) {
		// Not inside a widget callback: safe to delete. Deletes this.
		gwin->get_gump_man()->close_gump(this);
		return;
	}
	if (repaint) {
		gwin->set_all_dirty();
	}
}

bool Mui_window::handle_kbd_event(void* vev) {
	if (!live_mode || !vev) {
		return false;
	}
	SDL_Event&  ev      = *static_cast<SDL_Event*>(vev);
	SDL_Keycode unicode = 0;
	SDL_Keycode chr     = 0;
	if (ev.type != SDL_EVENT_KEY_DOWN) {
		return false;
	}
	Translate_keyboard(ev, chr, unicode, true);
	// The game keeps the keys the window does not need (walking, hot keys):
	// the window takes Escape, Tab, Enter and Space, everything while text or
	// a key capture has the focus, and everything while a popup is open.
	const bool text = focus && focus->is_live() && (focus->wants_text() || focus->wants_raw_keys());
	const bool own  = chr == SDLK_ESCAPE || chr == SDLK_TAB || chr == SDLK_RETURN || chr == SDLK_KP_ENTER || chr == SDLK_SPACE;
	if (!text && overlays.empty() && !own) {
		return false;
	}
	if ((ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && !text) {
		return false;
	}
	raw_key_event(ev);
	return key_down(chr, unicode);
}

bool Mui_window::live_event(SDL_Event& ev) {
	if (!live_mode || done) {
		return false;
	}
	Gump_manager* gm = gwin->get_gump_man();
	switch (ev.type) {
	case SDL_EVENT_MOUSE_BUTTON_DOWN: {
		SDL_Renderer* r    = SDL_GetRenderer(iwin()->get_screen_window());
		SDL_Event     conv = ev;
		SDL_ConvertEventToRenderCoordinates(r, &conv);
		if (!live_hit(int(conv.button.x), int(conv.button.y))) {
			return false;
		}
		live_capture = true;
		gm->set_kbd_focus(this);
		gm->handle_modal_gump_event(this, ev);
		return true;
	}
	case SDL_EVENT_MOUSE_BUTTON_UP:
	case SDL_EVENT_MOUSE_MOTION: {
		if (!live_capture) {
			return false;
		}
		if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
			live_capture = false;
		}
		if (!gm->handle_modal_gump_event(this, ev)) {
			finish();    // Right click outside the frame: classic close.
		}
		return true;
	}
	case SDL_EVENT_MOUSE_WHEEL: {
		float fx;
		float fy;
		SDL_GetMouseState(&fx, &fy);
		SDL_Renderer* r = SDL_GetRenderer(iwin()->get_screen_window());
		float         rx;
		float         ry;
		if (!r || !SDL_RenderCoordinatesFromWindow(r, fx, fy, &rx, &ry) || !live_hit(int(rx), int(ry))) {
			return false;
		}
		gm->handle_modal_gump_event(this, ev);
		return true;
	}
	case SDL_EVENT_TEXT_INPUT:
		if (focus && focus->is_live() && focus->wants_text()) {
			text_input(ev.text.text);
			return true;
		}
		return false;
	default:
		return false;
	}
}

void Mui_window::finish() {
	done = true;
	TextInput::stop(this);
	hide_layers();
}

/*
 *  Theme.
 */

void Mui_window::switch_theme(const std::string& name, bool write_menu_style) {
	post([this, name, write_menu_style] {
		auto t = Mui_theme::load(name);
		if (!t) {
			return;
		}
		if (write_menu_style) {
			config->set("config/gameplay/menu_style", name, true);
		}
		Custom_bar::sync();
		reset_position();
		theme_ptr      = t;
		theme_adjusted = false;
		if (scrim >= 0) {
			iwin()->layer_set_alpha(scrim, static_cast<unsigned char>(theme_ptr->backdrop_alpha));
			iwin()->get_layer_ibuf(scrim)->fill8(theme_ptr->colour(Mui_colour::backdrop));
			iwin()->layer_set_dirty(scrim);
		}
		if (focus) {
			focus_id_for_rebuild = focus->id;
		}
		rebuild_now();
	});
}

/*
 *  Widget lookup and focus.
 */

std::vector<Mui_widget*> Mui_window::roots() const {
	std::vector<Mui_widget*> out;
	for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
		out.push_back(it->root.get());
	}
	if (close_button) {
		out.push_back(close_button.get());
	}
	if (title_bar) {
		out.push_back(title_bar.get());
	}
	if (footer) {
		out.push_back(footer.get());
	}
	if (help_line) {
		out.push_back(help_line.get());
	}
	if (tabs) {
		out.push_back(tabs.get());
	}
	if (sidebar) {
		out.push_back(sidebar.get());
	}
	if (body) {
		out.push_back(body.get());
	}
	return out;
}

Mui_widget* Mui_window::hit_widget(int x, int y) const {
	if (!overlays.empty()) {
		return overlays.back().root->hit(x, y);
	}
	for (Mui_widget* r : roots()) {
		if (Mui_widget* w = r->hit(x, y)) {
			return w;
		}
	}
	return nullptr;
}

std::vector<Mui_widget*> Mui_window::all_widgets() const {
	std::vector<Mui_widget*> out;
	for (Mui_widget* w : roots()) {
		w->collect(out);
	}
	return out;
}

Mui_widget* Mui_window::find(const std::string& want) {
	for (Mui_widget* r : roots()) {
		if (Mui_widget* w = r->find(want)) {
			return w;
		}
	}
	return nullptr;
}

bool Mui_window::widget_rect(const std::string& want, TileRect& r) {
	if (Mui_widget* w = find(want)) {
		if (body && w != body.get()) {
			// Scroll body content into view first.
			Mui_widget* p = w->parent;
			while (p && p != body.get()) {
				p = p->parent;
			}
			if (p == body.get()) {
				body->ensure_visible(w->rect);
			}
		}
		r = w->rect;
		return true;
	}
	for (Mui_widget* root : roots()) {
		if (root->find_part(want, r)) {
			return true;
		}
	}
	return false;
}

std::vector<Mui_widget*> Mui_window::focus_chain() const {
	std::vector<Mui_widget*> all;
	if (!overlays.empty()) {
		overlays.back().root->collect(all);
	} else {
		if (title_bar) {
			title_bar->collect(all);
		}
		if (tabs) {
			tabs->collect(all);
		}
		if (sidebar) {
			sidebar->collect(all);
		}
		if (body) {
			body->collect(all);
		}
		if (footer) {
			footer->collect(all);
		}
		if (close_button) {
			close_button->collect(all);
		}
	}
	std::vector<Mui_widget*> out;
	for (auto* w : all) {
		if (w->focusable && w->is_live()) {
			out.push_back(w);
		}
	}
	return out;
}

void Mui_window::move_focus(int dir) {
	const auto chain = focus_chain();
	if (chain.empty()) {
		return;
	}
	auto it = std::find(chain.begin(), chain.end(), focus);
	int  i  = it == chain.end() ? (dir > 0 ? -1 : 0) : int(it - chain.begin());
	i       = (i + dir + int(chain.size())) % int(chain.size());
	set_focus(chain[size_t(i)]);
}

// A control's rectangle for directional focus: the part inside the scroll view
// it sits in (a tall tree is longer than its sidebar). One wholly out of view
// keeps its place, so a move towards it scrolls it in.
static Pad_logic::Rect pad_rect(const Mui_widget* w) {
	TileRect r = w->rect;
	for (const Mui_widget* p = w->parent; p; p = p->parent) {
		if (const auto* sv = dynamic_cast<const Mui_scroll_view*>(p)) {
			const TileRect in = r.intersect(sv->rect);
			if (in.w > 0 && in.h > 0) {
				r = in;
			}
		}
	}
	return {r.x, r.y, r.w, r.h};
}

void Mui_window::move_focus_dir(Pad_logic::Dir d) {
	const auto chain = focus_chain();
	if (chain.empty()) {
		return;
	}
	auto it = std::find(chain.begin(), chain.end(), focus);
	if (it == chain.end()) {
		// Nothing focused yet: the first control.
		set_focus(chain.front());
		return;
	}
	std::vector<Pad_logic::Rect> rects;
	rects.reserve(chain.size());
	for (const auto* w : chain) {
		rects.push_back(pad_rect(w));
	}
	const int at = Pad_logic::focus_dir(rects, int(it - chain.begin()), d);
	if (at >= 0) {
		set_focus(chain[size_t(at)]);
	}
}

std::string Mui_window::pad_walk_missing(int& count) const {
	const auto chain = focus_chain();
	count            = int(chain.size());
	std::vector<Pad_logic::Rect> rects;
	for (const auto* w : chain) {
		rects.push_back(pad_rect(w));
	}
	std::vector<bool> seen(chain.size(), false);
	std::vector<int>  todo;
	if (!chain.empty()) {
		seen[0] = true;
		todo.push_back(0);
	}
	while (!todo.empty()) {
		const int i = todo.back();
		todo.pop_back();
		for (const auto d : {Pad_logic::Dir::up, Pad_logic::Dir::down, Pad_logic::Dir::left, Pad_logic::Dir::right}) {
			const int j = Pad_logic::focus_dir(rects, i, d);
			if (j >= 0 && !seen[size_t(j)]) {
				seen[size_t(j)] = true;
				todo.push_back(j);
			}
		}
	}
	std::string missing;
	for (size_t i = 0; i < chain.size(); i++) {
		if (!seen[i]) {
			missing += " " + (chain[i]->id.empty() ? std::string("(no id)") : chain[i]->id);
		}
	}
	return missing;
}

// LB and RB with no tabs: step between the sidebar, the body and the footer.
void Mui_window::pad_zone(int step) {
	std::vector<Mui_widget*> zones;
	if (sidebar) {
		zones.push_back(sidebar.get());
	}
	if (body) {
		zones.push_back(body.get());
	}
	if (footer) {
		zones.push_back(footer.get());
	}
	const auto first_in = [](Mui_widget* z) -> Mui_widget* {
		std::vector<Mui_widget*> all;
		z->collect(all);
		for (auto* w : all) {
			if (w->focusable && w->is_live()) {
				return w;
			}
		}
		return nullptr;
	};
	const auto zone_of = [&](const Mui_widget* w) {
		for (; w; w = w->parent) {
			for (size_t i = 0; i < zones.size(); i++) {
				if (w == zones[i]) {
					return int(i);
				}
			}
		}
		return -1;
	};
	int at = zone_of(focus);
	if (at < 0) {
		move_focus(step);
		return;
	}
	for (int i = at + step; i >= 0 && i < int(zones.size()); i += step) {
		if (Mui_widget* w = first_in(zones[size_t(i)])) {
			set_focus(w);
			return;
		}
	}
}

Mui_scroll_view* Mui_window::scroll_target() const {
	if (overlays.empty()) {
		for (Mui_widget* w = focus; w; w = w->parent) {
			if (auto* sv = dynamic_cast<Mui_scroll_view*>(w)) {
				return sv;
			}
		}
		return body.get();
	}
	return nullptr;
}

bool Mui_window::pad_action(Pad_logic::Win_action a) {
	using Pad_logic::Dir;
	using Pad_logic::Win_action;
	process_pending();
	dirty           = true;
	const bool live = focus && focus->is_live();
	switch (a) {
	case Win_action::confirm:
		return key_down(SDLK_RETURN, SDLK_RETURN);
	case Win_action::back:
		return key_down(SDLK_ESCAPE, SDLK_ESCAPE);
	case Win_action::up:
	case Win_action::down: {
		const Dir d = a == Win_action::up ? Dir::up : Dir::down;
		if (live && focus->pad_owns_vertical() && !focus->pad_leaves(d)
			&& focus->on_key(a == Win_action::up ? SDLK_UP : SDLK_DOWN, 0)) {
			return true;
		}
		move_focus_dir(d);
		return true;
	}
	case Win_action::left:
	case Win_action::right: {
		const Dir d = a == Win_action::left ? Dir::left : Dir::right;
		if (live && !focus->pad_leaves(d) && focus->on_key(a == Win_action::left ? SDLK_LEFT : SDLK_RIGHT, 0)) {
			return true;
		}
		move_focus_dir(d);
		return true;
	}
	case Win_action::tab_prev:
	case Win_action::tab_next: {
		const int step = a == Win_action::tab_prev ? -1 : 1;
		if (!overlays.empty()) {
			move_focus(step);
		} else if (tabs && tabs->visible && !sidebar) {
			tabs->set(std::clamp(tabs->index + step, 0, std::max(0, int(tabs->labels.size()) - 1)));
		} else {
			pad_zone(step);
		}
		return true;
	}
	case Win_action::page_up:
	case Win_action::page_down:
	case Win_action::scroll_up:
	case Win_action::scroll_down: {
		const bool up   = a == Win_action::page_up || a == Win_action::scroll_up;
		const bool page = a == Win_action::page_up || a == Win_action::page_down;
		if (page && live && focus->on_key(up ? SDLK_PAGEUP : SDLK_PAGEDOWN, 0)) {
			return true;
		}
		if (Mui_scroll_view* sv = scroll_target()) {
			sv->on_wheel(0, 0, (up ? 1 : -1) * (page ? 6 : 1));
		}
		return true;
	}
	case Win_action::secondary:
		return on_pad_secondary();
	case Win_action::tertiary:
		return on_pad_tertiary();
	default:
		return false;
	}
}

bool Mui_dialog_window::pad_action(Pad_logic::Win_action a) {
	// A number dialog: Up and Down change the number.
	if (kind == Kind::number && (a == Pad_logic::Win_action::up || a == Pad_logic::Win_action::down)) {
		if (Mui_widget* f = find("dialog.number")) {
			f->on_key(a == Pad_logic::Win_action::up ? SDLK_UP : SDLK_DOWN, 0);
			set_dirty();
			return true;
		}
	}
	return Mui_window::pad_action(a);
}

void Mui_window::set_focus(Mui_widget* w) {
	if (w == focus) {
		// Same widget, or none after clear_pointers(): text input must still follow it.
		update_text_input();
		return;
	}
	Mui_widget* old = focus;
	focus           = w;
	if (old) {
		old->on_blur();
	}
	if (focus && body) {
		Mui_widget* p = focus->parent;
		while (p && p != body.get()) {
			p = p->parent;
		}
		if (p == body.get()) {
			body->ensure_visible(focus->rect);
		}
	}
	if (focus) {
		focus->on_focus();
	}
	update_text_input();
	dirty = true;
}

bool Mui_window::wants_text_input() const {
	return !done && focus && focus->wants_text();
}

void Mui_window::update_text_input() {
	// Off at once; on is left to sync_text_input() at the end of the frame, so a
	// start is always followed by an event pump before the next stop. On macOS a
	// stop releases SDL's field editor; releasing one AppKit has not yet seen as
	// first responder crashed in -[NSApplication nextEventMatchingMask:...].
	if (!wants_text_input()) {
		TextInput::stop(this);
	}
}

void Mui_window::sync_text_input() {
	if (!wants_text_input()) {
		// The window on top wants no text input, whoever started it.
		TextInput::stop(this);
		TextInput::stop_all(typeid(*this).name());
		return;
	}
	SDL_Window*            sw = iwin()->get_screen_window();
	TextInput::Area        area{};
	const TextInput::Area* ap = nullptr;
	if (touchui != nullptr && layer >= 0) {
		int sx;
		int sy;
		iwin()->layer_to_screen(layer, focus->rect.x, focus->rect.y, sx, sy);
		iwin()->screen_to_game(sx, sy, gwin->get_fastmouse(), area.gx1, area.gy1);
		iwin()->layer_to_screen(layer, focus->rect.x + focus->rect.w, focus->rect.y + focus->rect.h, sx, sy);
		iwin()->screen_to_game(sx, sy, gwin->get_fastmouse(), area.gx2, area.gy2);
		ap = &area;
	}
	TextInput::start(this, typeid(*this).name(), sw, ap);
}

std::string Mui_window::current_help() const {
	if (hover && !hover->help.empty()) {
		return hover->help;
	}
	if (focus && !focus->help.empty()) {
		return focus->help;
	}
	return default_help();
}

/*
 *  Overlays.
 */

void Mui_window::open_popup(Mui_widget* owner, std::unique_ptr<Mui_widget> content, const TileRect& r) {
	if (layer < 0) {
		return;
	}
	auto*       buf = static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(layer));
	Mui_painter p(buf, *theme_ptr, scale);
	int         w;
	int         h;
	content->measure(p, r.w, w, h);
	TileRect pr(r.x, r.y + r.h + p.px(2), std::max(r.w, w), h);
	if (pr.y + pr.h > layer_h - p.px(8)) {
		pr.y = r.y - p.px(2) - h;    // Not enough room below: open upwards.
	}
	pr.y          = std::max(0, pr.y);
	content->rect = pr;
	content->attach(this);
	content->layout(p);
	Overlay o;
	o.root            = std::move(content);
	o.owner           = owner;
	o.dialog          = false;
	o.prev_focus      = owner ? owner->id : std::string();
	Mui_widget* first = o.root.get();
	overlays.push_back(std::move(o));
	set_focus(first->focusable ? first : nullptr);
	dirty = true;
}

void Mui_window::close_overlay() {
	post([this] {
		if (overlays.empty()) {
			return;
		}
		const std::string prev = overlays.back().prev_focus;
		hover                  = nullptr;
		pressed                = nullptr;
		focus                  = nullptr;
		overlays.pop_back();
		Mui_widget* f = prev.empty() ? nullptr : find(prev);
		set_focus(f);
		dirty = true;
	});
}

void Mui_window::show_confirm(
		const std::string& msg, bool destructive, std::function<void(bool)> done_cb, const std::string& ok_label,
		const std::string& cancel_label) {
	auto box   = std::make_unique<Mui_box>(Mui_box::Dir::vertical, "mui.dialog");
	box->pad   = 8;
	auto* text = box->add<Mui_label>(msg, Mui_font_role::body, Mui_colour::text, true);
	text->id   = "mui.dialog.text";
	auto* row  = box->add<Mui_box>(Mui_box::Dir::horizontal, "mui.dialog.buttons");
	row->add<Mui_spacer>(0, true);
	auto finish_with = [this, done_cb](bool ok) {
		close_overlay();
		post([done_cb, ok] {
			if (done_cb) {
				done_cb(ok);
			}
		});
	};
	row->add<Mui_button>(
			"mui.dialog.cancel", cancel_label.empty() ? std::string(Strings::Cancel()) : cancel_label, Mui_button::Style::secondary,
			[finish_with] {
				finish_with(false);
			});
	auto* ok = row->add<Mui_button>(
			"mui.dialog.ok", ok_label.empty() ? std::string(Strings::OK()) : ok_label,
			destructive ? Mui_button::Style::destructive : Mui_button::Style::primary, [finish_with] {
				finish_with(true);
			});
	Overlay o;
	o.root       = std::move(box);
	o.dialog     = true;
	o.prev_focus = focus ? focus->id : std::string();
	o.root->attach(this);
	overlays.push_back(std::move(o));
	layout_all();
	set_focus(ok);
}

void Mui_window::show_prompt(
		const std::string& msg, const std::string& initial, std::function<void(bool, const std::string&)> done_cb) {
	auto box = std::make_unique<Mui_box>(Mui_box::Dir::vertical, "mui.dialog");
	box->pad = 8;
	box->add<Mui_label>(msg, Mui_font_role::body, Mui_colour::text, true)->id = "mui.dialog.text";
	auto* field = box->add<Mui_text_field>("mui.dialog.field", initial);
	auto* row   = box->add<Mui_box>(Mui_box::Dir::horizontal, "mui.dialog.buttons");
	row->add<Mui_spacer>(0, true);
	auto finish_with = [this, done_cb, field](bool ok) {
		const std::string value = field->text;
		close_overlay();
		post([done_cb, ok, value] {
			if (done_cb) {
				done_cb(ok, value);
			}
		});
	};
	field->on_submit = [finish_with](const std::string&) {
		finish_with(true);
	};
	row->add<Mui_button>("mui.dialog.cancel", Strings::Cancel(), Mui_button::Style::secondary, [finish_with] {
		finish_with(false);
	});
	row->add<Mui_button>("mui.dialog.ok", Strings::OK(), Mui_button::Style::primary, [finish_with] {
		finish_with(true);
	});
	Overlay o;
	o.root       = std::move(box);
	o.dialog     = true;
	o.prev_focus = focus ? focus->id : std::string();
	o.root->attach(this);
	overlays.push_back(std::move(o));
	layout_all();
	set_focus(field);
}

/*
 *  Input (coordinates are layer pixels, see display_to_local()).
 */

bool Mui_window::mouse_down(int mx, int my, MouseButton button) {
	process_pending();
	const int b = int(button);
	if (!overlays.empty()) {
		Overlay& o = overlays.back();
		if (!o.root->rect.has_point(mx, my)) {
			if (!o.dialog) {
				close_overlay();    // Click outside a popup closes it.
			}
			return true;
		}
	}
	if (button == MouseButton::Right) {
		return true;
	}
	Mui_widget* w = hit_widget(mx, my);
	if (!w && overlays.empty() && button == MouseButton::Left && title_rect.has_point(mx, my)) {
		// A drag by the title bar moves the window.
		drag_title  = true;
		drag_from_x = mx;
		drag_from_y = my;
		drag_base_x = drag_dx;
		drag_base_y = drag_dy;
		return true;
	}
	hover   = w;
	pressed = nullptr;
	// Bubble to the first widget that takes the press.
	for (Mui_widget* t = w; t; t = t->parent) {
		if (t->is_live() && t->on_mouse_down(mx, my, b)) {
			pressed = t;
			if (t->focusable) {
				set_focus(t);
			}
			break;
		}
	}
	dirty = true;
	return true;
}

bool Mui_window::mouse_up(int mx, int my, MouseButton button) {
	process_pending();
	if (drag_title && button == MouseButton::Left) {
		drag_title = false;
		if (remember_position()) {
			saved_positions()[typeid(*this).name()] = {drag_dx, drag_dy};
		}
		return true;
	}
	if (button == MouseButton::Right) {
		if (!overlays.empty()) {
			close_overlay();
			return true;
		}
		// Right-click outside the window closes it (classic behaviour).
		if (!frame_rect.has_point(mx, my)) {
			finish();
			return false;
		}
		return true;
	}
	if (pressed) {
		Mui_widget* p = pressed;
		pressed       = nullptr;
		p->on_mouse_up(mx, my, int(button), p->rect.has_point(mx, my));
	} else if (overlays.empty() && tick_rect.has_point(mx, my) && !frame_rect.has_point(mx, my)) {
		// The checkmark closes, as the close button does.
		post([this] {
			request_cancel();
		});
	}
	dirty = true;
	return true;
}

bool Mui_window::mouse_drag(int mx, int my) {
	process_pending();
	if (drag_title) {
		drag_dx = drag_base_x + (mx - drag_from_x);
		drag_dy = drag_base_y + (my - drag_from_y);
		layout_all();
		return true;
	}
	if (pressed) {
		pressed->on_mouse_move(mx, my, true);
	} else {
		Mui_widget* h = hit_widget(mx, my);
		if (h != hover) {
			if (hover) {
				hover->on_hover_move(-1, -1);
			}
			hover = h;
			dirty = true;
		}
		if (hover && hover->on_hover_move(mx, my)) {
			dirty = true;
		}
	}
	return true;
}

bool Mui_window::mousewheel_up(int mx, int my) {
	process_pending();
	for (Mui_widget* t = hit_widget(mx, my); t; t = t->parent) {
		if (t->is_live() && t->on_wheel(mx, my, 1)) {
			break;
		}
	}
	dirty = true;
	return true;
}

bool Mui_window::mousewheel_down(int mx, int my) {
	process_pending();
	for (Mui_widget* t = hit_widget(mx, my); t; t = t->parent) {
		if (t->is_live() && t->on_wheel(mx, my, -1)) {
			break;
		}
	}
	dirty = true;
	return true;
}

bool Mui_window::precise_scroll(int mx, int my, float dx, float dy) {
	process_pending();
	for (Mui_widget* t = hit_widget(mx, my); t; t = t->parent) {
		if (t->is_live() && t->on_scroll(mx, my, dx, dy)) {
			dirty = true;
			return true;
		}
	}
	return Gump::precise_scroll(mx, my, dx, dy);
}

bool Mui_window::pinch(int mx, int my, float scale) {
	process_pending();
	for (Mui_widget* t = hit_widget(mx, my); t; t = t->parent) {
		if (t->is_live() && t->on_pinch(mx, my, scale)) {
			dirty = true;
			return true;
		}
	}
	return false;
}

bool Mui_window::text_input(const char* text) {
	process_pending();
	if (focus && focus->wants_text()) {
		focus->on_text(text);
		dirty = true;
	}
	return true;
}

void Mui_window::raw_key_event(const SDL_Event& ev) {
	raw_key = ev;
}

bool Mui_window::key_down(SDL_Keycode chr, SDL_Keycode unicode) {
	process_pending();
	dirty = true;
	// A key capture sees every key, including Tab and Escape.
	if (chr != SDLK_UNKNOWN && focus && focus->is_live() && focus->wants_raw_keys() && focus->on_key(chr, int(unicode))) {
		return true;
	}
	// Text input events arrive with chr == SDLK_UNKNOWN.
	if (chr == SDLK_UNKNOWN) {
		if (focus && focus->wants_text() && unicode >= ' ' && unicode < 127) {
			const char s[2] = {char(unicode), 0};
			focus->on_text(s);
		}
		return true;
	}
	if (chr == SDLK_ESCAPE) {
		if (focus && focus->on_key(chr, int(unicode))) {
			return true;
		}
		if (!overlays.empty()) {
			close_overlay();
		} else {
			post([this] {
				request_cancel();
			});
		}
		return true;
	}
	if (chr == SDLK_TAB) {
		move_focus((SDL_GetModState() & SDL_KMOD_SHIFT) ? -1 : 1);
		return true;
	}
	if (focus && focus->is_live() && focus->on_key(chr, int(unicode))) {
		return true;
	}
	switch (chr) {
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
	case SDLK_SPACE:
		if (focus && focus->is_live()) {
			focus->activate();
		}
		return true;
	case SDLK_UP:
		move_focus(-1);
		return true;
	case SDLK_DOWN:
		move_focus(1);
		return true;
	default:
		break;
	}
	return true;
}

/*
 *  Shell conventions: cancel, standard footers, position, tooltips, checks.
 */

void Mui_window::request_cancel() {
	if (!overlays.empty() || !has_changes()) {
		on_cancel();
		return;
	}
	show_confirm(
			Strings::DiscardQuestion(), true,
			[this](bool discard) {
				if (discard) {
					on_cancel();
				}
			},
			Strings::Discard(), Strings::KeepEditing());
}

void Mui_window::add_standard_buttons(Mui_box& footer, Footer_kind kind, bool destructive) {
	const Mui_button::Style confirm     = destructive ? Mui_button::Style::destructive : Mui_button::Style::primary;
	auto                    cancel_with = [this] {
        post([this] {
            on_cancel();
        });
	};
	switch (kind) {
	case Footer_kind::settings: {
		auto* reset = new Mui_button("mui.btn.reset", Strings::ResetPage(), Mui_button::Style::flat, [this] {
			post([this] {
				on_reset_page();
			});
		});
		footer.insert_widget(0, std::unique_ptr<Mui_widget>(reset));
		footer.add<Mui_button>("mui.btn.cancel", Strings::Cancel(), Mui_button::Style::secondary, cancel_with);
		footer.add<Mui_button>("mui.btn.apply", Strings::Apply(), Mui_button::Style::secondary, [this] {
			post([this] {
				on_apply();
			});
		});
		footer.add<Mui_button>("mui.btn.ok", Strings::OK(), Mui_button::Style::primary, [this] {
			post([this] {
				on_apply();
				if (!apply_failed()) {
					finish();
				}
			});
		});
		break;
	}
	case Footer_kind::yes_no:
		footer.add<Mui_button>("mui.btn.no", GumpStrings::No(), Mui_button::Style::secondary, cancel_with);
		footer.add<Mui_button>("mui.btn.yes", GumpStrings::Yes(), confirm, [this] {
			post([this] {
				on_apply();
				finish();
			});
		});
		break;
	case Footer_kind::ok_cancel:
		footer.add<Mui_button>("mui.btn.cancel", Strings::Cancel(), Mui_button::Style::secondary, cancel_with);
		footer.add<Mui_button>("mui.btn.ok", Strings::OK(), confirm, [this] {
			post([this] {
				on_apply();
				finish();
			});
		});
		break;
	case Footer_kind::live: {
		// Settings that apply as they change (D1): "Reset page" at the left,
		// "Revert changes" at the right; the X and Esc close.
		auto* reset = new Mui_button("mui.btn.reset", Strings::ResetPage(), Mui_button::Style::flat, [this] {
			post([this] {
				on_reset_page();
			});
		});
		footer.insert_widget(0, std::unique_ptr<Mui_widget>(reset));
		auto* revert = footer.add<Mui_button>(
				"mui.btn.revert", message_or(0x10C4, "Revert changes"), Mui_button::Style::secondary, [this] {
					post([this] {
						on_revert();
					});
				});
		revert->help    = message_or(0x10C5, "Puts back every setting you changed since this window opened.");
		revert->enabled = can_revert();
		break;
	}
	case Footer_kind::action:
		// The X and Esc close (UI Standard): no Close button.
		ignore_unused_variable_warning(cancel_with);
		break;
	}
}

std::string Mui_window::message_or(int id, const char* english) {
	// Ids past the end of the message file read "Missing String".
	const char* text = get_text_msg(unsigned(id) - unsigned(msg_file_start));
	return text && *text && std::strcmp(text, "Missing String") != 0 ? std::string(text) : std::string(english);
}

void Mui_window::reset_position() {
	drag_dx = drag_dy = 0;
	saved_positions().clear();
	if (layer >= 0 && !need_build) {
		layout_all();
	}
}

void Mui_window::move_by(int dx, int dy) {
	drag_dx += dx;
	drag_dy += dy;
	layout_all();
	if (remember_position()) {
		saved_positions()[typeid(*this).name()] = {drag_dx, drag_dy};
	}
}

bool Mui_window::title_on_screen() const {
	return title_rect.x >= 0 && title_rect.y >= 0 && title_rect.x + title_rect.w <= layer_w
		   && title_rect.y + title_rect.h <= layer_h;
}

std::string Mui_window::tooltip_for(const Mui_widget* w) const {
	if (!w || w->help.empty()) {
		return {};
	}
	// Controls with no text of their own: icon-only buttons.
	if (const auto* b = dynamic_cast<const Mui_button*>(w)) {
		return b->text.empty() && b->has_icon ? w->help : std::string();
	}
	return {};
}

std::string Mui_window::tooltip_text() const {
	return tip_shown && hover && hover == tip_owner ? tooltip_for(hover) : std::string();
}

bool Mui_window::test_hover(const std::string& id) {
	Mui_widget* w = find(id);
	if (!w) {
		return false;
	}
	hover_pinned = true;
	hover        = w;
	tip_owner    = nullptr;    // Starts the 600 ms clock at the next frame.
	tip_shown    = false;
	hover_since  = SDL_GetTicks();
	dirty        = true;
	return true;
}

void Mui_window::paint_tooltip(Mui_painter& p) {
	const std::string tip = tooltip_text();
	if (tip.empty()) {
		return;
	}
	const auto& th  = *theme_ptr;
	const int   pad = p.px(th.metrics.gap);
	const int   w   = p.text_width(tip, Mui_font_role::small) + 2 * pad;
	const int   h   = p.line_height(Mui_font_role::small) + pad;
	TileRect    r(hover->rect.x + hover->rect.w / 2 - w / 2, hover->rect.y + hover->rect.h + p.px(4), w, h);
	r.x = std::clamp(r.x, frame_rect.x, std::max(frame_rect.x, frame_rect.x + frame_rect.w - w));
	if (r.y + h > frame_rect.y + frame_rect.h) {
		r.y = hover->rect.y - h - p.px(4);
	}
	p.fill_rect(r, th.colour(Mui_colour::panel_alt));
	p.frame_rect(r, std::max(1, p.px(1)), th.colour(Mui_colour::frame_light));
	p.text_in_idx(tip, r, Mui_font_role::small, th.colour(Mui_colour::text), th.colour(Mui_colour::panel_alt), Mui_align::centre);
}

int Mui_window::layer_pixel(bool background, int x, int y) const {
	const int handle = background ? bg_layer : layer;
	if (handle < 0 || x < 0 || y < 0 || x >= layer_w || y >= layer_h) {
		return -1;
	}
	auto* buf = static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(handle));
	return buf->get_pixel8(x, y);
}

std::string Mui_window::Standard_report::text() const {
	std::string out;
	for (const auto& p : problems) {
		out += (out.empty() ? "" : "; ") + p;
	}
	return out.empty() ? "ok" : out;
}

Mui_window::Standard_report Mui_window::check_standard() {
	Standard_report rep;
	if (!body || !footer || !close_button) {
		rep.problems.emplace_back("window not built");
		return rep;
	}
	// One X: the title bar button, and no other close icon anywhere.
	int                      closes = 0;
	std::vector<Mui_widget*> all;
	for (Mui_widget* r : roots()) {
		r->collect(all);
	}
	for (Mui_widget* w : all) {
		if (const auto* b = dynamic_cast<const Mui_button*>(w)) {
			if (b->has_icon && b->icon == Mui_icon::close) {
				closes++;
			}
		}
	}
	if (closes != 1) {
		rep.problems.push_back("expected one close X, found " + std::to_string(closes));
	}
	if (!close_button->visible || !frame_rect.has_point(close_button->rect.x, close_button->rect.y)) {
		rep.problems.emplace_back("close X is not in the title bar");
	}
	if (!title_on_screen()) {
		rep.problems.emplace_back("title bar is off the display");
	}
	// Footer order: Reset page, then No/Cancel, Apply, Yes/OK/Close; the
	// confirming button last.
	std::vector<const Mui_button*> buttons;
	for (const auto& c : footer->get_children()) {
		if (const auto* b = dynamic_cast<const Mui_button*>(c.get())) {
			buttons.push_back(b);
		}
	}
	int prev = -1;
	for (const Mui_button* b : buttons) {
		const std::string tail = b->id.substr(b->id.rfind('.') + 1);
		int               rank = -1;
		if (tail == "reset") {
			rank = 0;
		} else if (tail == "cancel" || tail == "no") {
			rank = 1;
		} else if (tail == "apply") {
			rank = 2;
		} else if (tail == "ok" || tail == "yes" || tail == "close") {
			rank = 3;
		}
		if (rank >= 0 && rank < prev) {
			rep.problems.push_back("footer button " + b->id + " is out of order");
		}
		prev = std::max(prev, rank);
	}
	for (size_t i = 0; i + 1 < buttons.size(); i++) {
		// A verb button in the danger colour (Delete) may come first; a confirming Yes/OK may not.
		const std::string tail = buttons[i]->id.substr(buttons[i]->id.rfind('.') + 1);
		if (buttons[i]->style == Mui_button::Style::primary
			|| (buttons[i]->style == Mui_button::Style::destructive && (tail == "ok" || tail == "yes"))) {
			rep.problems.push_back("confirming button " + buttons[i]->id + " is not last");
		}
	}
	if (!buttons.empty() && buttons[0]->id == "mui.btn.reset" && buttons[0]->rect.x > footer->rect.x + footer->rect.w / 2) {
		rep.problems.emplace_back("Reset page is not at the left");
	}
	// Every colour role resolves to a day-palette entry that does not cycle,
	// and every text role has a font.
	Mui_painter p(static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(layer)), *theme_ptr, scale);
	for (int c = 0; c < int(Mui_colour::count); c++) {
		if (theme_ptr->colour(Mui_colour(c)) >= 224) {
			rep.problems.push_back("colour role " + std::to_string(c) + " is not a theme colour");
		}
	}
	for (int f = 0; f < int(Mui_font_role::count); f++) {
		if (!p.font(Mui_font_role(f))) {
			rep.problems.push_back("font role " + std::to_string(f) + " has no font");
		}
	}
	return rep;
}

/*
 *  Themed questions.
 */

Mui_dialog_window::Mui_dialog_window(std::string text_, Kind kind_)
		: Mui_window(kind_ == Kind::number ? Strings::HowMany() : Strings::Confirm()), text(std::move(text_)), kind(kind_) {}

bool Mui_dialog_window::ask(const std::string& text, int timeout) {
	Mui_dialog_window dlg(text, timeout >= 0 ? Kind::countdown : Kind::yes_no);
	dlg.timeout    = std::max(0, timeout);
	dlg.start_time = SDL_GetTicks();
	if (!Game_window::get_instance()->get_gump_man()->do_modal_gump(&dlg, Mouse::hand)) {
		return false;
	}
	return dlg.answer;
}

bool Mui_dialog_window::ask_number(int minv, int maxv, int step, int defval, bool can_escape, int& value) {
	Mui_dialog_window dlg(std::string(), Kind::number);
	dlg.minv       = minv;
	dlg.maxv       = std::max(minv, maxv);
	dlg.step       = std::max(1, step);
	dlg.value      = std::clamp(defval, dlg.minv, dlg.maxv);
	dlg.can_escape = can_escape;
	const bool ok  = Game_window::get_instance()->get_gump_man()->do_modal_gump(&dlg, Mouse::hand) && dlg.answer;
	value          = dlg.value;
	return ok;
}

std::string Mui_dialog_window::countdown_text() const {
	// As Countdown_gump: the question, then the whole seconds left.
	// The question, then "Reverting in N s" with the whole seconds left.
	const int   left = std::max(0, timeout * 1000 - int(SDL_GetTicks() - start_time));
	std::string tail = message_or(0x10C7, "Reverting in %d s");
	const auto  at   = tail.find("%d");
	if (at != std::string::npos) {
		tail.replace(at, 2, std::to_string((left + 999) / 1000));
	}
	return text + " " + tail;
}

void Mui_dialog_window::build(Mui_box& body) {
	body.gap = 10;
	if (kind == Kind::number) {
		auto* field   = body.add<Mui_number_field>("dialog.number", minv, maxv, step, value, [this](int v) {
            value = v;
        });
		field->fill_w = true;
		return;
	}
	auto* label
			= body.add<Mui_label>(kind == Kind::countdown ? countdown_text() : text, Mui_font_role::body, Mui_colour::text, true);
	label->id = "dialog.text";
}

void Mui_dialog_window::build_footer(Mui_box& footer) {
	if (kind == Kind::number) {
		if (can_escape) {
			add_standard_buttons(footer, Footer_kind::ok_cancel);
		} else {
			// Nothing to cancel: only OK.
			footer.add<Mui_button>("mui.btn.ok", Strings::OK(), Mui_button::Style::primary, [this] {
				post([this] {
					answer_with(true);
				});
			});
		}
		return;
	}
	add_standard_buttons(footer, Footer_kind::yes_no);
}

void Mui_dialog_window::on_apply() {
	// The confirming button (Yes, OK).
	answer_with(true);
}

void Mui_dialog_window::answer_with(bool yes) {
	if (kind == Kind::number) {
		if (auto* f = dynamic_cast<Mui_number_field*>(find("dialog.number"))) {
			value = f->value;
		}
	}
	answer = yes;
	finish();
}

void Mui_dialog_window::on_cancel() {
	if (kind == Kind::number && !can_escape) {
		return;
	}
	answer_with(false);
}

bool Mui_dialog_window::run() {
	if (kind == Kind::countdown && !is_done()) {
		const int left = timeout * 1000 - int(SDL_GetTicks() - start_time);
		if (left <= 0) {
			answer_with(false);
		} else if (left / 1000 != shown_left) {
			shown_left = left / 1000;
			if (auto* label = dynamic_cast<Mui_label*>(find("dialog.text"))) {
				label->text = countdown_text();
				relayout();
			}
		}
	}
	return Mui_window::run();
}

bool Mui_dialog_window::key_down(SDL_Keycode chr, SDL_Keycode unicode) {
	if (kind != Kind::number) {
		if (chr == SDLK_Y) {
			post([this] {
				answer_with(true);
			});
			return true;
		}
		if (chr == SDLK_N) {
			post([this] {
				answer_with(false);
			});
			return true;
		}
		// Enter answers Yes, as in the classic box, unless No has the focus.
		const Mui_widget* f = get_focus();
		if ((chr == SDLK_RETURN || chr == SDLK_KP_ENTER) && !(f && f->id == "mui.btn.no")) {
			post([this] {
				answer_with(true);
			});
			return true;
		}
	} else if (chr == SDLK_RETURN || chr == SDLK_KP_ENTER) {
		// Commit digits typed into the field, then answer OK.
		if (Mui_widget* f = find("dialog.number")) {
			f->on_key(chr, int(unicode));
		}
		post([this] {
			answer_with(true);
		});
		return true;
	}
	return Mui_window::key_down(chr, unicode);
}
