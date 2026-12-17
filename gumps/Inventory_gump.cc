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
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "Inventory_gump.h"

#include "Configuration.h"
#include "Controller.h"
#include "Gump_manager.h"
#include "Gump_skin.h"
#include "Mui_font.h"
#include "Mui_router.h"
#include "Mui_widgets.h"
#include "Mui_window.h"
#include "Valuables_purse.h"
#include "actors.h"
#include "cheat.h"
#include "contain.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "ignore_unused_variable_warning.h"
#include "imagewin/imagewin.h"
#include "items.h"
#include "mouse.h"
#include "npcdollinf.h"
#include "paths.h"
#include "shapeid.h"
#include "shapeinf.h"
#include "ucmachine.h"
#include "weaponinf.h"

#ifdef __GNUC__
#	pragma GCC diagnostic push
#	pragma GCC diagnostic ignored "-Wold-style-cast"
#	pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#	if !defined(__llvm__) && !defined(__clang__)
#		pragma GCC diagnostic ignored "-Wuseless-cast"
#	endif
#endif    // __GNUC__
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_timer.h>
#ifdef __GNUC__
#	pragma GCC diagnostic pop
#endif    // __GNUC__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>

namespace {
	// The sidebar tree's width, reference pixels (it grows to its longest label).
	constexpr float side_min = 220;
	constexpr float side_max = 360;
	// An action's list of targets.
	constexpr float popup_w   = 220;
	constexpr int   popup_max = 9;

	std::string msg(unsigned id, const char* fallback);

	// The open nodes and selection of the tree per Group by, kept for the session.
	Mui_tree_state g_tree_state[3];

	std::string group_label(Inv_group g) {
		switch (g) {
		case Inv_group::item:
			return msg(0x1069, "Item");
		case Inv_group::container:
			return msg(0x106A, "Container");
		default:
			return msg(0x1068, "Companion");
		}
	}

	Mui_tree_node to_tree_node(const Inv_node& n) {
		Mui_tree_node t;
		t.id    = n.id;
		t.label = n.label;
		t.count = n.count;
		for (const Inv_node& c : n.children) {
			t.children.push_back(to_tree_node(c));
		}
		return t;
	}

	void signature(const std::vector<Inv_node>& nodes, std::string& out) {
		for (const Inv_node& n : nodes) {
			out += n.id + '\t' + n.label + '\t' + std::to_string(n.count) + '{';
			signature(n.children, out);
			out += '}';
		}
	}

	// Where the position of the window is kept for the session.
	bool g_have_position = false;
	int  g_pos_x         = 0;
	int  g_pos_y         = 0;

	std::string msg(unsigned id, const char* fallback) {
		// Ids past the end of the message file read "Missing String": use the English.
		const char* text = get_text_msg(id - msg_file_start);
		return text && *text && std::strcmp(text, "Missing String") != 0 ? text : fallback;
	}

	// The text of a row's name cell: the valuables purse reads "Purse (36)", its total.
	std::string row_label(const Inv_row& row) {
		if (!row.purse) {
			return row.name;
		}
		std::string text = msg(0x1160, "%s (%d)");
		if (const auto at = text.find("%s"); at != std::string::npos) {
			text.replace(at, 2, row.name);
		}
		if (const auto at = text.find("%d"); at != std::string::npos) {
			text.replace(at, 2, std::to_string(row.total));
		}
		return text;
	}

	std::string weight_text(int tenths) {
		char buf[32];
		snprintf(buf, sizeof(buf), "%d.%d", tenths / 10, tenths % 10);
		return buf;
	}

	std::string member_name(const Actor* a) {
		if (!a) {
			return std::string();
		}
		std::string n = a->get_npc_name();
		return n.empty() ? a->get_name() : n;
	}

	std::string fail_text(Inv_fail why) {
		switch (why) {
		case Inv_fail::too_heavy:
			return msg(0xE70, "Too heavy to carry.");
		case Inv_fail::no_room:
			return msg(0xE71, "No room there.");
		case Inv_fail::out_of_range:
			return msg(0xE72, "Out of reach.");
		case Inv_fail::not_wearable:
			return msg(0xE73, "It cannot be worn.");
		case Inv_fail::slot_busy:
			return msg(0xE74, "Its slot is taken.");
		case Inv_fail::already_ready:
			return msg(0xE75, "Already readied.");
		case Inv_fail::not_allowed:
			return msg(0xE76, "It cannot go there.");
		case Inv_fail::cannot_act:
			return msg(0xE77, "You cannot act now.");
		case Inv_fail::not_found:
			return msg(0xE78, "Item not found.");
		default:
			return std::string();
		}
	}

	// The Modern theme for the screens when the menu style is classic.
	std::shared_ptr<const Mui_theme> screen_theme() {
		auto theme = Gump_theme::current();
		return theme ? theme : Gump_theme::modern();
	}

	// The portrait of a party member: the head of its paperdoll, else nothing.
	ShapeID portrait_of(Actor* a) {
		const Paperdoll_npc* npcinfo = a->get_info().get_npc_paperdoll();
		if (!npcinfo) {
			npcinfo = ShapeID::get_info(a->get_sexed_coloured_shape()).get_npc_paperdoll();
		}
		if (!npcinfo) {
			npcinfo = ShapeID::get_info(a->get_shape_real()).get_npc_paperdoll_safe(a->get_type_flag(Actor::tf_sex));
		}
		if (!npcinfo) {
			return ShapeID(-1, 0, SF_PAPERDOL_VGA);
		}
		return ShapeID(npcinfo->get_head_shape(), npcinfo->get_head_frame(), SF_PAPERDOL_VGA);
	}

	bool is_equipment(Inv_tab tab) {
		return tab == Inv_tab::weapons || tab == Inv_tab::armour || tab == Inv_tab::ammo;
	}

	// A row's line in the Where column.
	std::string where_text(const Inv_row& row) {
		if (row.nearby) {
			return row.parent ? row.parent->get_name() : std::string();
		}
		if (row.slot >= 0) {
			return msg(0xE64, "readied");
		}
		if (row.depth == 0 || !row.parent) {
			return msg(0xE65, "carried");
		}
		std::string out = row.parent->get_name();
		if (row.depth >= 2) {
			if (Game_object* up = row.parent->get_owner(); up && !up->as_actor()) {
				out += " > " + up->get_name();
			}
		}
		return out;
	}
}    // namespace

/*
 *  The widget that takes the presses on the screen's own controls.
 */

Inv_hit_widget::Inv_hit_widget(Inventory_gump* owner) : Gump_widget(owner, -1, 0, 0), gump(owner) {}

bool Inv_hit_widget::mouse_down(int mx, int my, MouseButton button) {
	if (button != MouseButton::Left) {
		return false;
	}
	const Inventory_gump::Hit hit = gump->hit_at(mx, my);
	if (hit.kind == Inventory_gump::Kind::none) {
		return false;
	}
	kind = static_cast<int>(hit.kind);
	arg  = hit.arg;
	return true;
}

bool Inv_hit_widget::mouse_up(int mx, int my, MouseButton button) {
	if (button != MouseButton::Left) {
		return false;
	}
	const Inventory_gump::Hit hit = gump->hit_at(mx, my);
	// A release on the same control is a click.
	if (hit.kind == Inventory_gump::Kind::tree && kind == static_cast<int>(hit.kind)) {
		gump->queue_tree_click(mx, my);    // The tree finds the row and the +/- box itself.
	} else if (static_cast<int>(hit.kind) == kind && hit.arg == arg && kind != 0) {
		gump->queue(hit);
	}
	kind = 0;
	arg  = 0;
	return true;
}

bool Inv_hit_widget::mouse_drag(int mx, int my) {
	ignore_unused_variable_warning(mx, my);
	return true;
}

/*
 *  Create the screen. (initx, inity) < 0: the last place, else the centre.
 */

Inventory_gump::Inventory_gump(int initx, int inity) : Gump(nullptr, initx, inity, -1) {
	handles_kbd = true;
	hit_widget_ = new Inv_hit_widget(this);
	if (g_have_position && initx < 0 && inity < 0) {
		x = g_pos_x;
		y = g_pos_y;
	} else if (initx < 0 || inity < 0) {
		set_pos();
	}
	// config/gameplay/inventory_group_by (Options: Menus & Conversations) is the first grouping.
	std::string group;
	config->value("config/gameplay/inventory_group_by", group, "companion");
	group_ = Inv_groups::from_key(group);
	// config/gameplay/inventory_nearby_radius: tiles around a member where containers on the ground are listed
	// under Container > Nearby; 0 turns the list off.
	int radius = 6;
	config->value("config/gameplay/inventory_nearby_radius", radius, 6);
	model_.set_nearby_radius(std::clamp(radius, 0, 20));
	refresh();
	const std::string sel = g_tree_state[static_cast<int>(group_)].get_selected();
	apply_node(sel.empty() ? std::string("all") : sel);
}

Inventory_gump::~Inventory_gump() {
	remember_position();
	delete hit_widget_;
}

bool Inventory_gump::remembered_position(int& px, int& py) {
	px = g_pos_x;
	py = g_pos_y;
	return g_have_position;
}

void Inventory_gump::remember_position() const {
	g_have_position = true;
	g_pos_x         = x;
	g_pos_y         = y;
}

/*
 *  Geometry. The window has the standard frame of every themed window
 *  (Mui_window::frame_layout): the title bar with the search box and the X,
 *  then the filter row (Group by, Sort) below it on the left, the tree on the
 *  left and the list on the right, and the party strip at the bottom. It is
 *  laid out in skin pixels, which are display pixels, so its title bar is
 *  the same to the pixel as the Quest Journal's; the game coordinates of the
 *  engine (drags, drops, clicks) are mapped through the skin.
 */

float Inventory_gump::game_scale() const {
	Image_window* iwin = gwin->get_win();
	const float   f    = iwin->get_ui_scale_factor(Image_window::UiLayerGumps);
	const float   s    = Mui_theme::ui_scale(iwin->get_display_width(), iwin->get_display_height(), Mui::menu_scale());
	return std::max(0.2f, f > 0.0f ? s / f : s);
}

void Inventory_gump::display_size(int& w, int& h) const {
	Image_window* iwin = gwin->get_win();
	const float   s    = Mui_theme::ui_scale(iwin->get_display_width(), iwin->get_display_height(), Mui::menu_scale());
	Mui_window::main_size(iwin->get_display_width(), iwin->get_display_height(), s, w, h);
}

TileRect Inventory_gump::get_rect() const {
	Image_window* iwin = gwin->get_win();
	const float   f    = iwin->get_ui_scale_factor(Image_window::UiLayerGumps);
	int           dw;
	int           dh;
	display_size(dw, dh);
	// Rounded up, so the gump's layer holds the whole window (laid out at its exact size).
	const float k = f > 0.0f ? f : 1.0f;
	return TileRect(x, y, std::max(1, int(std::ceil(float(dw) / k))), std::max(1, int(std::ceil(float(dh) / k))));
}

TileRect Inventory_gump::get_dirty() {
	return get_rect();
}

bool Inventory_gump::has_point(int sx, int sy) const {
	return get_rect().has_point(sx, sy);
}

bool Inventory_gump::to_skin_pt(int mx, int my, int& sx, int& sy) const {
	if (!skin || last_ks_ <= 0) {
		return false;
	}
	const TileRect r = skin->to_skin(TileRect(mx, my, 1, 1));
	sx               = r.x;
	sy               = r.y;
	return true;
}

TileRect Inventory_gump::to_game(const TileRect& r) const {
	if (!skin || last_ks_ <= 0 || r.w <= 0 || r.h <= 0) {
		return TileRect(0, 0, 0, 0);
	}
	return skin->to_game(r);
}

bool Inventory_gump::lay(Lay& out) const {
	if (!skin || last_ks_ <= 0) {
		return false;
	}
	const Mui_theme& th = skin->theme();
	const auto&      m  = th.metrics;
	const float      s  = last_ks_;
	auto             px = [s](float ref) {
        return ref <= 0 ? 0 : std::max(1, int(std::lround(ref * s)));
	};
	auto line = [&](Mui_font_role role) {
		const Mui_text_font* f
				= Mui_fonts::get().pick(th.font(role).face, int(std::lround(float(th.font(role).px) * s * Mui_theme::text_mul())));
		return f ? f->height() : px(16);
	};
	Lay& L = out;
	L.s    = s;
	// The window at the main window size, exactly (the game rectangle is rounded up to game pixels).
	int dw;
	int dh;
	display_size(dw, dh);
	const TileRect at = skin->to_skin(get_rect());
	L.fr  = Mui_window::frame_layout(th, s, TileRect(at.x, at.y, std::min(dw, at.w), std::min(dh, at.h)), Mui_window::search_w_ref);
	L.gap = px(m.gap);
	L.ch  = px(m.control_h);
	L.lab_h                    = line(Mui_font_role::small);
	L.row_h                    = px(m.control_h);
	L.strip_h                  = L.ch + 2 * L.gap;
	const Mui_frame_rects& fr  = L.fr;
	const int              pad = fr.pad;
	// The body below the title bar, inset as a Mui_window's body (its box pads by 4).
	const int top = fr.title.y + fr.title.h;
	L.page        = TileRect(fr.inner.x + pad, top + pad, fr.inner.w - 2 * pad, fr.inner.y + fr.inner.h - top - 2 * pad);
	const TileRect body(L.page.x + px(4), L.page.y + px(4), L.page.w - 2 * px(4), L.page.h - 2 * px(4));
	// The filter row: a small label over each dropdown, as the Journal's Region and Sort.
	L.group_label     = TileRect(body.x, body.y, px(220), L.lab_h);
	L.group           = TileRect(body.x, body.y + L.lab_h + px(2), px(220), L.ch);
	L.sort_label      = TileRect(L.group.x + L.group.w + px(12), body.y, px(180), L.lab_h);
	L.sort            = TileRect(L.sort_label.x, L.group.y, px(180), L.ch);
	L.fr.filters      = TileRect(body.x, body.y, L.sort.x + L.sort.w - body.x, L.group.y + L.group.h - body.y);
	const int content = L.group.y + L.group.h + px(10);
	// The party strip at the bottom.
	const int party_h = px(56);
	L.party           = TileRect(body.x, body.y + body.h - party_h, body.w, party_h);
	const int bottom  = L.party.y - px(8);
	// The tree at the left, as wide as its longest label.
	const int side_w = std::min(px(side_w_), body.w / 2);
	L.side           = TileRect(body.x, content, side_w, std::max(0, bottom - content));
	const int lx     = body.x + side_w + pad;
	L.list           = TileRect(lx, content, body.x + body.w - lx, std::max(0, bottom - content));
	L.heading        = TileRect(L.list.x + px(4), L.list.y, L.list.w - px(8), line(Mui_font_role::heading));
	L.cols           = TileRect(L.list.x, L.heading.y + L.heading.h + px(6), L.list.w, L.lab_h);
	L.rows           = TileRect(L.list.x, L.cols.y + L.cols.h + px(4), L.list.w - px(10), 0);
	L.rows.h         = std::max(0, L.list.y + L.list.h - L.rows.y);
	// The columns, from the right: where, who, weight, quantity; the name takes the rest.
	L.w_where   = px(140);
	L.w_who     = px(110);
	L.w_wt      = px(56);
	L.w_qty     = px(48);
	L.col_where = L.rows.x + L.rows.w - L.w_where;
	L.col_who   = L.col_where - L.w_who;
	L.col_wt    = L.col_who - L.w_wt;
	L.col_qty   = L.col_wt - L.w_qty;
	L.col_icon  = L.rows.x + px(4);
	L.col_item  = L.rows.x + px(36);
	return true;
}

bool Inventory_gump::frame_metrics(Mui_frame_rects& out) const {
	Lay L;
	if (!lay(L)) {
		return false;
	}
	out = L.fr;
	return true;
}

TileRect Inventory_gump::close_rect() const {
	Lay L;
	return lay(L) ? L.fr.close : TileRect(0, 0, 0, 0);
}

TileRect Inventory_gump::search_rect() const {
	Lay L;
	return lay(L) ? L.fr.search : TileRect(0, 0, 0, 0);
}

TileRect Inventory_gump::group_rect() const {
	Lay L;
	return lay(L) ? L.group : TileRect(0, 0, 0, 0);
}

// The entries of the Group by and Sort lists, under their dropdowns.
TileRect Inventory_gump::group_entry_rect(int index) const {
	Lay L;
	if (!lay(L)) {
		return TileRect(0, 0, 0, 0);
	}
	return TileRect(L.group.x, L.group.y + L.group.h + 2 + index * L.ch, L.group.w, L.ch);
}

TileRect Inventory_gump::sort_entry_rect(int index) const {
	Lay L;
	if (!lay(L)) {
		return TileRect(0, 0, 0, 0);
	}
	return TileRect(L.sort.x, L.sort.y + L.sort.h + 2 + index * L.ch, L.sort.w, L.ch);
}

// The tree's part of the sidebar.
TileRect Inventory_gump::side_rect() const {
	Lay L;
	return lay(L) ? L.side : TileRect(0, 0, 0, 0);
}

TileRect Inventory_gump::sort_rect() const {
	Lay L;
	return lay(L) ? L.sort : TileRect(0, 0, 0, 0);
}

TileRect Inventory_gump::rows_rect() const {
	Lay L;
	return lay(L) ? L.rows : TileRect(0, 0, 0, 0);
}

int Inventory_gump::rows_fit() const {
	Lay L;
	if (!lay(L) || L.row_h <= 0) {
		return 8;
	}
	return std::max(1, (L.rows.h - L.strip_h) / L.row_h);
}

int Inventory_gump::tab_count(Inv_tab tab) const {
	const int i = static_cast<int>(tab);
	return i >= 0 && i < Inv_categories::tab_count ? counts_[size_t(i)] : 0;
}

/*
 *  The rows in view, from the first, and the strip under the selected one.
 */

std::vector<Inventory_gump::Vis_row> Inventory_gump::visible_rows() const {
	std::vector<Vis_row> out;
	Lay                  L;
	if (!lay(L)) {
		return out;
	}
	const int sel    = selected_index();
	int       cy     = L.rows.y;
	const int bottom = L.rows.y + L.rows.h;
	for (int i = top_; i < int(view_.size()); i++) {
		if (cy + L.row_h > bottom) {
			break;
		}
		Vis_row vr;
		vr.row   = view_[size_t(i)];
		vr.index = i;
		vr.rect  = TileRect(L.rows.x, cy, L.rows.w, L.row_h);
		vr.strip = TileRect(0, 0, 0, 0);
		cy += L.row_h;
		if (i == sel) {
			if (cy + L.strip_h <= bottom) {
				vr.strip = TileRect(L.rows.x, cy, L.rows.w, L.strip_h);
			}
			cy += L.strip_h;
		}
		out.push_back(vr);
	}
	return out;
}

const Inv_row* Inventory_gump::row_at(int mx, int my, int* index) const {
	int sx;
	int sy;
	if (!to_skin_pt(mx, my, sx, sy)) {
		return nullptr;
	}
	for (const Vis_row& vr : visible_rows()) {
		if (vr.rect.has_point(sx, sy)) {
			if (index) {
				*index = vr.index;
			}
			return vr.row;
		}
	}
	return nullptr;
}

TileRect Inventory_gump::action_rect(Action action, const TileRect& strip) const {
	Lay L;
	if (!lay(L)) {
		return TileRect(0, 0, 0, 0);
	}
	constexpr static float widths[] = {100, 76, 84, 56, 60, 68};
	const int              n        = static_cast<int>(action);
	int                    cx       = L.col_item;
	for (int i = 0; i < n; i++) {
		cx += int(std::lround(widths[i] * L.s)) + L.gap;
	}
	return TileRect(cx, strip.y + (strip.h - L.ch) / 2, int(std::lround(widths[n] * L.s)), L.ch);
}

std::vector<TileRect> Inventory_gump::portrait_rects() const {
	std::vector<TileRect> out;
	Lay                   L;
	const int             n = int(model_.members().size());
	if (n <= 0 || !lay(L)) {
		return out;
	}
	const int face = L.party.h - 2 * L.gap;
	const int slot = n <= 4 ? L.party.w / 4 : L.party.w / n;
	for (int i = 0; i < n; i++) {
		const int sx = L.party.x + slot * i;
		const int fx = n <= 4 ? sx + L.gap / 2 : sx + (slot - std::min(face, slot - 4)) / 2;
		const int fw = n <= 4 ? face : std::min(face, slot - 4);
		out.emplace_back(fx, L.party.y + L.gap, fw, fw);
	}
	return out;
}

int Inventory_gump::member_at(int mx, int my) const {
	int       sx;
	int       sy;
	Lay       L;
	const int n = int(model_.members().size());
	if (n <= 0 || !to_skin_pt(mx, my, sx, sy) || !lay(L)) {
		return -1;
	}
	// The whole slot takes a drop, not just the face.
	const int slot = n <= 4 ? L.party.w / 4 : L.party.w / n;
	for (int i = 0; i < n; i++) {
		if (TileRect(L.party.x + slot * i, L.party.y, slot, L.party.h).has_point(sx, sy)) {
			return i;
		}
	}
	return -1;
}

int Inventory_gump::popup_visible() const {
	Lay L;
	if (!lay(L) || L.ch <= 0) {
		return std::min(popup_max, int(popup_entries_.size()));
	}
	// As many as fit in the window between the title bar and the frame.
	const int room = std::max(1, (L.fr.inner.h - L.fr.title.h) / L.ch - 2);
	return std::min({popup_max, room, int(popup_entries_.size())});
}

TileRect Inventory_gump::popup_rect() const {
	Lay L;
	if (!lay(L)) {
		return TileRect(0, 0, 0, 0);
	}
	const int h  = popup_visible() * L.ch + 2 * L.gap / 2;
	const int w  = int(std::lround(popup_w * L.s));
	int       px = L.col_item;
	int       py = L.rows.y;
	for (const Vis_row& vr : visible_rows()) {
		if (vr.strip.w > 0 && vr.row->obj == selected()) {
			const TileRect btn = action_rect(popup_, vr.strip);
			px                 = btn.x;
			py                 = btn.y + btn.h + 2;
			if (py + h > L.fr.inner.y + L.fr.inner.h) {
				py = btn.y - h - 2;
			}
			break;
		}
	}
	px = std::min(px, L.fr.inner.x + L.fr.inner.w - w - L.gap);
	py = std::max(L.fr.title.y + L.fr.title.h, py);
	return TileRect(px, py, w, h);
}

TileRect Inventory_gump::popup_entry_rect(int index) const {
	Lay L;
	if (!lay(L)) {
		return TileRect(0, 0, 0, 0);
	}
	const TileRect pr = popup_rect();
	return TileRect(pr.x + L.gap / 2, pr.y + L.gap / 2 + (index - popup_top_) * L.ch, pr.w - L.gap, L.ch);
}

/*
 *  What is under a point. An open list (Group by, Sort or an action's
 *  targets) takes every press while it is open: inside it picks an entry,
 *  anywhere else it only closes the list, so nothing under it is reached.
 */

Inventory_gump::Hit Inventory_gump::hit_at(int mx, int my) const {
	int sx;
	int sy;
	if (!to_skin_pt(mx, my, sx, sy)) {
		return {};
	}
	if (group_open_) {
		for (int i = 0; i < 3; i++) {
			if (group_entry_rect(i).has_point(sx, sy)) {
				return {Kind::group_entry, i};
			}
		}
		return {Kind::group, -1};    // Anywhere else closes the list.
	}
	if (sort_open_) {
		for (int i = 0; i < 4; i++) {
			if (sort_entry_rect(i).has_point(sx, sy)) {
				return {Kind::sort_entry, i};
			}
		}
		return {Kind::sort, -1};
	}
	if (popup_open()) {
		const int shown = popup_visible();
		for (int i = popup_top_; i < popup_top_ + shown && i < int(popup_entries_.size()); i++) {
			if (popup_entry_rect(i).has_point(sx, sy)) {
				return {Kind::popup, i};
			}
		}
		// Inside, between entries, stays open; outside closes it, except on
		// the button that opened it (which closes it itself).
		if (!popup_rect().has_point(sx, sy)) {
			const Inv_row* sel = row_of_selection();
			for (const Vis_row& vr : visible_rows()) {
				if (sel && vr.strip.w > 0 && vr.row == sel && action_rect(popup_, vr.strip).has_point(sx, sy)) {
					return {Kind::action, static_cast<int>(popup_)};
				}
			}
			return {Kind::popup, -2};
		}
		return {Kind::popup, -1};
	}
	if (close_rect().has_point(sx, sy)) {
		return {Kind::close, 0};
	}
	if (search_rect().has_point(sx, sy)) {
		return {Kind::search, 0};
	}
	if (group_rect().has_point(sx, sy)) {
		return {Kind::group, 0};
	}
	if (sort_rect().has_point(sx, sy)) {
		return {Kind::sort, 0};
	}
	// A row of the tree (the empty part of the sidebar drags the window).
	if (side_rect().has_point(sx, sy) && tree_ && tree_->rect.has_point(sx, sy)) {
		return {Kind::tree, 0};
	}
	const Inv_row* sel = row_of_selection();
	if (sel) {
		for (const Vis_row& vr : visible_rows()) {
			if (vr.strip.w > 0 && vr.row == sel) {
				for (int a = 0; a < static_cast<int>(Action::count_); a++) {
					if (action_rect(Action(a), vr.strip).has_point(sx, sy) && action_enabled(Action(a), *sel)) {
						return {Kind::action, a};
					}
				}
			}
		}
	}
	const int member = member_at(mx, my);
	if (member >= 0) {
		return {Kind::portrait, member};
	}
	return {};
}

bool Inventory_gump::hit_centre(Hit hit, int& gx, int& gy) const {
	TileRect r(0, 0, 0, 0);
	switch (hit.kind) {
	case Kind::close:
		r = close_rect();
		break;
	case Kind::search:
		r = search_rect();
		break;
	case Kind::group:
		r = group_rect();
		break;
	case Kind::group_entry:
		if (group_open_ && hit.arg >= 0 && hit.arg < 3) {
			r = group_entry_rect(hit.arg);
		}
		break;
	case Kind::sort:
		r = sort_rect();
		break;
	case Kind::sort_entry:
		if (sort_open_ && hit.arg >= 0 && hit.arg < 4) {
			r = sort_entry_rect(hit.arg);
		}
		break;
	case Kind::tab:
		// A tab is the category's node of the tree (Group by Item).
		return hit.arg == 0 ? tree_centre("all", false, gx, gy)
							: tree_centre(std::string("t") + Inv_categories::key(Inv_tab(hit.arg)), false, gx, gy);
	case Kind::action:
		for (const Vis_row& vr : visible_rows()) {
			if (vr.strip.w > 0 && vr.row->obj == selected()) {
				r = action_rect(Action(hit.arg), vr.strip);
			}
		}
		break;
	case Kind::popup:
		if (popup_open() && hit.arg >= popup_top_ && hit.arg < popup_top_ + popup_visible()) {
			r = popup_entry_rect(hit.arg);
		}
		break;
	case Kind::portrait: {
		const auto rects = portrait_rects();
		if (hit.arg >= 0 && hit.arg < int(rects.size())) {
			r = rects[size_t(hit.arg)];
		}
		break;
	}
	default:
		break;
	}
	if (r.w <= 0 || r.h <= 0) {
		return false;
	}
	// The centre in skin pixels, then the game point that maps into it.
	const TileRect g = to_game(TileRect(r.x + r.w / 2, r.y + r.h / 2, 1, 1));
	gx               = g.x;
	gy               = g.y;
	return g.w > 0;
}

bool Inventory_gump::row_centre(const Game_object* obj, int& gx, int& gy) const {
	for (const Vis_row& vr : visible_rows()) {
		if (vr.row->obj == obj) {
			const TileRect g = to_game(TileRect(vr.rect.x + vr.rect.w / 3, vr.rect.y + vr.rect.h / 2, 1, 1));
			gx               = g.x;
			gy               = g.y;
			return g.w > 0;
		}
	}
	return false;
}

bool Inventory_gump::portrait_centre(const Actor* member, int& gx, int& gy) const {
	for (int i = 0; i < int(model_.members().size()); i++) {
		if (model_.members()[size_t(i)].actor == member) {
			return hit_centre({Kind::portrait, i}, gx, gy);
		}
	}
	return false;
}

/*
 *  The model: the party's items, filtered and sorted.
 */

void Inventory_gump::refresh() {
	model_.collect();
	Inv_filter filter;
	filter.member_npc   = member_npc_;
	filter.tab          = tab_;
	filter.search       = search_;
	filter.carried_only = carried_only_;
	filter.subgroup     = subgroup_;
	filter.nearby       = nearby_only_;
	if (const auto bag = bag_filter_.lock()) {
		filter.bag = bag->as_container();
	}
	view_ = model_.view(filter, sort_, descending_);
	rebuild_tree();
	// The tab counts follow the other filters.
	for (int i = 0; i < Inv_categories::tab_count; i++) {
		counts_[size_t(i)] = model_.count(filter, Inv_tab(i));
	}
	if (selected_.expired() || selected_index() < 0) {
		// Keep a selection only while it is among the rows.
		if (!selected_.expired() && selected_index() < 0) {
			selected_.reset();
		}
	}
	const int last = std::max(0, int(view_.size()) - 1);
	top_           = std::clamp(top_, 0, last);
	if (!status_.empty() && SDL_GetTicks() > status_until_) {
		status_.clear();
	}
}

/*
 *  The sidebar tree. It is rebuilt when what it shows changed (items moved,
 *  the search, the grouping); its open nodes and selection are kept for the
 *  session per grouping. The window widens to its longest label.
 */

void Inventory_gump::rebuild_tree() {
	Inv_filter base;
	base.search                       = search_;
	const std::vector<Inv_node> nodes = model_.tree(
			group_, base, msg(0x1079, "Everything"), msg(0x107A, "Carried, not in a bag"), msg(0x1080, "Nearby"),
			msg(0x1081, "%s (%d tiles)"));
	std::string sig = std::to_string(static_cast<int>(group_)) + '|';
	signature(nodes, sig);
	if (tree_ && sig == tree_sig_) {
		return;
	}
	tree_sig_ = sig;
	std::vector<Mui_tree_node> tnodes;
	tnodes.reserve(nodes.size());
	for (const Inv_node& n : nodes) {
		tnodes.push_back(to_tree_node(n));
	}
	Mui_tree_state& saved = g_tree_state[static_cast<int>(group_)];
	tree_                 = std::make_unique<Mui_tree>("inv.tree", std::move(tnodes), [this](const std::string& id) {
        pending_node_ = id;
    });
	tree_->state          = saved;
	tree_->state.set_selected(node_);
	tree_->on_toggle = [this] {
		g_tree_state[static_cast<int>(group_)] = tree_->state;
		gwin->set_all_dirty();
	};
	// The width: the longest label at its depth with its box, count and
	// padding, as Mui_tree lays a row out, in reference pixels.
	const auto    theme = screen_theme();
	Image_window* iwin  = gwin->get_win();
	const float   s     = Mui_theme::ui_scale(iwin->get_display_width(), iwin->get_display_height(), Mui::menu_scale());
	float         need  = side_min;
	if (theme && s > 0) {
		const auto&          m    = theme->metrics;
		const Mui_text_font* body = Mui_fonts::get().pick(
				theme->font(Mui_font_role::body).face,
				int(std::lround(theme->font(Mui_font_role::body).px * s * Mui_theme::text_mul())));
		const Mui_text_font* small = Mui_fonts::get().pick(
				theme->font(Mui_font_role::small).face,
				int(std::lround(theme->font(Mui_font_role::small).px * s * Mui_theme::text_mul())));
		const float                                            row  = m.control_h;
		const float                                            ind  = m.indent * 0.75f;
		const float                                            box  = float(Mui_tree::box_size(int(std::lround(row * s)))) / s;
		const float                                            pad  = std::max(2.0f / s, ind / 4);
		std::function<void(const std::vector<Inv_node>&, int)> walk = [&](const std::vector<Inv_node>& list, int depth) {
			for (const Inv_node& n : list) {
				const float lw = body ? float(body->width(n.label)) / s : 0;
				const float cw = small ? float(small->width(std::to_string(n.count))) / s : 0;
				need           = std::max(need, 4 * pad + float(depth) * ind + box + lw + cw + 6 + 14);
				walk(n.children, depth + 1);
			}
		};
		walk(nodes, 0);
	}
	const float w = std::min(side_max, std::ceil(need));
	if (w > side_w_) {
		// Only grows while the window is open, so it does not jump about.
		side_w_ = w;
		gwin->set_all_dirty();
	}
}

void Inventory_gump::apply_node(const std::string& id) {
	Inv_filter f;
	if (!model_.node_filter(id, f)) {
		return;
	}
	node_         = id;
	member_npc_   = f.member_npc;
	tab_          = f.tab;
	subgroup_     = f.subgroup;
	nearby_only_  = f.nearby;
	carried_only_ = f.carried_only;
	if (f.bag) {
		bag_filter_ = f.bag->weak_from_this();
	} else {
		bag_filter_.reset();
	}
	top_ = 0;
	close_popup();
	g_tree_state[static_cast<int>(group_)].set_selected(id);
	refresh();
	if (tree_) {
		tree_->state.set_selected(id);
	}
	gwin->set_all_dirty();
}

// Show a filter that was set some other way as the matching node, if there is one.
void Inventory_gump::sync_tree(const std::string& id) {
	if (!tree_) {
		return;
	}
	if (tree_->has_node(id)) {
		node_ = id;
		tree_->reveal(id);
		tree_->state.set_selected(id);
	} else {
		node_.clear();
		tree_->state.set_selected(std::string());
	}
	g_tree_state[static_cast<int>(group_)] = tree_->state;
}

bool Inventory_gump::select_node(const std::string& id) {
	refresh();
	if (!tree_ || !tree_->has_node(id)) {
		return false;
	}
	tree_->reveal(id);
	g_tree_state[static_cast<int>(group_)] = tree_->state;
	apply_node(id);
	return true;
}

void Inventory_gump::set_group(Inv_group group) {
	group_open_ = false;
	if (group == group_) {
		return;
	}
	group_       = group;
	tree_scroll_ = 0;
	tree_.reset();
	refresh();
	const std::string sel = g_tree_state[static_cast<int>(group_)].get_selected();
	apply_node(sel.empty() || !tree_ || !tree_->has_node(sel) ? std::string("all") : sel);
}

std::string Inventory_gump::node_label() const {
	if (node_.empty() || !tree_) {
		return Inv_categories::label(tab_);
	}
	// The path of the node: "Shamino > Backpack > Bag".
	std::string                                                                out;
	std::function<bool(const std::vector<Mui_tree_node>&, const std::string&)> find
			= [&](const std::vector<Mui_tree_node>& list, const std::string& path) {
				  for (const Mui_tree_node& n : list) {
					  const std::string here = path.empty() ? n.label : path + " > " + n.label;
					  if (n.id == node_) {
						  out = here;
						  return true;
					  }
					  if (find(n.children, here)) {
						  return true;
					  }
				  }
				  return false;
			  };
	find(tree_->get_nodes(), std::string());
	return out;
}

// Game coordinates to the skin pixels the tree is laid out in.
bool Inventory_gump::to_tree(int mx, int my, int& tx, int& ty) const {
	if (!tree_ || !skin || last_ks_ <= 0) {
		return false;
	}
	const TileRect r = skin->to_skin(TileRect(mx, my, 1, 1));
	tx               = r.x;
	ty               = r.y;
	return true;
}

bool Inventory_gump::tree_centre(const std::string& id, bool box, int& gx, int& gy) const {
	TileRect r;
	if (!tree_ || !skin || last_ks_ <= 0 || !tree_->has_node(id)) {
		return false;
	}
	if (!const_cast<Mui_tree*>(tree_.get())->find_part(tree_->id + "." + id + (box ? ".box" : ""), r)) {
		return false;
	}
	const TileRect area = side_rect();
	if (r.y < area.y || r.y + r.h > area.y + area.h) {
		return false;    // Scrolled out of the sidebar.
	}
	const TileRect g = skin->to_game(r);
	gx               = g.x + g.w / 2;
	gy               = g.y + g.h / 2;
	return true;
}

void Inventory_gump::queue_tree_click(int mx, int my) {
	tree_clicks_.emplace_back(mx, my);
}

bool Inventory_gump::labels_fit(std::string& why) const {
	const auto theme = screen_theme();
	if (!tree_ || !theme || last_ks_ <= 0 || last_tree_w_ <= 0) {
		why = "not painted yet";
		return false;
	}
	// As Mui_tree lays a row out, with the painter the skin used.
	const float          ks   = last_ks_;
	const auto&          m    = theme->metrics;
	const Mui_text_font* body = Mui_fonts::get().pick(
			theme->font(Mui_font_role::body).face,
			int(std::lround(theme->font(Mui_font_role::body).px * ks * Mui_theme::text_mul())));
	const Mui_text_font* small = Mui_fonts::get().pick(
			theme->font(Mui_font_role::small).face,
			int(std::lround(theme->font(Mui_font_role::small).px * ks * Mui_theme::text_mul())));
	auto px = [&](float ref) {
		return ref <= 0 ? 0 : std::max(1, int(std::lround(ref * ks)));
	};
	const int                                                   row  = px(m.control_h);
	const int                                                   ind  = px(m.indent * 0.75f);
	const int                                                   box  = Mui_tree::box_size(row);
	const int                                                   pad  = std::max(2, ind / 4);
	bool                                                        ok   = true;
	std::function<void(const std::vector<Mui_tree_node>&, int)> walk = [&](const std::vector<Mui_tree_node>& list, int depth) {
		for (const Mui_tree_node& n : list) {
			if (!ok) {
				return;
			}
			const int lw   = body ? body->width(n.label) : 0;
			const int cw   = n.count >= 0 && small ? small->width(std::to_string(n.count)) + pad : 0;
			const int need = pad + depth * ind + box + pad + lw + pad + cw;
			if (need > last_tree_w_) {
				ok  = false;
				why = "tree label \"" + n.label + "\" needs " + std::to_string(need) + " of " + std::to_string(last_tree_w_);
			}
			walk(n.children, depth + 1);
		}
	};
	walk(tree_->get_nodes(), 0);
	if (!ok) {
		return false;
	}
	// The Group by dropdown: its value in the body face, as Mui_dropdown lays it out.
	Lay L;
	if (!lay(L)) {
		why = "not painted yet";
		return false;
	}
	const int dpad = px(m.unit * 1.5f);
	for (int g = 0; g < 3 && body; g++) {
		const int need  = body->width(group_label(Inv_group(g)));
		const int avail = L.group.w - 2 * dpad - L.group.h / 2;
		if (need > avail) {
			why = "Group by value \"" + group_label(Inv_group(g)) + "\" needs " + std::to_string(need) + " of "
				  + std::to_string(avail);
			return false;
		}
	}
	return true;
}

int Inventory_gump::selected_index() const {
	const auto sel = selected_.lock();
	if (!sel) {
		return -1;
	}
	for (int i = 0; i < int(view_.size()); i++) {
		if (view_[size_t(i)]->obj == sel.get()) {
			return i;
		}
	}
	return -1;
}

Game_object* Inventory_gump::selected() const {
	const auto sel = selected_.lock();
	return sel.get();
}

const Inv_row* Inventory_gump::row_of_selection() const {
	const int i = selected_index();
	return i >= 0 ? view_[size_t(i)] : nullptr;
}

void Inventory_gump::select(Game_object* obj) {
	if (obj) {
		selected_ = obj->weak_from_this();
		refresh();
		ensure_visible();
	} else {
		selected_.reset();
	}
	close_popup();
	gwin->set_all_dirty();
}

// Scroll so the selected row and its action strip are in the window.
void Inventory_gump::ensure_visible() {
	const int sel = selected_index();
	if (sel < 0) {
		return;
	}
	const int fit = rows_fit();
	if (sel < top_) {
		top_ = sel;
	} else if (sel >= top_ + fit) {
		top_ = sel - fit + 1;
	}
	top_ = std::max(0, top_);
}

void Inventory_gump::move_selection(int delta) {
	if (view_.empty()) {
		return;
	}
	const int cur  = selected_index();
	const int next = cur < 0 ? (delta > 0 ? 0 : int(view_.size()) - 1) : std::clamp(cur + delta, 0, int(view_.size()) - 1);
	select(view_[size_t(next)]->obj);
}

// The node that shows exactly the filter now, or none.
static std::string node_for(
		int member, const Game_object* bag, Inv_tab tab, bool carried, const std::string& subgroup = std::string()) {
	const int set = (member >= 0) + (bag != nullptr) + (tab != Inv_tab::all) + carried;
	if (set == 0) {
		return "all";
	}
	if (set > 1) {
		return std::string();
	}
	if (member >= 0) {
		return Inv_model::member_node_id(member);
	}
	if (bag) {
		return Inv_model::bag_node_id(bag);
	}
	if (carried) {
		return "carried";
	}
	return Inv_model::subgroup_node_id(tab, subgroup);
}

void Inventory_gump::set_tab(Inv_tab tab) {
	tab_ = tab;
	subgroup_.clear();
	nearby_only_ = false;
	top_         = 0;
	close_popup();
	refresh();
	sync_tree(node_for(member_npc_, get_bag_filter(), tab_, carried_only_, subgroup_));
	gwin->set_all_dirty();
}

void Inventory_gump::set_member(int npc) {
	member_npc_ = npc;
	top_        = 0;
	close_popup();
	refresh();
	sync_tree(node_for(member_npc_, get_bag_filter(), tab_, carried_only_, subgroup_));
	gwin->set_all_dirty();
}

void Inventory_gump::set_sort(Inv_sort sort, bool descending) {
	sort_       = sort;
	descending_ = descending;
	refresh();
	gwin->set_all_dirty();
}

void Inventory_gump::set_search(const std::string& text) {
	search_ = text;
	top_    = 0;
	refresh();
	gwin->set_all_dirty();
}

void Inventory_gump::set_bag_filter(Container_game_object* bag) {
	if (bag) {
		bag_filter_ = bag->weak_from_this();
	} else {
		bag_filter_.reset();
	}
	top_ = 0;
	refresh();
	sync_tree(node_for(member_npc_, get_bag_filter(), tab_, carried_only_, subgroup_));
	gwin->set_all_dirty();
}

void Inventory_gump::set_status(const std::string& text) {
	status_       = text;
	status_until_ = SDL_GetTicks() + 4000;
	gwin->set_all_dirty();
}

/*
 *  Actions.
 */

bool Inventory_gump::action_enabled(Action action, const Inv_row& row) const {
	if (row.nearby) {
		// Items in a container on the ground are only listed; Show opens that container the way the game does.
		return action == Action::show;
	}
	switch (action) {
	case Action::ready:
		// Tools held in the hand (a torch, a fishing rod) are readied as weapons are.
		return !row.is_bag && row.slot < 0
			   && (is_equipment(row.tab)
				   || (row.tab == Inv_tab::tools
					   && (row.obj->get_info().has_weapon_info() || row.obj->get_info().has_light_info())));
	case Action::give:
		return model_.members().size() > 1;
	case Action::put_in:
		return !targets_for(Action::put_in).empty();
	default:
		return true;
	}
}

// What the Enter key does for a row: ready equipment, else use it.
bool Inventory_gump::main_action(const Inv_row& row, Action& which) const {
	which = row.nearby ? Action::show : action_enabled(Action::ready, row) ? Action::ready : Action::use;
	return true;
}

std::vector<Inventory_gump::Popup_entry> Inventory_gump::targets_for(Action action) const {
	std::vector<Popup_entry> out;
	const Inv_row*           row = row_of_selection();
	if (!row) {
		return out;
	}
	auto add_member = [&](const Inv_member& m) {
		Popup_entry e;
		e.member = m.actor;
		e.label  = member_name(m.actor);
		out.push_back(e);
	};
	if (action == Action::ready) {
		for (const Inv_member& m : model_.members()) {
			if (m.actor == row->member) {
				add_member(m);
			}
		}
		for (const Inv_member& m : model_.members()) {
			if (m.actor != row->member) {
				add_member(m);
			}
		}
	} else if (action == Action::give) {
		for (const Inv_member& m : model_.members()) {
			if (m.actor != row->member) {
				add_member(m);
			}
		}
	} else if (action == Action::put_in) {
		// Bags of the party, the holder's first; never the item itself, the bag
		// it is in or a bag inside it.
		auto usable = [&](const Inv_row& b) {
			if (!b.is_bag || b.obj == row->obj || b.obj == row->parent) {
				return false;
			}
			for (Game_object* up = b.obj->get_owner(); up; up = up->get_owner()) {
				if (up == row->obj) {
					return false;
				}
			}
			return true;
		};
		for (int pass = 0; pass < 2; pass++) {
			for (const Inv_row& b : model_.rows()) {
				if (!b.nearby && usable(b) && (b.member == row->member) == (pass == 0)) {
					Popup_entry e;
					e.bag   = b.obj->as_container();
					e.label = b.name + " (" + member_name(b.member) + ")";
					out.push_back(e);
				}
			}
		}
	}
	return out;
}

void Inventory_gump::open_popup(Action action) {
	popup_entries_ = targets_for(action);
	if (popup_entries_.empty()) {
		popup_ = Action::count_;
		set_status(action == Action::give ? msg(0xE79, "No one to give it to.") : msg(0xE7A, "Nowhere to put it."));
		return;
	}
	popup_     = action;
	popup_top_ = 0;
	popup_sel_ = 0;
	gwin->set_all_dirty();
}

void Inventory_gump::close_popup() {
	if (popup_ != Action::count_) {
		popup_ = Action::count_;
		popup_entries_.clear();
		gwin->set_all_dirty();
	}
}

Inv_result Inventory_gump::run_action(Action action, const Popup_entry* entry, int quantity) {
	refresh();
	const Inv_row* row = row_of_selection();
	if (!row) {
		return Inv_result{false, Inv_fail::not_found};
	}
	if (row->nearby && action != Action::show) {
		return Inv_result{false, Inv_fail::not_allowed};
	}
	Game_object*             obj    = row->obj;
	const Game_object_shared keep   = obj->shared_from_this();
	const int                have   = row->quantity;
	Actor*                   holder = row->member;
	Container_game_object*   parent = row->parent;
	if (action == Action::show) {
		if (row->nearby) {
			// The container on the ground, through its own activation (its usecode: locks, ownership).
			Game_object* top = parent ? parent->get_outermost() : nullptr;
			if (!top || !top->as_container() || !gwin->main_actor_can_act()) {
				return Inv_result{false, Inv_fail::cannot_act};
			}
			gwin->get_usecode()->init_conversation();
			top->activate(1);
			return Inv_result{true, Inv_fail::none};
		}
		if (parent && parent->as_actor()) {
			parent->as_actor()->show_inventory();
		} else if (parent) {
			parent->show_gump();
		}
		return Inv_result{true, Inv_fail::none};
	}
	if (action == Action::use) {
		const Inv_result res = model_.use(obj);
		return res;
	}
	// A stack may be split: ask how many, as dropping one does.
	if (quantity < 0 && have > 1 && (action == Action::give || action == Action::put_in || action == Action::drop)) {
		bool      escaped = false;
		const int q       = gumpman->prompt_for_number(0, have, 1, have, nullptr, &escaped);
		if (escaped || q <= 0) {
			return Inv_result{false, Inv_fail::none};
		}
		quantity = q >= have ? 0 : q;
	} else if (quantity < 0) {
		quantity = 0;
	}
	Inv_result res;
	switch (action) {
	case Action::ready:
		res = model_.ready(obj, entry ? entry->member : holder);
		break;
	case Action::give:
		res = entry && entry->member ? model_.give(obj, entry->member, quantity) : Inv_result{false, Inv_fail::not_allowed};
		break;
	case Action::put_in:
		res = entry && entry->bag ? model_.put_in(obj, entry->bag, quantity) : Inv_result{false, Inv_fail::not_allowed};
		break;
	case Action::drop:
		res = model_.drop(obj, quantity);
		break;
	default:
		break;
	}
	return res;
}

Inv_result Inventory_gump::perform(Action action, int to, int quantity) {
	std::vector<Popup_entry> entries;
	const Popup_entry*       entry = nullptr;
	if (to >= 0) {
		entries = targets_for(action);
		if (to >= int(entries.size())) {
			return Inv_result{false, Inv_fail::not_allowed};
		}
		entry = &entries[size_t(to)];
	}
	close_popup();
	const std::weak_ptr<char> life = model_.life();
	const Inv_result          res  = run_action(action, entry, quantity);
	if (life.expired()) {
		// The action closed this screen (Show on an item of the bag the
		// modern view already shows, or usecode): this gump is gone.
		return res;
	}
	refresh();
	ensure_visible();
	if (!res.ok && res.reason != Inv_fail::none) {
		set_status(fail_text(res.reason));
	}
	gwin->set_all_dirty();
	return res;
}

/*
 *  A click on one of the controls.
 */

void Inventory_gump::queue(Hit hit) {
	pending_.push_back(hit);
}

void Inventory_gump::apply(Hit hit) {
	switch (hit.kind) {
	case Kind::close:
		want_close_ = true;
		break;
	case Kind::search:
		search_focus_ = !search_focus_;
		focus_        = Focus::search;
		close_popup();
		break;
	case Kind::member: {
		// Cycle: everyone, then each member in turn.
		const auto& members = model_.members();
		int         next    = -1;
		if (member_npc_ < 0) {
			next = members.empty() ? -1 : members.front().npc;
		} else {
			for (size_t i = 0; i < members.size(); i++) {
				if (members[i].npc == member_npc_) {
					next = i + 1 < members.size() ? members[i + 1].npc : -1;
					break;
				}
			}
		}
		set_member(next);
		break;
	}
	case Kind::sort:
		sort_open_  = hit.arg >= 0 && !sort_open_;
		group_open_ = false;
		close_popup();
		break;
	case Kind::tab:
		set_tab(Inv_tab(hit.arg));
		break;
	case Kind::group:
		// The button opens or closes the list; a press outside the open list (-1) closes it.
		group_open_ = hit.arg >= 0 && !group_open_;
		sort_open_  = false;
		close_popup();
		break;
	case Kind::group_entry:
		set_group(Inv_group(std::clamp(hit.arg, 0, 2)));
		break;
	case Kind::sort_entry: {
		// The same key again reverses it.
		constexpr static Inv_sort keys[] = {Inv_sort::name, Inv_sort::weight, Inv_sort::who, Inv_sort::quantity};
		const Inv_sort            key    = keys[std::clamp(hit.arg, 0, 3)];
		sort_open_                       = false;
		set_sort(key, key == sort_ ? !descending_ : false);
		break;
	}
	case Kind::action: {
		const Action action = Action(hit.arg);
		if (popup_ == action) {
			close_popup();
		} else if (action == Action::ready || action == Action::give || action == Action::put_in) {
			close_popup();
			open_popup(action);
		} else {
			perform(action);
		}
		break;
	}
	case Kind::popup:
		if (hit.arg >= 0 && popup_open()) {
			const Action action = popup_;
			perform(action, hit.arg);
		} else if (hit.arg == -2) {
			close_popup();    // A press outside the list.
		}
		break;
	case Kind::portrait:
		if (hit.arg >= 0 && hit.arg < int(model_.members().size())) {
			const int npc = model_.members()[size_t(hit.arg)].npc;
			set_member(member_npc_ == npc ? -1 : npc);
		}
		break;
	default:
		break;
	}
	gwin->set_all_dirty();
}

/*
 *  The gump layer is drawn scaled about its centre, so the window's place on
 *  the display is its centre mapped to the display, plus or minus half its
 *  scaled size. Keep that inside the display (as Gump_manager::add_gump
 *  does for a new gump) when the menu size or the display changes.
 */
bool Inventory_gump::display_offset(int& dx, int& dy) const {
	Image_window* iwin = gwin->get_win();
	const float   f    = iwin->get_ui_scale_factor(Image_window::UiLayerGumps);
	// With the frame round the panel (Gump_skin draws it outside the rect).
	TileRect r = get_rect();
	r.enlarge(4);
	int csx;
	int csy;
	iwin->game_to_screen(r.x + r.w / 2, r.y + r.h / 2, false, csx, csy);
	const float dw    = float(r.w) * f;
	const float dh    = float(r.h) * f;
	const float dispw = float(iwin->get_display_width());
	const float disph = float(iwin->get_display_height());
	auto        fit   = [](float c, float size, float limit) {
        if (size >= limit) {
            return limit / 2.0f;
        }
        return std::clamp(c, size / 2.0f, limit - size / 2.0f);
	};
	const float ncx = fit(float(csx), dw, dispw);
	const float ncy = fit(float(csy), dh, disph);
	dx              = 0;
	dy              = 0;
	if (int(ncx) == csx && int(ncy) == csy) {
		return false;
	}
	int ngx;
	int ngy;
	int ogx;
	int ogy;
	iwin->screen_to_game(int(ncx), int(ncy), false, ngx, ngy);
	iwin->screen_to_game(csx, csy, false, ogx, ogy);
	dx = ngx - ogx;
	dy = ngy - ogy;
	return dx != 0 || dy != 0;
}

bool Inventory_gump::on_display() const {
	int dx;
	int dy;
	return !display_offset(dx, dy);
}

void Inventory_gump::keep_on_screen() {
	int dx;
	int dy;
	if (display_offset(dx, dy)) {
		set_pos(x + dx, y + dy);
		gwin->set_all_dirty();
	}
}

void Inventory_gump::update_gump() {
	if (gwin->get_dragging_gump() != this) {
		keep_on_screen();
	}
	const size_t before = view_.size();
	refresh();
	if (before != view_.size()) {
		gwin->set_all_dirty();
	}
	if (!pending_.empty()) {
		const std::vector<Hit> todo = std::move(pending_);
		pending_.clear();
		const std::weak_ptr<char> life = model_.life();
		for (const Hit& h : todo) {
			apply(h);
			if (life.expired()) {
				return;    // An action closed this screen.
			}
		}
	}
	if (!tree_clicks_.empty()) {
		const auto clicks = std::move(tree_clicks_);
		tree_clicks_.clear();
		for (const auto& [mx, my] : clicks) {
			int tx;
			int ty;
			if (tree_ && to_tree(mx, my, tx, ty)) {
				group_open_ = false;
				sort_open_  = false;
				tree_->on_mouse_down(tx, ty, 1);
				tree_->on_mouse_up(tx, ty, 1, true);
				g_tree_state[static_cast<int>(group_)] = tree_->state;
				gwin->set_all_dirty();
			}
		}
	}
	if (!pending_node_.empty()) {
		const std::string id = std::move(pending_node_);
		pending_node_.clear();
		apply_node(id);
	}
	if (want_close_) {
		want_close_ = false;
		close();
	}
}

/*
 *  Objects: a row is the real item.
 */

Game_object* Inventory_gump::find_object(int mx, int my) {
	refresh();
	// An open list takes every press (hit_at): nothing under it is picked up.
	if (popup_open() || group_list_open()) {
		return nullptr;
	}
	const Inv_row* row = row_at(mx, my);
	if (!row || row->nearby) {
		// Nothing is taken out of a container on the ground by dragging it from here.
		return nullptr;
	}
	owner_member_ = row->member;
	return row->obj;
}

void Inventory_gump::object_pressed(Game_object* obj) {
	select(obj);
}

Game_object* Inventory_gump::get_owner() {
	if (owner_member_) {
		return owner_member_;
	}
	return gwin->get_main_actor();
}

Container_game_object* Inventory_gump::find_actor(int mx, int my) {
	refresh();
	const int m = member_at(mx, my);
	if (m >= 0 && m < int(model_.members().size())) {
		return model_.members()[size_t(m)].actor;
	}
	if (const Inv_row* row = row_at(mx, my); row && row->member) {
		return row->member;
	}
	// Never null: the engine asks for the owner of any point of a drop.
	if (owner_member_) {
		return owner_member_;
	}
	return gwin->get_main_actor();
}

// Where an item is drawn: in its row's icon cell, else mid-panel.
void Inventory_gump::get_shape_location(const Game_object* obj, int& ox, int& oy) const {
	for (const Vis_row& vr : visible_rows()) {
		if (vr.row->obj == obj) {
			const TileRect cell = to_game(TileRect(vr.rect.x, vr.rect.y, vr.rect.h, vr.rect.h));
			if (cell.w > 0) {
				ox = cell.x + cell.w / 2;
				oy = cell.y + cell.h / 2;
				return;
			}
		}
	}
	const TileRect p = get_rect();
	ox               = p.x + p.w / 2;
	oy               = p.y + p.h / 2;
}

TileRect Inventory_gump::get_shape_rect(const Game_object* obj) const {
	const Shape_frame* frame = obj->get_shape();
	if (!frame) {
		return TileRect(0, 0, 0, 0);
	}
	int ox;
	int oy;
	get_shape_location(obj, ox, oy);
	return TileRect(ox - frame->get_xleft(), oy - frame->get_yabove(), frame->get_width(), frame->get_height());
}

/*
 *  The item is taken out of whoever holds it when a drag starts; remember
 *  where it was so a refused drop puts it back.
 */

void Inventory_gump::remove(Game_object* obj) {
	Container_game_object* parent = obj->get_owner();
	if (parent) {
		origin_parent_ = parent->weak_from_this();
		origin_slot_   = parent->find_readied(obj);
		parent->remove(obj);
	}
	gwin->set_all_dirty();
}

/*
 *  A drop on the panel: a portrait gives the item to that member, a bag row
 *  puts it in the bag (or onto a matching stack), through the same
 *  Actor::add and Game_object::drop that dropping on a classic gump uses.
 *  mx == -2 is the engine putting a refused item back where it came from.
 */

bool Inventory_gump::add(Game_object* obj, int mx, int my, int sx, int sy, bool dont_check, bool combine) {
	ignore_unused_variable_warning(sx, sy);
	if (mx == -2 && my == -2) {
		const auto parent_shared = origin_parent_.lock();
		auto*      parent        = parent_shared ? parent_shared->as_container() : nullptr;
		if (!parent) {
			return false;
		}
		Actor* who = parent->as_actor();
		if (origin_slot_ >= 0 && who && who->add_readied(obj, origin_slot_, false, true, true)) {
			gwin->set_all_dirty();
			return true;
		}
		const bool done = parent->add(obj, dont_check);
		gwin->set_all_dirty();
		return done;
	}
	refresh();
	Actor* avatar    = gwin->get_main_actor();
	auto   reachable = [&](Actor* member) {
        return cheat.in_hack_mover() || member == avatar || Fast_pathfinder_client::is_grabable(avatar, member);
	};
	const int slot = member_at(mx, my);
	if (slot >= 0 && slot < int(model_.members().size())) {
		Actor* member = model_.members()[size_t(slot)].actor;
		if (!reachable(member)) {
			Mouse::mouse()->flash_shape(Mouse::outofrange);
			return false;
		}
		const bool done = Valuables_purse::store(member, obj, combine) || member->add(obj, dont_check, combine);
		gwin->set_all_dirty();
		return done;
	}
	if (const Inv_row* row = row_at(mx, my)) {
		Game_object* onto = row->obj;
		if (onto && onto != obj && !row->nearby && reachable(row->member)) {
			const bool done = onto->drop(obj);
			gwin->set_all_dirty();
			return done;
		}
	}
	return false;
}

/*
 *  Input.
 */

Gump_widget* Inventory_gump::forward_mouse_down(int mx, int my, MouseButton button) {
	return hit_widget_ && hit_widget_->mouse_down(mx, my, button) ? hit_widget_ : nullptr;
}

bool Inventory_gump::mousewheel_up(int mx, int my) {
	int sx = -1;
	int sy = -1;
	to_skin_pt(mx, my, sx, sy);
	if (group_list_open()) {
		// The lists show all their entries: the wheel does nothing under them.
	} else if (popup_open()) {
		popup_top_ = std::max(0, popup_top_ - 1);
	} else if (side_rect().has_point(sx, sy)) {
		tree_scroll_ = std::max(0, tree_scroll_ - std::max(8, int(24 * last_ks_)));
	} else {
		top_ = std::max(0, top_ - 1);
	}
	gwin->set_all_dirty();
	return true;
}

bool Inventory_gump::mousewheel_down(int mx, int my) {
	int sx = -1;
	int sy = -1;
	to_skin_pt(mx, my, sx, sy);
	if (group_list_open()) {
	} else if (popup_open()) {
		popup_top_ = std::min(std::max(0, int(popup_entries_.size()) - popup_visible()), popup_top_ + 1);
	} else if (side_rect().has_point(sx, sy)) {
		tree_scroll_ += std::max(8, int(24 * last_ks_));    // Clamped when painted.
	} else {
		top_ = std::min(std::max(0, int(view_.size()) - 1), top_ + 1);
	}
	gwin->set_all_dirty();
	return true;
}

const char* Inventory_gump::focus_name(Focus f) {
	switch (f) {
	case Focus::search:
		return "search";
	case Focus::group:
		return "group";
	case Focus::sort:
		return "sort";
	case Focus::tree:
		return "tree";
	case Focus::close:
		return "close";
	default:
		return "list";
	}
}

std::vector<std::pair<std::string, TileRect>> Inventory_gump::focus_rects() const {
	std::vector<std::pair<std::string, TileRect>> out;
	Lay                                           L;
	if (!lay(L)) {
		return out;
	}
	out.emplace_back("inv.search", L.fr.search);
	out.emplace_back("inv.group", L.group);
	out.emplace_back("inv.sort", L.sort);
	out.emplace_back("mui.close", L.fr.close);
	for (const Vis_row& vr : visible_rows()) {
		out.emplace_back("inv.row", vr.rect);
		if (vr.strip.w > 0) {
			for (int a = 0; a < static_cast<int>(Action::count_); a++) {
				out.emplace_back("inv.action", action_rect(Action(a), vr.strip));
			}
		}
	}
	for (const TileRect& r : portrait_rects()) {
		out.emplace_back("inv.portrait", r);
	}
	return out;
}

// Tab order: the search box, Group by, Sort, the tree, the list, the X (as a Mui_window's title bar then body).
void Inventory_gump::move_focus(int dir) {
	constexpr static Focus order[] = {Focus::search, Focus::group, Focus::sort, Focus::tree, Focus::list, Focus::close};
	constexpr int          n       = int(std::size(order));
	int                    at      = 0;
	for (int i = 0; i < n; i++) {
		if (order[i] == focus_) {
			at = i;
		}
	}
	focus_        = order[(at + dir + n) % n];
	search_focus_ = false;
	group_open_   = false;
	sort_open_    = false;
	close_popup();
	gwin->set_all_dirty();
}

// Enter (a controller's confirm) on the focused control.
void Inventory_gump::activate_focus() {
	switch (focus_) {
	case Focus::search:
		search_focus_ = true;
		break;
	case Focus::group:
		group_open_ = true;
		list_sel_   = static_cast<int>(group_);
		break;
	case Focus::sort: {
		sort_open_ = true;
		list_sel_  = sort_ == Inv_sort::name ? 0 : sort_ == Inv_sort::weight ? 1 : sort_ == Inv_sort::who ? 2 : 3;
		break;
	}
	case Focus::close:
		want_close_ = true;
		break;
	case Focus::tree:
		if (tree_ && !tree_->state.get_selected().empty()) {
			tree_->on_key(SDLK_RIGHT, 0);    // Open the node.
			g_tree_state[static_cast<int>(group_)] = tree_->state;
		}
		break;
	default: {
		const Inv_row* row = row_of_selection();
		Action         which;
		if (row && main_action(*row, which)) {
			perform(which);
		}
		break;
	}
	}
	gwin->set_all_dirty();
}

bool Inventory_gump::key_down_event(SDL_Keycode chr, SDL_Keycode unicode) {
	const SDL_Keymod mods = SDL_GetModState();
	if ((mods & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0) {
		if (chr == SDLK_F && (mods & SDL_KMOD_CTRL)) {
			focus_        = Focus::search;
			search_focus_ = true;
			gwin->set_all_dirty();
			return true;
		}
		return false;
	}
	// Tab and Shift+Tab move between the controls, whatever is open.
	if (chr == SDLK_TAB) {
		move_focus((mods & SDL_KMOD_SHIFT) ? -1 : 1);
		return true;
	}
	if (search_focus_) {
		if (chr == SDLK_ESCAPE || chr == SDLK_RETURN || chr == SDLK_KP_ENTER) {
			if (chr == SDLK_ESCAPE && !search_.empty()) {
				set_search(std::string());
			}
			search_focus_ = false;
			gwin->set_all_dirty();
			return true;
		}
		if (chr == SDLK_BACKSPACE) {
			if (!search_.empty()) {
				std::string text = search_;
				text.pop_back();
				set_search(text);
			}
			return true;
		}
		if (unicode >= 32 && unicode < 256 && unicode != 127) {
			set_search(search_ + char(unicode));
			return true;
		}
	}
	// An open list: Up and Down choose, Enter picks, Esc closes it.
	if (group_open_ || sort_open_ || popup_open()) {
		const int n  = group_open_ ? 3 : sort_open_ ? 4 : int(popup_entries_.size());
		int&      at = popup_open() && !group_open_ && !sort_open_ ? popup_sel_ : list_sel_;
		switch (chr) {
		case SDLK_UP:
		case SDLK_DOWN:
			at = std::clamp(at + (chr == SDLK_UP ? -1 : 1), 0, std::max(0, n - 1));
			if (&at == &popup_sel_) {
				// Keep the chosen entry in the list's window.
				const int shown = popup_visible();
				popup_top_      = std::clamp(popup_top_, std::max(0, at - shown + 1), at);
			}
			gwin->set_all_dirty();
			return true;
		case SDLK_RETURN:
		case SDLK_KP_ENTER:
		case SDLK_SPACE:
			if (group_open_) {
				apply({Kind::group_entry, at});
			} else if (sort_open_) {
				apply({Kind::sort_entry, at});
			} else {
				apply({Kind::popup, at});
			}
			return true;
		case SDLK_ESCAPE:
			group_open_ = false;
			sort_open_  = false;
			close_popup();
			gwin->set_all_dirty();
			return true;
		default:
			return true;    // The list keeps the keys while it is open.
		}
	}
	// Shift is for walking: leave those keys to the game.
	if (mods & SDL_KMOD_SHIFT) {
		return false;
	}
	if (chr == SDLK_ESCAPE) {
		want_close_ = true;
		return true;
	}
	if (chr == SDLK_RETURN || chr == SDLK_KP_ENTER || (chr == SDLK_SPACE && focus_ != Focus::list)) {
		activate_focus();
		return true;
	}
	if (focus_ == Focus::tree && tree_) {
		if (chr == SDLK_UP || chr == SDLK_DOWN || chr == SDLK_LEFT || chr == SDLK_RIGHT || chr == SDLK_HOME || chr == SDLK_END) {
			if (tree_->state.get_selected().empty()) {
				tree_->state.set_selected("all");
			}
			tree_->on_key(chr, 0);
			g_tree_state[static_cast<int>(group_)] = tree_->state;
			if (!pending_node_.empty()) {
				const std::string id = std::move(pending_node_);
				pending_node_.clear();
				apply_node(id);
			}
			gwin->set_all_dirty();
			return true;
		}
		return false;
	}
	if (focus_ == Focus::group || focus_ == Focus::sort) {
		if (chr == SDLK_DOWN) {
			activate_focus();
			return true;
		}
		if (chr == SDLK_LEFT || chr == SDLK_RIGHT) {
			move_focus(chr == SDLK_LEFT ? -1 : 1);
			return true;
		}
	}
	switch (chr) {
	case SDLK_UP:
		focus_ = Focus::list;
		move_selection(-1);
		return true;
	case SDLK_DOWN:
		focus_ = Focus::list;
		move_selection(1);
		return true;
	case SDLK_PAGEUP:
		move_selection(-rows_fit());
		return true;
	case SDLK_PAGEDOWN:
		move_selection(rows_fit());
		return true;
	case SDLK_HOME:
		if (!view_.empty()) {
			select(view_.front()->obj);
		}
		return true;
	case SDLK_END:
		if (!view_.empty()) {
			select(view_.back()->obj);
		}
		return true;
	case SDLK_LEFT:
	case SDLK_RIGHT:
		// The previous or next row of the tree.
		if (tree_) {
			if (node_.empty()) {
				tree_->state.set_selected("all");
			}
			tree_->on_key(chr == SDLK_RIGHT ? SDLK_DOWN : SDLK_UP, 0);
			if (!pending_node_.empty()) {
				const std::string id = std::move(pending_node_);
				pending_node_.clear();
				apply_node(id);
			}
		}
		return true;
	default:
		break;
	}
	return false;
}

/*
 *  Gamepad (Controller part 2). Same moves as the keyboard, plus pick up and
 *  put down on X and the action list on Y, so a drag needs no mouse.
 */

std::string Inventory_gump::pad_held_name() const {
	const auto obj = held_;
	if (!obj) {
		return {};
	}
	for (const Inv_row& r : model_.rows()) {
		if (r.obj == obj.get()) {
			return r.name;
		}
	}
	return "?";
}

std::string Inventory_gump::pad_pick_name() const {
	static const char* const names[] = {"ready", "give", "put_in", "use", "drop", "show"};
	return pad_pick_ == Action::count_ ? std::string() : names[static_cast<int>(pad_pick_)];
}

void Inventory_gump::pad_hold_status() {
	std::string to;
	if (held_to_ >= 0 && held_to_ < int(model_.members().size())) {
		to = member_name(model_.members()[size_t(held_to_)].actor);
	}
	std::string text = Controller::with_glyphs(
			msg(0xFF3, "Holding: choose a place, %1 puts it down, %2 cancels"), {Pad_button::X, Pad_button::B});
	const std::string name = pad_held_name();
	const auto        at   = text.find(':');
	if (at != std::string::npos && !name.empty()) {
		text.insert(at, " " + name);
	}
	if (!to.empty()) {
		text += " > " + to;
	}
	set_status(text);
}

// X again: put the held item on the chosen party member, or on the selected
// row (a bag takes it in, an item puts it where that item is).
void Inventory_gump::pad_put_down() {
	const Game_object_shared obj = held_;
	if (!obj) {
		return;
	}
	refresh();
	Inv_result res{false, Inv_fail::not_found};
	if (held_to_ >= 0 && held_to_ < int(model_.members().size())) {
		res = model_.give(obj.get(), model_.members()[size_t(held_to_)].actor, 0);
	} else if (const Inv_row* row = row_of_selection()) {
		if (row->obj == obj.get()) {
			held_.reset();    // Put down where it is.
			held_to_ = -1;
			set_status(std::string());
			gwin->set_all_dirty();
			return;
		}
		if (row->is_bag) {
			res = model_.put_in(obj.get(), row->obj->as_container(), 0);
		} else if (row->parent && row->parent->as_actor()) {
			res = model_.give(obj.get(), row->parent->as_actor(), 0);
		} else if (row->parent) {
			res = model_.put_in(obj.get(), row->parent, 0);
		}
	}
	refresh();
	ensure_visible();
	if (res.ok) {
		held_.reset();
		held_to_ = -1;
		set_status(std::string());
	} else {
		set_status(fail_text(res.reason));    // Still holding it: try another place.
	}
	gwin->set_all_dirty();
}

bool Inventory_gump::pad_action(Pad_logic::Win_action a) {
	using Pad_logic::Win_action;
	const bool lists = popup_open() || group_list_open();
	switch (a) {
	case Win_action::up:
	case Win_action::down:
	case Win_action::left:
	case Win_action::right: {
		const bool horizontal = a == Win_action::left || a == Win_action::right;
		if (held_ && !lists && !search_focus_) {
			if (horizontal) {
				// While holding: Left and Right choose a party member.
				const int n = int(model_.members().size());
				held_to_    = std::clamp(held_to_ + (a == Win_action::left ? -1 : 1), -1, n - 1);
				pad_hold_status();
				gwin->set_all_dirty();
				return true;
			}
			held_to_ = -1;    // Up and Down choose a row again.
		}
		pad_pick_           = Action::count_;
		const SDL_Keycode k = a == Win_action::up     ? SDLK_UP
							  : a == Win_action::down ? SDLK_DOWN
							  : a == Win_action::left ? SDLK_LEFT
													  : SDLK_RIGHT;
		if (!lists && !held_) {
			set_status(std::string());
		}
		return key_down_event(k, 0);
	}
	case Win_action::confirm:
		if (!lists && !search_focus_ && pad_pick_ != Action::count_ && focus_ == Focus::list) {
			const Action which = pad_pick_;
			pad_pick_          = Action::count_;
			if (which == Action::give || which == Action::put_in) {
				open_popup(which);    // Then Up and Down choose the place and A takes it.
			} else {
				perform(which);
			}
			gwin->set_all_dirty();
			return true;
		}
		return key_down_event(SDLK_RETURN, 0);
	case Win_action::back:
		if (!lists && !search_focus_ && (held_ || pad_pick_ != Action::count_)) {
			held_.reset();
			held_to_  = -1;
			pad_pick_ = Action::count_;
			set_status(std::string());
			gwin->set_all_dirty();
			return true;
		}
		return key_down_event(SDLK_ESCAPE, 0);
	case Win_action::tab_prev:
	case Win_action::tab_next:
		pad_pick_ = Action::count_;
		move_focus(a == Win_action::tab_prev ? -1 : 1);
		return true;
	case Win_action::page_up:
	case Win_action::scroll_up:
		return key_down_event(SDLK_PAGEUP, 0);
	case Win_action::page_down:
	case Win_action::scroll_down:
		return key_down_event(SDLK_PAGEDOWN, 0);
	case Win_action::secondary:
		if (lists || search_focus_) {
			return true;
		}
		if (held_) {
			pad_put_down();
		} else if (const Inv_row* row = row_of_selection()) {
			held_     = row->obj->shared_from_this();
			held_to_  = -1;
			pad_pick_ = Action::count_;
			pad_hold_status();
			gwin->set_all_dirty();
		}
		return true;
	case Win_action::tertiary: {
		if (lists || search_focus_ || held_) {
			return true;
		}
		const Inv_row* row = row_of_selection();
		if (!row) {
			return true;
		}
		// The next action that works on this row: Ready on, Give, Put in, Use, Drop, Show.
		const int n     = static_cast<int>(Action::count_);
		int       start = pad_pick_ == Action::count_ ? -1 : static_cast<int>(pad_pick_);
		for (int i = 1; i <= n; i++) {
			const Action which = Action((start + i + n) % n);
			if (action_enabled(which, *row)) {
				pad_pick_ = which;
				break;
			}
		}
		static const unsigned    ids[] = {0xE5E, 0xE5F, 0xE60, 0xE61, 0xE62, 0xE63};
		static const char* const eng[] = {"Ready on", "Give", "Put in", "Use", "Drop", "Show"};
		const int                w     = static_cast<int>(pad_pick_);
		set_status(msg(ids[w], eng[w]) + " - " + Controller::glyph(Pad_button::A));
		gwin->set_all_dirty();
		return true;
	}
	default:
		return false;
	}
}

bool Inventory_gump::handle_kbd_event(void* vev) {
	if (!vev) {
		return false;
	}
	SDL_Event&  ev      = *static_cast<SDL_Event*>(vev);
	SDL_Keycode unicode = 0;
	SDL_Keycode chr     = 0;
	Translate_keyboard(ev, chr, unicode, true);
	if (ev.type != SDL_EVENT_KEY_DOWN) {
		return false;
	}
	return key_down_event(chr, unicode);
}

/*
 *  Painting. The art pass has nothing to draw: the icons are scaled into the
 *  skin with everything else.
 */

void Inventory_gump::paint() {
	gwin->set_painted();
	if (skin_pass) {
		return;
	}
	// No theme could be loaded: a plain panel so the window is not invisible.
	Image_buffer8* ib = gwin->get_win()->get_ib8();
	const TileRect r  = get_rect();
	ib->fill8(0x10, r.w, r.h, r.x, r.y);
}

void Inventory_gump::paint_skin(Gump_skin& skin_ref) {
	refresh();
	const Mui_theme& th   = skin_ref.theme();
	Image_window*    iwin = gwin->get_win();
	last_ks_              = Mui_theme::ui_scale(iwin->get_display_width(), iwin->get_display_height(), Mui::menu_scale());
	Lay L;
	if (!lay(L)) {
		return;
	}
	Image_buffer8* buf = skin_ref.painter().get_buf();
	Mui_painter    p(buf, th, L.s);
	// The frame, title bar and page of a Mui_window, cached with the skin.
	const TileRect none(0, 0, 0, 0);
	if (!skin_ref.base_valid(get_rect(), none, none)) {
		Mui_painter bp(skin_ref.base_buffer(), th, L.s);
		Mui_window::paint_chrome(bp, L.fr, L.page);
		skin_ref.store_base();
	}
	const bool  bevel    = th.bevelled();
	const uint8 c_text   = th.colour(Mui_colour::text);
	const uint8 c_dim    = th.colour(Mui_colour::text_dim);
	const uint8 c_panel  = th.colour(Mui_colour::panel);
	const uint8 c_alt    = th.colour(Mui_colour::panel_alt);
	const uint8 c_accent = th.colour(Mui_colour::accent);
	const uint8 c_on_acc = th.colour(Mui_colour::text_on_accent);
	const uint8 c_frame  = th.colour(Mui_colour::frame);
	const uint8 c_line   = th.colour(Mui_colour::frame_dark);
	const uint8 chrome   = bevel ? c_frame : th.colour(Mui_colour::window);
	const int   radius   = bevel ? 0 : p.px(th.metrics.radius);
	auto        text     = [&](const TileRect& r, const std::string& s, Mui_font_role role, uint8 fg, uint8 bg, Mui_align al) {
        if (!s.empty() && r.w > 0) {
            p.text_in_idx(s, r, role, fg, bg, al);
        }
	};
	auto ring = [&](const TileRect& r, Focus f) {
		if (focus_ == f) {
			p.focus_ring(r, radius);
		}
	};
	// The title bar: the title, the search box and the one X.
	Mui_window::paint_title_text(p, L.fr, msg(0xE7B, "Inventory"), Mui_font_role::title);
	{
		Mui_text_field field("inv.search", search_, msg(0xE52, "Search"));
		field.search_icon      = true;
		field.surface_override = chrome;
		field.rect             = L.fr.search;
		field.paint(p);
		if (search_focus_) {
			// The caret after the text.
			const Mui_text_font* f   = p.font(Mui_font_role::body);
			const int            pad = p.px(th.metrics.unit * 1.5f);
			const int            is  = L.fr.search.h / 2;
			const int            x0  = L.fr.search.x + pad + is + pad / 2;
			const int            cx  = std::min(x0 + (f ? f->width(search_) : 0), L.fr.search.x + L.fr.search.w - pad);
			const int            fh  = f ? f->height() : L.fr.search.h / 2;
			p.fill_rect(TileRect(cx, L.fr.search.y + (L.fr.search.h - fh) / 2, std::max(1, p.px(2)), fh), c_text);
			p.focus_ring(L.fr.search, radius);
		} else {
			ring(L.fr.search, Focus::search);
		}
		Mui_button close_x("mui.close", "", Mui_button::Style::flat);
		close_x.has_icon         = true;
		close_x.icon             = Mui_icon::close;
		close_x.surface_override = chrome;
		close_x.flat_ink         = bevel ? Mui_colour::title_text : Mui_colour::text;
		close_x.rect             = L.fr.close;
		close_x.paint(p);
		ring(L.fr.close, Focus::close);
	}
	// The filter row: Group by and Sort, labelled as the Journal's Region and Sort.
	std::vector<std::string> sort_names{msg(0xE5A, "Name"), msg(0xE5B, "Weight"), msg(0xE5C, "Member"), msg(0xE5D, "Quantity")};
	const int sort_index = sort_ == Inv_sort::name ? 0 : sort_ == Inv_sort::weight ? 1 : sort_ == Inv_sort::who ? 2 : 3;
	{
		text(L.group_label, msg(0x10C1, "Group by"), Mui_font_role::small, c_dim, c_panel, Mui_align::left);
		text(L.sort_label, msg(0x10C2, "Sort"), Mui_font_role::small, c_dim, c_panel, Mui_align::left);
		Mui_dropdown group_dd(
				"inv.group", {group_label(Inv_group::companion), group_label(Inv_group::item), group_label(Inv_group::container)},
				std::clamp(static_cast<int>(group_), 0, 2));
		group_dd.surface_override = c_panel;
		group_dd.rect             = L.group;
		group_dd.paint(p);
		ring(L.group, Focus::group);
		std::vector<std::string> shown = sort_names;
		if (descending_) {
			shown[size_t(sort_index)] = msg(0x10C3, "%s, reversed");
			const auto at             = shown[size_t(sort_index)].find("%s");
			if (at != std::string::npos) {
				shown[size_t(sort_index)].replace(at, 2, sort_names[size_t(sort_index)]);
			}
		}
		Mui_dropdown sort_dd("inv.sort", shown, sort_index);
		sort_dd.surface_override = c_panel;
		sort_dd.rect             = L.sort;
		sort_dd.paint(p);
		ring(L.sort, Focus::sort);
	}
	// The tree at the left, then a rule between it and the list.
	{
		const TileRect area = L.side;
		if (tree_) {
			int tw  = 0;
			int tht = 0;
			tree_->measure(p, area.w, tw, tht);
			tree_scroll_            = std::clamp(tree_scroll_, 0, std::max(0, tht - area.h));
			tree_->rect             = TileRect(area.x, area.y - tree_scroll_, area.w, tht);
			tree_->surface_override = c_panel;
			last_tree_w_            = area.w;
			p.push_clip(area);
			tree_->paint(p);
			p.pop_clip();
		}
		ring(area, Focus::tree);
		p.vline(L.list.x - L.fr.pad / 2, area.y, area.h, c_line);
	}
	// The heading (where in the tree) and the columns.
	{
		text(L.heading, node_label(), Mui_font_role::heading, c_text, c_panel, Mui_align::left);

		struct Col {
			int         x, w;
			unsigned    id;
			const char* en;
		};

		const Col cols[] = {
				{ L.col_item, L.col_qty - L.col_item, 0xE53,  "ITEM"},
				{  L.col_qty,                L.w_qty, 0xE54,   "QTY"},
				{   L.col_wt,                 L.w_wt, 0xE55,    "WT"},
				{  L.col_who,                L.w_who, 0xE56,   "WHO"},
				{L.col_where,              L.w_where, 0xE57, "WHERE"}
        };
		for (const Col& c : cols) {
			std::string label = msg(c.id, c.en);
			std::transform(label.begin(), label.end(), label.begin(), [](unsigned char ch) {
				return char(std::toupper(ch));
			});
			text(TileRect(c.x, L.cols.y, c.w, L.cols.h), label, Mui_font_role::small, c_dim, c_panel, Mui_align::left);
		}
	}
	// Rows.
	const auto     vis     = visible_rows();
	const Inv_row* sel_row = row_of_selection();
	if (view_.empty()) {
		text(TileRect(L.rows.x, L.rows.y + L.row_h / 2, L.rows.w, L.row_h), msg(0xE66, "Nothing here."), Mui_font_role::body, c_dim,
			 c_panel, Mui_align::centre);
	}
	const int cell_pad = p.px(6);
	for (const Vis_row& vr : vis) {
		const Inv_row& row = *vr.row;
		const TileRect r   = vr.rect;
		const bool     on  = &row == sel_row;
		if (on) {
			p.rounded_fill(r, radius, c_alt);
			p.rounded_frame(r, radius, std::max(1, p.px(1)), c_accent);
			if (focus_ == Focus::list) {
				p.focus_ring(r, radius);
			}
		} else {
			p.hline(r.x + 2, r.y + r.h - 1, r.w - 4, c_line);
		}
		const uint8 bg  = on ? c_alt : c_panel;
		auto        col = [&](int cx, int cw) {
            return TileRect(cx, r.y, std::max(0, cw - cell_pad), r.h);
		};
		// The icon.
		const int icon_s = r.h - p.px(6);
		if (Shape_frame* frame = row.obj->get_shape()) {
			p.blit_shape(frame, TileRect(L.col_icon, r.y + (r.h - icon_s) / 2, icon_s, icon_s), true);
		}
		const int indent = row.depth > 0 ? p.px(12) : 0;
		TileRect  name   = col(L.col_item + indent, L.col_qty - L.col_item - indent);
		text(name, row_label(row), Mui_font_role::body, c_text, bg, Mui_align::left);
		text(col(L.col_qty, L.w_qty), std::to_string(row.quantity), Mui_font_role::body, c_text, bg, Mui_align::left);
		text(col(L.col_wt, L.w_wt), weight_text(row.weight), Mui_font_role::body, c_text, bg, Mui_align::left);
		text(col(L.col_who, L.w_who), member_name(row.member), Mui_font_role::body, c_text, bg, Mui_align::left);
		text(col(L.col_where, L.w_where), where_text(row), Mui_font_role::body, row.slot >= 0 ? c_accent : c_dim, bg,
			 Mui_align::left);
		// The action strip of the selected row: standard buttons.
		if (on && vr.strip.w > 0) {
			int right = vr.strip.x;
			for (int a = 0; a < static_cast<int>(Action::count_); a++) {
				const Action action = Action(a);
				const bool   usable = action_enabled(action, row);
				const bool   open   = popup_ == action || pad_pick_ == action;
				const bool   main   = action == Action::ready && usable;
				std::string  label;
				switch (action) {
				case Action::ready:
					label = msg(0xE5E, "Ready on");
					break;
				case Action::give:
					label = msg(0xE5F, "Give");
					break;
				case Action::put_in:
					label = msg(0xE60, "Put in");
					break;
				case Action::use:
					label = msg(0xE61, "Use");
					break;
				case Action::drop:
					label = msg(0xE62, "Drop");
					break;
				default:
					label = msg(0xE63, "Show");
					break;
				}
				Mui_button b("inv.action", label, (main || open) ? Mui_button::Style::primary : Mui_button::Style::secondary);
				b.enabled          = usable;
				b.surface_override = c_panel;
				b.rect             = action_rect(action, vr.strip);
				b.paint(p);
				right = b.rect.x + b.rect.w;
			}
			// Stats, or the last refusal, right of the buttons.
			const TileRect stats(right + L.gap, vr.strip.y, vr.strip.x + vr.strip.w - right - L.gap, vr.strip.h);
			if (!status_.empty()) {
				text(stats, status_, Mui_font_role::small, th.colour(Mui_colour::warning), c_panel, Mui_align::right);
			} else {
				const Shape_info& inf = row.obj->get_info();
				std::string       line;
				if (const Weapon_info* wi = inf.get_weapon_info()) {
					line = msg(0xE67, "Dmg") + " " + std::to_string(wi->get_damage());
				} else if (inf.get_armor() > 0) {
					line = msg(0xE68, "Armour") + " " + std::to_string(inf.get_armor());
				}
				text(stats, line, Mui_font_role::small, c_dim, c_panel, Mui_align::right);
			}
		}
	}
	// A bar at the right edge when the list is longer than the window.
	if (int(view_.size()) > int(vis.size()) && !view_.empty()) {
		const TileRect track(L.rows.x + L.rows.w + p.px(4), L.rows.y, p.px(4), L.rows.h);
		p.rounded_fill(track, 1, c_alt);
		const float frac_top = float(top_) / float(view_.size());
		const float frac_len = std::min(1.0f, float(vis.size()) / float(view_.size()));
		TileRect    thumb    = track;
		thumb.y += int(float(track.h) * frac_top);
		thumb.h = std::max(p.px(8), int(float(track.h) * frac_len));
		p.rounded_fill(thumb, 1, c_accent);
	}
	// Party strip.
	{
		p.hline(L.party.x, L.party.y - p.px(4), L.party.w, c_line);
		const auto rects = portrait_rects();
		const int  n     = int(model_.members().size());
		const int  slot  = n <= 4 ? L.party.w / 4 : (n > 0 ? L.party.w / n : 0);
		for (int i = 0; i < n && i < int(rects.size()); i++) {
			const Inv_member& m  = model_.members()[size_t(i)];
			const TileRect    pr = rects[size_t(i)];
			const bool        on = m.npc == member_npc_;
			p.rounded_fill(pr, radius, c_alt);
			ShapeID face = portrait_of(m.actor);
			if (face.get_shapenum() >= 0) {
				if (Shape_frame* f = face.get_shape()) {
					p.blit_shape(f, pr, true);
				}
			}
			if (on) {
				p.rounded_frame(pr, radius, std::max(1, p.px(2)), c_accent);
			}
			const float       full  = float(std::max(1, m.max_weight * 10));
			const float       frac  = std::clamp(float(m.weight) / full, 0.0f, 1.0f);
			const uint8       bar   = frac < 0.7f   ? th.colour(Mui_colour::success)
									  : frac < 0.9f ? th.colour(Mui_colour::warning)
													: th.colour(Mui_colour::danger);
			const std::string wtext = std::to_string(m.weight / 10) + "/" + std::to_string(m.max_weight);
			if (n <= 4) {
				const int cx = pr.x + pr.w + L.gap;
				const int cw = L.party.x + slot * (i + 1) - cx - L.gap;
				const int bh = p.line_height(Mui_font_role::body);
				const int sh = p.line_height(Mui_font_role::small);
				text(TileRect(cx, pr.y, cw, bh), member_name(m.actor), Mui_font_role::body, c_text, c_panel, Mui_align::left);
				const TileRect tr(cx, pr.y + bh + p.px(3), std::max(4, cw * 3 / 4), p.px(6));
				p.rounded_fill(tr, tr.h / 2, c_alt);
				p.rounded_fill(TileRect(tr.x, tr.y, std::max(tr.h, int(float(tr.w) * frac)), tr.h), tr.h / 2, bar);
				text(TileRect(cx, tr.y + tr.h + p.px(2), cw, sh), wtext, Mui_font_role::small, c_dim, c_panel, Mui_align::left);
			} else {
				const TileRect tr(L.party.x + slot * i + p.px(4), pr.y + pr.h + p.px(2), slot - p.px(8), p.px(5));
				p.rounded_fill(tr, tr.h / 2, c_alt);
				p.rounded_fill(TileRect(tr.x, tr.y, std::max(tr.h, int(float(tr.w) * frac)), tr.h), tr.h / 2, bar);
			}
		}
	}
	// An open list over everything: Group by, Sort, or an action's targets.
	auto list_box = [&](const TileRect& first, int n, const std::function<std::string(int)>& label, int current, int keyed) {
		TileRect lr(first.x, first.y, first.w, first.h * n);
		lr.enlarge(p.px(2));
		if (bevel) {
			p.fill_rect(lr, c_alt);
			p.bevel(lr, std::max(1, p.px(2)), th.colour(Mui_colour::frame_light), c_line);
		} else {
			p.rounded_fill(lr, radius, c_alt);
			p.rounded_frame(lr, radius, std::max(1, p.px(1)), th.colour(Mui_colour::frame_light));
		}
		for (int i = 0; i < n; i++) {
			TileRect   er(first.x, first.y + i * first.h, first.w, first.h);
			const bool on = i == current;
			if (on) {
				p.rounded_fill(er, radius, c_accent);
			}
			if (i == keyed) {
				p.focus_ring(er, radius);
			}
			TileRect tr = er;
			tr.x += p.px(th.metrics.unit * 1.5f);
			tr.w -= p.px(th.metrics.unit * 3);
			text(tr, label(i), Mui_font_role::body, on ? c_on_acc : c_text, on ? c_accent : c_alt, Mui_align::left);
		}
	};
	if (group_open_) {
		list_box(
				group_entry_rect(0), 3,
				[](int i) {
					return group_label(Inv_group(i));
				},
				static_cast<int>(group_), focus_ == Focus::group ? list_sel_ : -1);
	}
	if (sort_open_) {
		list_box(
				sort_entry_rect(0), 4,
				[&](int i) {
					return sort_names[size_t(i)];
				},
				sort_index, focus_ == Focus::sort ? list_sel_ : -1);
	}
	if (popup_open()) {
		const int first = popup_top_;
		const int shown = std::min(popup_visible(), int(popup_entries_.size()) - first);
		list_box(
				popup_entry_rect(first), shown,
				[&](int i) {
					return popup_entries_[size_t(first + i)].label;
				},
				-1, popup_sel_ - first);
	}
}
