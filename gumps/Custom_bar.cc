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
#include "Custom_bar.h"

#include "Configuration.h"
#include "Face_stats.h"
#include "Gump_manager.h"
#include "Hires_overlay.h"
#include "Mui_router.h"
#include "Mui_selftest.h"
#include "Notebook_gump.h"
#include "Pad_logic.h"
#include "Spellbook_gump.h"
#include "actors.h"
#include "cheat.h"
#include "exult.h"
#include "files/U7file.h"    // IWYU pragma: keep
#include "files/databuf.h"
#include "files/utils.h"
#include "fnames.h"
#include "game.h"
#include "gameclk.h"
#include "gamewin.h"
#include "gumpinf.h"
#include "ignore_unused_variable_warning.h"
#include "items.h"
#include "keyactions.h"
#include "keys.h"
#include "mouse.h"
#include "party.h"
#include "questlog.h"
#include "shapeid.h"
#include "spellbook.h"
#include "ucmachine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <set>
#include <sstream>
extern bool g_waiting_for_click;
using namespace Bar_layout;

namespace {
	constexpr int cell_size     = 21;
	constexpr int snap_distance = 8;    // game pixels from an edge at which a dropped floating bar docks
	Quick_slots   g_slots;

	std::string cfg_string(const std::string& key, const char* fallback) {
		std::string v;
		config->value(key, v, fallback);
		return v;
	}

	Game_window* window() {
		return Game_window::get_instance();
	}

	Actor* actor_of(int npc) {
		return window()->get_npc(npc);
	}

	// Every object a party member carries whose shape the predicate wants.
	template <typename Want>
	void gather(Actor* member, Want want, std::vector<Tools_item>& out) {
		Game_object_vector vec;
		member->get_objects(vec, c_any_shapenum, c_any_qual, c_any_framenum);
		for (Game_object* obj : vec) {
			if (want(obj->get_shapenum())) {
				out.push_back({obj->get_shapenum(), obj->get_framenum() & 31, obj->get_quantity(), obj});
			}
		}
	}

	// The game side of the quick slots.
	class Game_quick_world : public Quick_world {
	public:
		int count_items(int npc, int shape, int frame) override {
			Actor* a = actor_of(npc);
			return a ? a->count_objects(shape, c_any_qual, frame < 0 ? c_any_framenum : frame) : 0;
		}

		bool use_item(int npc, int shape, int frame) override {
			Actor* a = actor_of(npc);
			if (!a) {
				return false;
			}
			Game_object* obj = a->find_item(shape, c_any_qual, frame < 0 ? c_any_framenum : frame);
			if (!obj) {
				return false;
			}
			Game_window* gwin = window();
			if (!gwin->main_actor_can_act()) {
				return false;
			}
			// The same call a double-click makes. A target prompt (a potion asks who drinks it) is
			// answered with the slot's own character, then the intercept is put back.
			Usecode_machine* uc = gwin->get_usecode();
			Game_object*     oldtarg;
			Tile_coord*      oldtile;
			uc->save_intercept(oldtarg, oldtile);
			uc->init_conversation();
			uc->intercept_click_on_item(a);
			obj->activate(1);
			uc->restore_intercept(oldtarg, oldtile);
			return true;
		}

		Spellbook_object* book_of(int npc) {
			Actor* a = actor_of(npc);
			if (!a) {
				return nullptr;
			}
			Game_object_vector vec;
			a->get_objects(vec, c_any_shapenum, c_any_qual, c_any_framenum);
			for (Game_object* obj : vec) {
				if (obj->as_spellbook()) {
					return obj->as_spellbook();
				}
			}
			return nullptr;
		}

		bool has_spellbook(int npc) override {
			return book_of(npc) != nullptr;
		}

		int spell_casts(int npc, int spell) override {
			Spellbook_object* book = book_of(npc);
			Actor*            a    = actor_of(npc);
			return book && a ? book->casts_possible(a, spell) : 0;
		}

		bool cast_spell(int npc, int spell) override {
			Spellbook_object* book = book_of(npc);
			Actor*            a    = actor_of(npc);
			if (!book || !a || !book->has_spell(spell) || !window()->main_actor_can_act()) {
				return false;
			}
			// The path the spellbook's click takes: check, then cast.
			if (!book->can_do_spell(a, spell)) {
				return false;
			}
			return book->do_spell(a, spell, true, window()->in_combat());
		}
	};

	// Item names carry plural markup ("/potion//s"): keep the singular word.
	std::string clean_name(const char* raw) {
		std::string n = raw ? raw : "";
		if (!n.empty() && n[0] == '/') {
			n.erase(0, 1);
		}
		const auto slash = n.find('/');
		if (slash != std::string::npos) {
			n.erase(slash);
		}
		return n;
	}

	// Where each item of the catalogue gets its art and its action. A stock slot reads the shortcut bar
	// tables of gump_info.txt (so a mod that edited them keeps working); a tool reads shortcut_items.txt.
	struct Def {
		const char* id;
		int         slot;      // gump_info.txt shortcut bar slot, or -1
		bool        tool;      // art and use from the tools table
		const char* action;    // overrides the slot's action
		int         glyph;
	};

	const Def defs[] = {
			{     "save",  0, false, "SAVE_RESTORE", 0},
            {  "options", -1, false,     "@options", 1},
            {   "cheats", -1, false,      "@cheats", 2},
			{      "map",  2, false,        nullptr, 0},
            {  "journal",  6, false,     "@journal", 0},
            {"inventory",  4, false,        nullptr, 0},
			{   "combat",  1, false,        nullptr, 0},
            {   "target",  7, false,        nullptr, 0},
            {     "feed",  8, false,        nullptr, 0},
			{    "watch", -1,  true,        nullptr, 0},
            {  "sextant", -1,  true,        nullptr, 0},
            {  "keyring", -1,  true,        nullptr, 0},
			{"spellbook",  3, false,        nullptr, 0},
            {   "abacus", -1,  true,        nullptr, 0},
            {  "jawbone",  9, false,        nullptr, 0},
	};

	const Def* def_of(const std::string& id) {
		for (const auto& d : defs) {
			if (id == d.id) {
				return &d;
			}
		}
		return nullptr;
	}

	std::string pretty_name(const std::string& id) {
		for (const auto& it : catalogue()) {
			if (id == it.id) {
				return Game_window::get_instance() ? get_text_msg(static_cast<int>(it.name_msg) - msg_file_start) : id;
			}
		}
		return id;
	}

	void dispatch(const std::string& cmd, int activate_shape) {
		if (cmd.empty()) {
			return;
		}
		Game_window* gwin = window();
		if (cmd == "@options") {
			if (!Mui::open_options()) {
				ActionMenuGump(nullptr);
			}
			return;
		}
		if (cmd == "@cheats") {
			if (cheat() && !Mui::open_cheats()) {
				cheat.cheat_screen();
			}
			return;
		}
		if (cmd == "@journal") {
			dispatch(Quest_log::get_instance().available() ? "QUEST_JOURNAL" : "NOTEBOOK", -1);
			return;
		}
		if (cmd.compare(0, 14, "activate_item(") == 0) {
			const auto close = cmd.find(')');
			if (close != std::string::npos) {
				gwin->activate_item(std::stoi(cmd.substr(14, close - 14)));
			}
			return;
		}
		if (cmd == "activate_item") {
			if (activate_shape >= 0) {
				gwin->activate_item(activate_shape);
			}
			return;
		}
		if (auto func = GetExultAction(cmd)) {
			const int params[c_maxparams] = {-1, -1, -1, -1};
			func(params);
		}
	}

	// What a style looks like: the backing and the plate behind small text, as straight ARGB.
	struct Look {
		uint32 backing;
		uint32 line;      // borders, dividers, the grip and the slot boxes
		uint32 plate;     // behind small text
		int    corner;    // pixels cut off each corner of the backing
		bool   border;
	};

	Look look_for(const std::string& style, int opacity_pct) {
		auto scale = [&](uint32 rgb, int alpha) {
			const uint32 a = static_cast<uint32>(std::max(1, alpha * opacity_pct / 100));
			return (a << 24) | rgb;
		};
		if (style == "classic") {
			// Close to stock: no backing, the icons stand on the game. A faint plate keeps small text readable.
			return {scale(0x000000, 1), scale(0x000000, 110), scale(0x000000, 150), 0, false};
		}
		if (style == "ultima") {
			return {scale(0xECE0C4, 150), scale(0x6B5530, 170), scale(0x3A2A14, 190), 2, true};
		}
		return {scale(0xF0F3F8, 140), scale(0x8090A4, 170), scale(0x28303C, 185), 3, true};
	}
}    // namespace

Quick_slots& Custom_bar::slot_store() {
	return g_slots;
}

Custom_bar* Custom_bar::get() {
	return dynamic_cast<Custom_bar*>(g_shortcutBar);
}

std::string Custom_bar::game_name() {
	return GAME_BG ? "bg" : GAME_SI ? "si" : "other";
}

bool Custom_bar::wanted() {
	return cfg_string(game_key(game_name(), "custom"), "no") == "yes";
}

bool Custom_bar::visible() {
	return get() && ShortcutBar_gump::Visible();
}

bool Custom_bar::quick_keys_active() {
	Custom_bar* b = get();
	return b && visible() && b->quick_on;
}

bool Custom_bar::capture_spell(int spell) {
	Custom_bar* bar = get();
	if (!bar || !quick_keys_active() || (SDL_GetModState() & SDL_KMOD_CTRL) == 0) {
		return false;
	}
	const auto view = bar->quick_view();
	for (int i = 0; i < static_cast<int>(view.size()); ++i) {
		if (view[i].ref.kind == Quick_ref::empty) {
			bar->assign_spell(i, spell);
			return true;
		}
	}
	Mouse::mouse()->flash_shape(Mouse::redx);
	return true;
}

bool Custom_bar::capture_drop(int x, int y, int shape, int frame) {
	Custom_bar* bar = get();
	if (!bar || !quick_keys_active()) {
		return false;
	}
	const int slot = bar->slot_at(x, y);
	return slot >= 0 && bar->assign_item(slot, shape, frame);
}

void Custom_bar::sync() {
	Game_window* gwin = window();
	if (!gwin || gwin->is_in_exult_menu() || !gwin->get_main_actor()) {
		return;
	}
	// Only while the shortcut bar itself is on (Options > Screen > Shortcut bar).
	const bool want = wanted() && gwin->using_shortcutbar();
	const bool have = get() != nullptr;
	if (want == have) {
		if (have) {
			get()->refresh();
		}
		return;
	}
	if (!g_shortcutBar) {
		return;    // The stock bar is off: nothing to swap.
	}
	gwin->get_gump_man()->close_gump(g_shortcutBar);
	g_shortcutBar = nullptr;
	if (want) {
		g_shortcutBar = new Custom_bar();
	} else if (gwin->using_shortcutbar()) {
		g_shortcutBar = new ShortcutBar_gump(0, 0);
	}
	gwin->set_all_dirty();
}

void Custom_bar::load_slots() {
	g_slots.clear_all();
	if (!U7exists(GAMEDAT_SHORTCUTBAR)) {
		return;
	}
	try {
		auto in = U7open_in(GAMEDAT_SHORTCUTBAR, true);
		if (in) {
			g_slots.read(*in);
		}
	} catch (const std::exception&) {
		g_slots.clear_all();
	}
	if (Custom_bar* bar = get()) {
		bar->refresh();
	}
}

void Custom_bar::save_slots() {
	// Written only when the custom bar is on and a slot was assigned: stock Exult never sees the file.
	if (!wanted() || !g_slots.any_assigned()) {
		U7remove(GAMEDAT_SHORTCUTBAR);
		return;
	}
	auto out = U7open_out(GAMEDAT_SHORTCUTBAR, true);
	if (out) {
		g_slots.write(*out);
	}
}

Custom_bar::Custom_bar() : ShortcutBar_gump(0, 0) {
	load_table();
	load_choices();
	has_changed = true;
}

Custom_bar::~Custom_bar() = default;

void Custom_bar::load_table() {
	Tools_table bundled;
	Tools_table patch;
	if (game) {
		const str_int_pair& resource = game->get_resource("files/shortcut_items");
		if (resource.str && *resource.str) {
			IExultDataSource in(resource.str, resource.num);
			if (in.good()) {
				std::string text;
				in.read(text, in.getAvail());
				bundled = parse_tools_table(text);
			}
		}
	}
	if (is_system_path_defined("<PATCH>") && U7exists(PATCH_SHORTCUT_ITEMS)) {
		IFileDataSource in(PATCH_SHORTCUT_ITEMS, true);
		if (in.good()) {
			std::string text;
			in.read(text, in.getAvail());
			patch = parse_tools_table(text);
		}
	}
	table = choose_tools_table(bundled, patch);
}

// The player's choices: one config key per slot, per game. Missing keys give the defaults.
void Custom_bar::load_choices() {
	const std::string g = game_name();
	for (int z = 0; z < icon_zones; ++z) {
		std::vector<std::string> values;
		for (int i = 0; i < slot_count(z); ++i) {
			values.push_back(cfg_string(slot_key(g, z, i), default_slot(z, i).c_str()));
		}
		zone_items[z] = resolve_zone(z, values);
	}
	quick_on = cfg_string(game_key(g, "quick"), "no") == "yes";
	place    = place_from(cfg_string(game_key(g, "place"), "own"));
	has_own  = false;
	// Floating mode (v2). Fixed ignores the edge and the snap, so the bar is the v1 bar.
	floating = cfg_string(game_key(g, "mode"), "fixed") == "floating";
	snap_on  = cfg_string(game_key(g, "snap"), "yes") != "no";
	edge     = Bar_dock::edge_from(cfg_string(game_key(g, "edge"), "top"));
	if (floating && edge_seen >= 0 && static_cast<int>(edge) != edge_seen) {
		// The Dock edge row changed: the bar docks there.
		place = Place::dock;
		config->set(game_key(g, "place"), "dock", true);
	} else if (floating && place == Place::reset && edge != Bar_dock::Edge::top) {
		// Reset goes back to the usual place: the top, so the bar is horizontal again.
		edge = Bar_dock::Edge::top;
		config->set(game_key(g, "edge"), Bar_dock::edge_name(edge), true);
	}
	edge_seen = static_cast<int>(edge);
}

void Custom_bar::refresh() {
	load_choices();
	has_changed = true;
}

void Custom_bar::check_for_updates(int shnum) {
	ignore_unused_variable_warning(shnum);
	// A pack changed: carried tools, quick-slot counts and the gold count may all move.
	has_changed = true;
}

int Custom_bar::selected_npc() const {
	Game_window* gwin = window();
	if (chosen_npc >= 0) {
		Actor* a = actor_of(chosen_npc);
		if (a && (a == gwin->get_main_actor() || a->is_in_party())) {
			return chosen_npc;
		}
	}
	Actor* cam = gwin->get_camera_actor();
	if (cam && (cam == gwin->get_main_actor() || cam->is_in_party())) {
		return cam->get_npc_num();
	}
	return gwin->get_main_actor() ? gwin->get_main_actor()->get_npc_num() : 0;
}

void Custom_bar::select_member(int npc) {
	chosen_npc  = npc;
	has_changed = true;
}

void Custom_bar::next_member() {
	Actor*    party[9];
	const int cnt = window()->get_party(party, 1);
	if (cnt <= 0) {
		return;
	}
	const int cur = selected_npc();
	int       at  = 0;
	for (int i = 0; i < cnt; ++i) {
		if (party[i]->get_npc_num() == cur) {
			at = i;
		}
	}
	select_member(party[(at + 1) % cnt]->get_npc_num());
}

std::vector<Slot_view> Custom_bar::quick_view() {
	Game_quick_world world;
	return g_slots.view(selected_npc(), world);
}

bool Custom_bar::assign_item(int slot, int shape, int frame) {
	if (!quick_on || slot < 0 || slot >= quick_slot_count) {
		return false;
	}
	Quick_ref ref;
	ref.kind  = Quick_ref::item;
	ref.shape = shape;
	ref.frame = frame;
	g_slots.assign(selected_npc(), slot, ref);
	has_changed = true;
	return true;
}

bool Custom_bar::assign_spell(int slot, int spell) {
	if (!quick_on || slot < 0 || slot >= quick_slot_count || spell < 0) {
		return false;
	}
	Quick_ref ref;
	ref.kind     = Quick_ref::spell;
	ref.spell_id = spell;
	g_slots.assign(selected_npc(), slot, ref);
	has_changed = true;
	return true;
}

void Custom_bar::clear_slot(int slot) {
	g_slots.clear(selected_npc(), slot);
	has_changed = true;
}

bool Custom_bar::use_quick(int slot) {
	if (!quick_on) {
		return false;
	}
	Game_quick_world world;
	const bool       ok = g_slots.use(selected_npc(), slot, world);
	has_changed         = true;
	return ok;
}

int Custom_bar::geometry_signature() const {
	Game_window* gwin = window();
	return gwin->get_game_width() * 7919 + gwin->get_game_height() * 31 + gwin->get_win()->get_start_x()
		   + gwin->get_win()->get_start_y() * 3;
}

bool Custom_bar::needs_render() const {
	return repaint || render_layer < 0 || !window()->layer_is_visible(render_layer) || geometry != geometry_signature();
}

void Custom_bar::render_done() {
	repaint  = false;
	geometry = geometry_signature();
}

// The layer's index table: the base translucency table with two entries turned into the backing and the
// text plate of the style. The backing follows the window opacity setting (config/gameplay/menu_opacity).
void Custom_bar::set_backing() {
	const uint32* base = Shape_manager::get_instance()->get_translucency_argb();
	if (!base || render_layer < 0) {
		return;
	}
	int first = -1;
	int last  = -1;
	for (int i = 0; i < 255; ++i) {
		if (base[i] != 0) {
			first = first < 0 ? i : first;
			last  = i;
		}
	}
	if (first < 0 || last - first < 2) {
		return;
	}
	const Look look = look_for(style_name, Mui::menu_opacity(100));
	uint32     table_argb[256];
	std::memcpy(table_argb, base, sizeof(table_argb));
	table_argb[first]     = look.backing;
	table_argb[first + 1] = look.line;
	table_argb[last]      = look.plate;
	window()->layer_set_index_argb(render_layer, table_argb);
}

void Custom_bar::layer_rendered() {
	set_backing();
	render_done();
}

void Custom_bar::update_gump() {
	// A new game area size (a resize, another game area) lays the bar out again, at that size's place.
	if (laid_out != geometry_signature()) {
		has_own     = false;
		has_changed = true;
	}
	if (!has_changed) {
		return;
	}
	has_changed        = false;
	const TileRect was = bar;
	rebuild();
	layout();
	repaint = true;
	// Ask for one paint of the bar (the old and the new area); nothing else repaints it.
	Game_window* gwin = window();
	if (was.w > 0) {
		gwin->add_dirty(was);
	}
	gwin->add_dirty(bar);
}

void Custom_bar::rebuild() {
	Game_window* gwin = window();
	Actor*       party[9];
	const int    cnt = gwin->get_party(party, 1);
	style_name       = Mui::window_style("shortcutbar");
	if (style_name != "classic" && style_name != "ultima") {
		style_name = "modern";
	}
	// Tools: what each member carries that the table names.
	std::vector<Tools_carrier> carriers;
	for (int i = 0; i < cnt; ++i) {
		Tools_carrier c;
		c.name = party[i]->get_name();
		gather(
				party[i],
				[&](int shape) {
					return std::any_of(table.rows.begin(), table.rows.end(), [shape](const Tools_row& r) {
						return r.shape == shape;
					});
				},
				c.items);
		carriers.push_back(std::move(c));
	}
	tools    = collect_tools(carriers, table);
	int gold = 0;
	for (int i = 0; i < cnt; ++i) {
		for (const int shape : table.currency) {
			gold += party[i]->count_objects(shape, c_any_qual, c_any_framenum);
		}
	}
	all.clear();
	// One icon of the first three zones.
	auto add_icon = [&](int zone, int position, const std::string& id) {
		const Def* d = def_of(id);
		if (!d) {
			return;
		}
		Button b;
		b.zone   = zone;
		b.index  = position;
		b.id     = id;
		b.glyph  = d->glyph;
		b.label  = pretty_name(id);
		b.action = d->action ? d->action : "";
		b.shape  = -1;
		if (id == "cheats" && !cheat()) {
			return;    // Cheats only shows with cheats on.
		}
		if (d->tool) {
			const Tools_slot* t = nullptr;
			for (const auto& s : tools) {
				if (s.id == id) {
					t = &s;
				}
			}
			if (!t) {
				return;    // The game has no such tool in its table.
			}
			b.file   = static_cast<int>(SF_SHAPES_VGA);
			b.shape  = t->shape;
			b.frame  = t->frame;
			b.greyed = !t->carried;
			b.count  = t->readout == "gold" ? gold : t->count;
			all.push_back(std::move(b));
			return;
		}
		if (d->slot >= 0) {
			const Shortcutbar_icon_info* icon = Gump_info::get_shortcutbar_icon(d->slot);
			const auto*                  cmd  = Gump_info::get_shortcutbar_action(d->slot);
			if (!icon || !icon->normal.valid || icon->normal.shapefile_type == -1) {
				return;
			}
			const Shortcutbar_icon_entry* e       = &icon->normal;
			ShapeFile                     sf      = e->get_shapefile();
			int                           shape   = e->shape;
			int                           frame   = e->frame;
			const bool                    is_item = e->check_party_item && e->shapefile_type == 1;
			Game_object*                  have    = is_item ? is_party_item(e->shape) : nullptr;
			b.activate_shape                      = !is_item || have ? e->shape : -1;
			if (b.action.empty() && cmd) {
				b.action = cmd->primary_cmd;
			}
			if (is_item && !have) {
				b.greyed = true;
				if (e->fallback_vga >= 0) {
					sf    = e->get_fallback_shapefile();
					shape = e->fallback_shape;
					frame = e->fallback_frame;
				}
			} else if (have && icon->found.valid) {
				sf    = icon->found.get_shapefile();
				shape = icon->found.shape;
				frame = icon->found.frame;
			}
			if (cmd && cmd->primary_cmd == "TOGGLE_COMBAT" && gwin->in_combat() && e->extra_frame >= 0) {
				frame = e->extra_frame;
			}
			if (GAME_SI && id == "jawbone" && have) {
				frame = have->get_framenum();
			}
			b.file  = static_cast<int>(sf);
			b.shape = shape;
			b.frame = frame;
		}
		all.push_back(std::move(b));
	};
	for (int z = 0; z < icon_zones; ++z) {
		int pos = 0;
		for (const auto& id : zone_items[z]) {
			const size_t before = all.size();
			add_icon(z, pos, id);
			if (all.size() != before) {
				++pos;
			}
		}
	}
	if (quick_on) {
		Game_quick_world world;
		const int        npc = selected_npc();
		{
			Button who;
			who.zone  = zone_quick;
			who.index = -1;
			who.shape = -1;
			who.glyph = 3;
			Actor* a  = actor_of(npc);
			who.label = a ? a->get_name() : "";
			who.key   = who.label.substr(0, 3);
			all.push_back(std::move(who));
		}
		for (int s = 0; s < quick_slot_count; ++s) {
			const Slot_view v = g_slots.view_slot(npc, s, world);
			Button          b;
			b.zone   = zone_quick;
			b.index  = s;
			b.key    = std::to_string(s + 1);
			b.count  = v.count;
			b.greyed = v.ref.kind != Quick_ref::empty && !v.usable;
			if (v.ref.kind == Quick_ref::item) {
				b.file  = static_cast<int>(SF_SHAPES_VGA);
				b.shape = v.ref.shape;
				b.frame = v.ref.frame < 0 ? 0 : v.ref.frame;
				b.label = clean_name(get_item_name(v.ref.shape));
			} else if (v.ref.kind == Quick_ref::spell) {
				const ShapeID icon = Spellbook_gump::spell_icon(v.ref.spell_id);
				b.file             = static_cast<int>(SF_GUMPS_VGA);
				b.shape            = icon.get_shapenum();
				b.frame            = icon.get_framenum();
				b.label            = "Spell " + std::to_string(v.ref.spell_id);
			} else {
				b.shape = -1;
			}
			all.push_back(std::move(b));
		}
	}
	if (focus >= static_cast<int>(all.size())) {
		focus = -1;
	}
}

void Custom_bar::layout() {
	Game_window* gwin      = window();
	const int    sx        = gwin->get_win()->get_start_x();
	const int    sy        = gwin->get_win()->get_start_y();
	const int    gw        = gwin->get_game_width();
	const int    gh        = gwin->get_game_height();
	startx                 = sx;
	starty                 = sy;
	gamex                  = gw;
	gamey                  = gh;
	resx                   = gwin->get_win()->get_full_width();
	resy                   = gwin->get_win()->get_full_height();
	area                   = Area{sx, sy, gw, gh};
	laid_out               = geometry_signature();
	int counts[zone_count] = {0, 0, 0, 0};
	for (const auto& b : all) {
		++counts[b.zone];
	}
	Metrics m;
	m.cell           = cell_size;
	const bool vert  = vertical();
	const Flow flow_ = vert ? flow_vertical(counts, m, gh) : flow(counts, m, gw);
	// Where the bar is: the player's place, docked, or the default; always kept on the area.
	Point p = default_pos(flow_.w, Area{0, 0, gw, gh});
	if (place == Place::dock) {
		p = floating ? Bar_dock::dock_at(edge, flow_.w, flow_.h, Area{0, 0, gw, gh}) : dock_pos(flow_.w, Area{0, 0, gw, gh});
	} else if (place == Place::own) {
		if (!has_own) {
			Point saved;
			if (parse_pos(cfg_string(pos_key(game_name(), Area{0, 0, gw, gh}), ""), saved)) {
				own_pos = saved;
				has_own = true;
			}
		}
		if (has_own) {
			p = own_pos;
		}
	}
	p            = clamp_pos(p, flow_.w, flow_.h, Area{0, 0, gw, gh});
	const int ox = sx + p.x;
	const int oy = sy + p.y;
	bar          = TileRect(ox, oy, flow_.w, flow_.h);
	grip         = vert ? TileRect(ox + m.pad, oy + m.pad - 1, flow_.w - 2 * m.pad, m.grip)
						: TileRect(ox + m.pad - 1, oy + m.pad, m.grip, flow_.h - 2 * m.pad);
	// Buttons in flow order: the flow places zone by zone, in the order the buttons were added.
	dividers.clear();
	int last_zone = -1;
	for (const auto& c : flow_.cells) {
		Button* target = nullptr;
		int     seen   = 0;
		for (auto& b : all) {
			if (b.zone == c.zone) {
				if (seen == c.index) {
					target = &b;
					break;
				}
				++seen;
			}
		}
		if (!target) {
			continue;
		}
		target->rect = TileRect(ox + c.x, oy + c.y, m.cell, m.cell);
		if (vert) {
			if (c.zone != last_zone && last_zone >= 0 && c.index == 0 && c.y > m.pad) {
				dividers.emplace_back(ox + c.x + 2, oy + c.y - m.zone_gap / 2, m.cell - 4, 1);
			}
		} else if (c.zone != last_zone && last_zone >= 0 && c.index == 0 && c.x > m.pad) {
			dividers.emplace_back(ox + c.x - m.zone_gap / 2, oy + c.y + 2, 1, m.cell - 4);
		}
		last_zone = c.zone;
	}
}

void Custom_bar::move_to(int gx, int gy, bool remember) {
	Game_window* gwin = window();
	Point        p    = clamp_pos({gx - area.x, gy - area.y}, bar.w, bar.h, Area{0, 0, area.w, area.h});
	own_pos           = p;
	has_own           = true;
	if (place != Place::own) {
		place = Place::own;
		config->set(game_key(game_name(), "place"), "own", remember);
	}
	if (remember) {
		config->set(pos_key(game_name(), Area{0, 0, area.w, area.h}), format_pos(p), true);
	}
	const TileRect was = bar;
	bar                = TileRect(area.x + p.x, area.y + p.y, bar.w, bar.h);
	has_changed        = true;
	repaint            = true;
	gwin->add_dirty(was);
	gwin->add_dirty(bar);
	// The layout moves every cell with the bar: do it now so the next paint is right.
	update_gump();
}

static const char* place_name(Place p) {
	return p == Place::dock ? "dock" : p == Place::reset ? "reset" : "own";
}

void Custom_bar::dock_to(Bar_dock::Edge e) {
	edge      = e;
	edge_seen = static_cast<int>(e);
	place     = Place::dock;
	config->set(game_key(game_name(), "edge"), Bar_dock::edge_name(e), true);
	config->set(game_key(game_name(), "place"), "dock", true);
	has_changed = true;
	update_gump();    // Lays the bar out on the edge, in the shape the edge gives it.
}

// A drag or a move ends. Floating with snap on: near an edge the bar docks there. Otherwise it stays where it is,
// remembered for this game area size.
void Custom_bar::end_move() {
	if (floating && snap_on) {
		const Bar_dock::Snap s
				= Bar_dock::snap({bar.x - area.x, bar.y - area.y}, bar.w, bar.h, Area{0, 0, area.w, area.h}, snap_distance);
		if (s.edge) {
			dock_to(*s.edge);
			return;
		}
	}
	move_to(bar.x, bar.y, true);
}

void Custom_bar::drop_move() {
	if (moving) {
		moving = false;
		end_move();
	}
}

bool Custom_bar::begin_move() {
	if (!floating || !visible() || bar.w <= 0) {
		return false;
	}
	if (!focused) {
		enter_focus();
	} else {
		// A window opened since the bar took the keyboard (a live window does): take it back.
		gumpman->set_kbd_focus(this);
	}
	moving       = true;
	move_place   = place;
	move_edge    = edge;
	move_pos     = {bar.x - area.x, bar.y - area.y};
	move_has_own = has_own;
	repaint      = true;
	window()->add_dirty(bar);
	return true;
}

void Custom_bar::nudge_move(int dx, int dy) {
	if (!moving) {
		return;
	}
	const Point p = Bar_dock::nudge({bar.x - area.x, bar.y - area.y}, dx, dy, bar.w, bar.h, Area{0, 0, area.w, area.h});
	move_to(area.x + p.x, area.y + p.y, false);
}

void Custom_bar::cancel_move() {
	if (!moving) {
		return;
	}
	moving    = false;
	place     = move_place;
	edge      = move_edge;
	edge_seen = static_cast<int>(edge);
	config->set(game_key(game_name(), "place"), place_name(place), false);
	config->set(game_key(game_name(), "edge"), Bar_dock::edge_name(edge), false);
	own_pos     = move_pos;
	has_own     = move_has_own;
	has_changed = true;
	update_gump();
}

TileRect Custom_bar::get_rect() const {
	return bar.w > 0 ? bar : TileRect(startx, starty, 320, 28);
}

bool Custom_bar::has_point(int x, int y) const {
	return get_rect().has_point(x, y);
}

int Custom_bar::hit(int gx, int gy) const {
	for (size_t i = 0; i < all.size(); ++i) {
		if (all[i].rect.has_point(gx, gy)) {
			return static_cast<int>(i);
		}
	}
	return -1;
}

int Custom_bar::slot_at(int gx, int gy) const {
	const int i = hit(gx, gy);
	return i >= 0 && all[i].zone == zone_quick && all[i].index >= 0 ? all[i].index : -1;
}

void Custom_bar::paint() {
	Game_window*   gwin = window();
	Shape_manager* sman = Shape_manager::get_instance();
	++paints;
	if (bar.w <= 0 || bar.h <= 0) {
		return;    // not laid out yet: nothing to draw
	}
	const uint32* base  = sman->get_translucency_argb();
	int           first = -1;
	int           last  = -1;
	for (int i = 0; base && i < 255; ++i) {
		if (base[i] != 0) {
			first = first < 0 ? i : first;
			last  = i;
		}
	}
	const unsigned char backing = static_cast<unsigned char>(first < 0 ? Shape_manager::get_special_pixel(BLACK_PIXEL) : first);
	const unsigned char plate   = static_cast<unsigned char>(first < 0 ? Shape_manager::get_special_pixel(BLACK_PIXEL) : last);
	const unsigned char line    = static_cast<unsigned char>(first < 0 ? Shape_manager::get_special_pixel(BLACK_PIXEL) : first + 1);
	const Look          look    = look_for(style_name, Mui::menu_opacity(100));
	// A native overlay pass takes the same drawing at the display's resolution, in the style's own colours.
	Hires_sink* const sink = Hires_sink::current();
	if (sink) {
		sink->set_index_colour(backing, look.backing);
		sink->set_index_colour(line, look.line);
		sink->set_index_colour(plate, look.plate);
	}
	auto fill = [&](unsigned char c, int x, int y, int w, int h) {
		local_to_screen(x, y);
		if (sink) {
			sink->fill_index(c, x, y, w, h);
		} else {
			gwin->get_win()->fill8(c, w, h, x, y);
		}
	};
	if (style_name != "classic") {
		// The backing, with cut corners, and a one pixel border in the plate colour.
		fill(line, bar.x, bar.y, bar.w, bar.h);
		fill(backing, bar.x + 1, bar.y + 1, bar.w - 2, bar.h - 2);
		for (int c = 0; c < look.corner; ++c) {
			const int cut = look.corner - c;
			for (int k = 0; k < cut; ++k) {
				const int xs[2] = {bar.x + k, bar.x + bar.w - 1 - k};
				for (const int xx : xs) {
					fill(255, xx, bar.y + c, 1, 1);
					fill(255, xx, bar.y + bar.h - 1 - c, 1, 1);
				}
			}
			ignore_unused_variable_warning(cut);
		}
	}
	// The grip: three short bars you can take hold of.
	if (grip.w > 0) {
		for (int g = 0; g < 3; ++g) {
			if (vertical()) {
				fill(line, grip.x + grip.w / 2 - 4 + g * 3, grip.y + 1, 1, grip.h - 2);
			} else {
				fill(line, grip.x + 1, grip.y + grip.h / 2 - 4 + g * 3, grip.w - 2, 1);
			}
		}
	}
	for (const auto& d : dividers) {
		fill(line, d.x, d.y, d.w, d.h);
	}
	for (size_t i = 0; i < all.size(); ++i) {
		const Button& b = all[i];
		// Quick slots sit in a small box.
		if (b.zone == zone_quick) {
			fill(line, b.rect.x + 1, b.rect.y + 1, b.rect.w - 2, 1);
			fill(line, b.rect.x + 1, b.rect.y + b.rect.h - 2, b.rect.w - 2, 1);
			fill(line, b.rect.x + 1, b.rect.y + 1, 1, b.rect.h - 2);
			fill(line, b.rect.x + b.rect.w - 2, b.rect.y + 1, 1, b.rect.h - 2);
		}
		if (b.shape >= 0) {
			ShapeID      id(b.shape, b.frame, static_cast<ShapeFile>(b.file));
			Shape_frame* fr = id.get_shape();
			if (fr) {
				int ix = b.rect.x + (b.rect.w - fr->get_width()) / 2 + fr->get_xleft();
				int iy = b.rect.y + (b.rect.h - fr->get_height()) / 2 + fr->get_yabove();
				local_to_screen(ix, iy);
				// Art larger than its cell (a spell's scroll) is clipped to the cell.
				int cx = b.rect.x;
				int cy = b.rect.y;
				local_to_screen(cx, cy);
				gwin->get_win()->set_clip(cx, cy, b.rect.w, b.rect.h);
				if (sink) {
					sink->set_clip(cx, cy, b.rect.w, b.rect.h);
				}
				if (!sink || !sink->shape(id, ix, iy, false)) {
					sman->paint_shape(ix, iy, fr);
				}
				// Art can have an outline, as on the stock bar, when the player turned it on.
				if (fr->is_rle() && gwin->get_outline_color() < NPIXCOLORS && b.zone != zone_quick && style_name == "classic") {
					sman->paint_outline(ix, iy, fr, gwin->get_outline_color());
				}
				gwin->get_win()->clear_clip();
				if (sink) {
					sink->clear_clip();
				}
				if (b.greyed) {
					// Dim it: the backing over every other pixel.
					for (int yy = 0; yy < b.rect.h; ++yy) {
						for (int xx = (yy & 1); xx < b.rect.w; xx += 2) {
							fill(backing, b.rect.x + xx, b.rect.y + yy, 1, 1);
						}
					}
				}
			}
		} else if (b.glyph == 1) {
			for (int g = 0; g < 3; ++g) {
				fill(line, b.rect.x + 5, b.rect.y + 6 + g * 4, b.rect.w - 10, 2);
			}
		} else if (b.glyph == 2 || b.glyph == 3) {
			const std::string t = b.glyph == 2 ? "C" : b.key;
			fill(plate, b.rect.x + 2, b.rect.y + b.rect.h / 2 - 5, b.rect.w - 4, 10);
			int tx = b.rect.x + (b.rect.w - sman->get_text_width(2, t.c_str())) / 2;
			int ty = b.rect.y + (b.rect.h - sman->get_text_height(2)) / 2;
			local_to_screen(tx, ty);
			if (sink) {
				sink->text(t.c_str(), tx, ty, sman->get_text_height(2));
			} else {
				sman->paint_text(2, t.c_str(), tx, ty);
			}
		}
		// The slot's key, and a count when there is more than one, on a small plate.
		if (b.zone == zone_quick && b.index >= 0) {
			fill(plate, b.rect.x + 2, b.rect.y + 2, sman->get_text_width(2, b.key.c_str()) + 2, sman->get_text_height(2));
			int tx = b.rect.x + 3;
			int ty = b.rect.y + 2;
			local_to_screen(tx, ty);
			if (sink) {
				sink->text(b.key.c_str(), tx, ty, sman->get_text_height(2));
			} else {
				sman->paint_text(2, b.key.c_str(), tx, ty);
			}
		}
		if (b.count > 1 && b.shape >= 0) {
			const std::string n  = std::to_string(b.count);
			const int         tw = sman->get_text_width(2, n.c_str());
			const int         th = sman->get_text_height(2);
			fill(plate, b.rect.x + b.rect.w - tw - 3, b.rect.y + b.rect.h - th - 2, tw + 2, th);
			int tx = b.rect.x + b.rect.w - tw - 2;
			int ty = b.rect.y + b.rect.h - th - 2;
			local_to_screen(tx, ty);
			if (sink) {
				sink->text(n.c_str(), tx, ty, th);
			} else {
				sman->paint_text(2, n.c_str(), tx, ty);
			}
		}
		if (static_cast<int>(i) == focus && focused) {
			const unsigned char ring = Shape_manager::get_special_pixel(HIT_PIXEL);
			fill(ring, b.rect.x, b.rect.y, b.rect.w, 1);
			fill(ring, b.rect.x, b.rect.y + b.rect.h - 1, b.rect.w, 1);
			fill(ring, b.rect.x, b.rect.y, 1, b.rect.h);
			fill(ring, b.rect.x + b.rect.w - 1, b.rect.y, 1, b.rect.h);
		}
	}
	gwin->set_painted();
}

bool Custom_bar::click_button(int index) {
	if (index < 0 || index >= static_cast<int>(all.size())) {
		return false;
	}
	const Button b = all[index];
	if (b.zone == zone_quick) {
		if (b.index < 0) {
			next_member();
			return true;
		}
		return use_quick(b.index);
	}
	const Def* d = def_of(b.id);
	if (d && d->tool) {
		for (size_t i = 0; i < tools.size(); ++i) {
			if (tools[i].id == b.id) {
				if (!tools[i].carried || !tools[i].first || !window()->main_actor_can_act()) {
					return false;
				}
				// As the inventory's Use does: the same call a double-click makes.
				window()->get_usecode()->init_conversation();
				tools[i].first->activate(1);
				has_changed = true;
				return true;
			}
		}
		return false;
	}
	if (b.greyed) {
		return false;
	}
	leave_focus();
	// The map item opens the world map when it is on; otherwise its stock action runs.
	if (b.id != "map" || !Mui::open_world_map()) {
		dispatch(b.action, b.activate_shape);
	}
	has_changed = true;
	return true;
}

void Custom_bar::focus_move(int delta) {
	if (all.empty()) {
		focus = -1;
		return;
	}
	const int n = static_cast<int>(all.size());
	focus       = focus < 0 ? (delta > 0 ? 0 : n - 1) : ((focus + delta) % n + n) % n;
	repaint     = true;
	window()->add_dirty(bar);
}

bool Custom_bar::activate_focus() {
	return click_button(focus);
}

void Custom_bar::enter_focus() {
	if (all.empty()) {
		return;
	}
	focused     = true;
	handles_kbd = true;
	gumpman->set_kbd_focus(this);
	if (focus < 0) {
		focus_move(1);
	}
	repaint = true;
	window()->add_dirty(bar);
}

void Custom_bar::leave_focus() {
	if (!focused) {
		return;
	}
	cancel_move();
	focused     = false;
	handles_kbd = false;
	gumpman->set_kbd_focus(nullptr);
	repaint = true;
	window()->add_dirty(bar);
}

bool Custom_bar::pad_navigable() const {
	return focused && !gumpman->modal_gump_mode();
}

bool Custom_bar::pad_action(Pad_logic::Win_action a) {
	using W = Pad_logic::Win_action;
	if (moving) {
		// Move mode: the d-pad nudges by a cell, A drops (and snaps), B puts the bar back.
		switch (a) {
		case W::left:
			nudge_move(-cell_size, 0);
			return true;
		case W::right:
			nudge_move(cell_size, 0);
			return true;
		case W::up:
			nudge_move(0, -cell_size);
			return true;
		case W::down:
			nudge_move(0, cell_size);
			return true;
		case W::confirm:
			drop_move();
			return true;
		case W::back:
			cancel_move();
			return true;
		default:
			return false;
		}
	}
	switch (a) {
	case W::left:
	case W::up:
		focus_move(-1);
		return true;
	case W::right:
	case W::down:
		focus_move(1);
		return true;
	case W::confirm:
		activate_focus();
		return true;
	case W::back:
		leave_focus();
		return true;
	default:
		return false;
	}
}

bool Custom_bar::handle_kbd_event(void* ev) {
	const auto* e = static_cast<const SDL_Event*>(ev);
	if (!focused || e->type != SDL_EVENT_KEY_DOWN) {
		return focused;    // While focused the bar takes the keys, so the world does not walk.
	}
	if (moving) {
		switch (e->key.key) {
		case SDLK_LEFT:
			nudge_move(-cell_size, 0);
			return true;
		case SDLK_RIGHT:
			nudge_move(cell_size, 0);
			return true;
		case SDLK_UP:
			nudge_move(0, -cell_size);
			return true;
		case SDLK_DOWN:
			nudge_move(0, cell_size);
			return true;
		case SDLK_RETURN:
		case SDLK_KP_ENTER:
		case SDLK_SPACE:
			drop_move();
			return true;
		case SDLK_ESCAPE:
			cancel_move();
			return true;
		default:
			return false;
		}
	}
	switch (e->key.key) {
	case SDLK_LEFT:
	case SDLK_UP:
		focus_move(-1);
		return true;
	case SDLK_RIGHT:
	case SDLK_DOWN:
		focus_move(1);
		return true;
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
	case SDLK_SPACE:
		activate_focus();
		return true;
	case SDLK_ESCAPE:
		leave_focus();
		return true;
	default:
		return false;
	}
}

int Custom_bar::handle_event(SDL_Event* event) {
	if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN && event->type != SDL_EVENT_MOUSE_BUTTON_UP) {
		return 0;
	}
	Game_window* gwin = window();
	int          x;
	int          y;
	gwin->get_win()->screen_to_game(event->button.x, event->button.y, gwin->get_fastmouse(), x, y);
	int barx = x;
	int bary = y;
	if (render_layer >= 0 && gwin->layer_is_visible(render_layer)) {
		gumpman->map_game_to_gump(this, x, y, barx, bary);
	}
	// A drag ends wherever the button comes up.
	if (event->type == SDL_EVENT_MOUSE_BUTTON_UP && dragging) {
		dragging = false;
		if (moved) {
			end_move();
		}
		moved = false;
		return 1;
	}
	if (gumpman->modal_gump_mode() || gwin->get_usecode()->in_usecode() || g_waiting_for_click || Notebook_gump::get_instance()) {
		return 0;
	}
	Gump* on_gump = gumpman->find_gump(x, y);
	if (!bar.has_point(barx, bary)) {
		pressed = -1;
		return 0;
	}
	if (on_gump && on_gump != this) {
		return 0;    // Do not click through a window.
	}
	const int i = hit(barx, bary);
	if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
		if (event->button.button == SDL_BUTTON_LEFT && i < 0 && grip.has_point(barx, bary)) {
			dragging = true;
			moved    = false;
			grab_x   = barx - bar.x;
			grab_y   = bary - bar.y;
			pressed  = -1;
			return 1;
		}
		pressed = event->button.button == SDL_BUTTON_LEFT ? i : -1;
		if (event->button.button == SDL_BUTTON_RIGHT && i >= 0 && all[i].zone == zone_quick && all[i].index >= 0) {
			clear_slot(all[i].index);
		}
		return 1;
	}
	if (event->button.button == SDL_BUTTON_LEFT && i >= 0 && i == pressed) {
		click_button(i);
	}
	pressed = -1;
	return 1;
}

bool Custom_bar::handle_motion(SDL_Event* event) {
	if (!dragging) {
		return false;
	}
	Game_window* gwin = window();
	int          x;
	int          y;
	gwin->get_win()->screen_to_game(event->motion.x, event->motion.y, gwin->get_fastmouse(), x, y);
	int barx = x;
	int bary = y;
	if (render_layer >= 0 && gwin->layer_is_visible(render_layer)) {
		gumpman->map_game_to_gump(this, x, y, barx, bary);
	}
	const int dx = barx - (bar.x + grab_x);
	const int dy = bary - (bar.y + grab_y);
	if (dx != 0 || dy != 0) {
		moved = true;
		move_to(bar.x + dx, bar.y + dy, false);
	}
	return true;
}

static std::string describe(const Custom_bar::Button& b) {
	std::ostringstream out;
	out << b.zone << ' ' << b.index << " id=" << b.id << " label=\"" << b.label << "\" count=" << b.count
		<< " greyed=" << (b.greyed ? "yes" : "no") << " key=" << b.key << " x=" << b.rect.x << " y=" << b.rect.y
		<< " w=" << b.rect.w << " h=" << b.rect.h;
	return out.str();
}

// ---- headless test commands ------------------------------------------------------------------
bool Custom_bar::run_command(const std::string& cmd, const std::string& rest) {
	if (cmd != "shortbar") {
		return false;
	}
	std::istringstream args(rest);
	std::string        sub;
	args >> sub;
	auto report = [&](bool ok, const std::string& what, const std::string& got) {
		Mui_selftest::report(ok, "shortbar " + what, got);
	};
	if (sub == "hires") {
		// hires clear | paint | game-area W H | facestats on|off | expect-passes yes|no | expect-sprites yes|no | expect-fallbacks
		// yes|no
		//       | expect-scale N | expect-rect W H | expect-gamelayer-empty
		std::string what;
		args >> what;
		const auto& r = Hires_overlay::report();
		if (what == "clear") {
			Hires_overlay::clear_report();
		} else if (what == "paint") {
			window()->set_all_dirty();
			window()->paint();
		} else if (what == "game-area") {
			// game-area W H, with or without the custom bar (as shortbar game-area)
			int w = 320;
			int h = 200;
			args >> w >> h;
			Image_window* iw = window()->get_win();
			window()->resized(
					unsigned(iw->get_display_width()), unsigned(iw->get_display_height()), false, unsigned(w), unsigned(h),
					unsigned(iw->get_scale_factor()), unsigned(iw->get_scaler()), iw->get_fill_mode(),
					unsigned(iw->get_fill_scaler()));
			window()->set_all_dirty();
		} else if (what == "facestats") {
			std::string onoff;
			args >> onoff;
			if (onoff == "on") {
				Face_stats::CreateGump();
			} else {
				Face_stats::RemoveGump();
			}
		} else if (what == "facestats-mode") {
			// facestats-mode N: advance the party display to this mode (0-4)
			int n = 0;
			args >> n;
			for (int i = 0; i < 6 && Face_stats::get_state() != n; ++i) {
				Face_stats::AdvanceState();
			}
			report(Face_stats::get_state() == n, rest, std::to_string(Face_stats::get_state()));
		} else if (what == "party-leave") {
			// party-leave NPC...: take these NPCs out of the party
			long npc = 0;
			while (args >> npc) {
				if (Actor* a = Game_window::get_instance()->get_npc(npc)) {
					Game_window::get_instance()->get_party_man()->remove_from_party(a);
				}
			}
		} else if (what == "expect-native-visible") {
			// expect-native-visible PART yes|no
			int         part = 0;
			std::string want;
			args >> part >> want;
			const int n = Hires_overlay::visible_layers(part);
			report((n > 0) == (want == "yes"), rest, std::to_string(n));
		} else if (what == "expect-passes" || what == "expect-sprites" || what == "expect-fallbacks") {
			std::string want;
			args >> want;
			const int n = what == "expect-passes" ? r.passes : what == "expect-sprites" ? r.sprites : r.fallbacks;
			report((n > 0) == (want == "yes"), rest, std::to_string(n));
		} else if (what == "report") {
			// Print the passes and their time (for the doc's timings).
			std::cout << "MUI-TEST info shortbar hires " << r.passes << " passes, " << (r.passes ? r.total_us / r.passes : 0)
					  << " us mean, " << r.max_us << " us max, " << r.sprites << " sprites, " << r.fallbacks
					  << " scaled from game art, layer " << r.dw << "x" << r.dh << std::endl;
		} else if (what == "expect-scale") {
			int n = 0;
			args >> n;
			report(r.scale == n, rest, std::to_string(r.scale));
		} else if (what == "expect-rect") {
			int w = 0;
			int h = 0;
			args >> w >> h;
			report(r.dw > 0 && r.dh > 0 && (w <= 0 || r.dw == w) && (h <= 0 || r.dh == h), rest,
				   std::to_string(r.dw) + "x" + std::to_string(r.dh));
		} else {
			report(false, rest, "unknown hires command");
		}
		return true;
	}
	Custom_bar* bar = get();
	if (sub == "expect-present") {
		std::string want;
		args >> want;
		report((bar != nullptr) == (want == "yes"), rest, bar ? "present" : "absent");
		return true;
	}
	if (sub == "expect-stock") {
		// The stock shortcut bar, and not the custom bar, is the one on screen.
		std::string want;
		args >> want;
		const bool stock = g_shortcutBar && !bar;
		report(stock == (want == "yes"), rest, stock ? "stock bar" : bar ? "custom bar" : "none");
		return true;
	}
	if (sub == "stock") {
		// stock on|off: the shortcut bar option (a test helper).
		std::string onoff;
		args >> onoff;
		window()->set_shortcutbar(onoff == "on" ? 2 : 0);
		return true;
	}
	if (sub == "expect-saved") {
		std::string want;
		args >> want;
		const bool have = U7exists(GAMEDAT_SHORTCUTBAR);
		report(have == (want == "yes"), rest, have ? "yes" : "no");
		return true;
	}
	if (sub == "sync") {
		sync();
		return true;
	}
	if (sub == "write-slots") {
		// The write a save makes (Game_window::write).
		save_slots();
		return true;
	}
	if (sub == "load-slots") {
		// The read a game load makes (Game_window::setup_game).
		load_slots();
		return true;
	}
	if (sub == "reload") {
		// What loading a game or restarting does: the bar is built again from the config alone.
		window()->get_gump_man()->close_gump(g_shortcutBar);
		g_shortcutBar = wanted() ? new Custom_bar() : new ShortcutBar_gump(0, 0);
		window()->set_all_dirty();
		return true;
	}
	if (sub == "game") {
		// game NAME: the game key the choices are saved under.
		std::string want;
		args >> want;
		report(game_name() == want, rest, game_name());
		return true;
	}
	if (!bar) {
		report(false, rest, "no custom bar");
		return true;
	}
	bar->update_gump();
	if (sub == "update") {
		bar->has_changed = true;
		bar->update_gump();
	} else if (sub == "dump") {
		std::cout << "MUI-TEST info shortbar npc " << bar->selected_npc() << " style " << bar->style_name << " at " << bar->bar.x
				  << ',' << bar->bar.y << ' ' << bar->bar.w << 'x' << bar->bar.h << " area " << bar->area.w << 'x' << bar->area.h
				  << " place " << static_cast<int>(bar->place) << std::endl;
		for (size_t i = 0; i < bar->all.size(); ++i) {
			std::cout << "MUI-TEST info shortbar " << i << ' ' << describe(bar->all[i]) << std::endl;
		}
		for (const auto& t : bar->tools) {
			std::cout << "MUI-TEST info shortbar tool " << t.id << " carried=" << (t.carried ? "yes" : "no") << " count=" << t.count
					  << " by \"" << t.carrier << '"' << std::endl;
		}
	} else if (sub == "expect-zone") {
		// expect-zone menu|game|play id,id,...  (the icons showing, in order; "-" for none)
		std::string zone;
		std::string list;
		args >> zone >> list;
		const int   z = zone == "menu" ? zone_menu : zone == "game" ? zone_game : zone == "play" ? zone_play : zone_quick;
		std::string got;
		for (const auto& b : bar->all) {
			if (b.zone == z && b.index >= 0) {
				got += (got.empty() ? "" : ",") + b.id;
			}
		}
		if (z == zone_quick) {
			got = std::to_string(std::count_if(bar->all.begin(), bar->all.end(), [](const Button& b) {
				return b.zone == zone_quick && b.index >= 0;
			}));
		}
		report(got == (list == "-" ? "" : list), rest, got.empty() ? "-" : got);
	} else if (sub == "expect-greyed") {
		// expect-greyed ID yes|no
		std::string id;
		std::string want;
		args >> id >> want;
		std::string got = "absent";
		for (const auto& b : bar->all) {
			if (b.id == id) {
				got = b.greyed ? "yes" : "no";
			}
		}
		report(got == want, rest, got);
	} else if (sub == "expect-count") {
		// expect-count ID N
		std::string id;
		int         n = -1;
		args >> id >> n;
		int got = -2;
		for (const auto& b : bar->all) {
			if (b.id == id) {
				got = b.count;
			}
		}
		report(got == n, rest, std::to_string(got));
	} else if (sub == "click") {
		std::string id;
		args >> id;
		bool used = false;
		for (size_t i = 0; i < bar->all.size(); ++i) {
			if (bar->all[i].id == id) {
				used = bar->click_button(static_cast<int>(i));
			}
		}
		report(used, rest, used ? "used" : "not used");
	} else if (sub == "move") {
		// move X Y: drag the grip so the bar's top left is at X,Y of the game area, and let go.
		int x = 0;
		int y = 0;
		args >> x >> y;
		bar->dragging = true;
		bar->move_to(bar->area.x + x, bar->area.y + y, false);
		bar->dragging = false;
		bar->move_to(bar->bar.x, bar->bar.y, true);
	} else if (sub == "drag") {
		// drag X Y: take hold of the grip, move so the bar's top left is at X,Y of the game area, let go (it snaps
		// to an edge in floating mode with snap on).
		int x = 0;
		int y = 0;
		args >> x >> y;
		bar->dragging = true;
		bar->moved    = true;
		bar->move_to(bar->area.x + x, bar->area.y + y, false);
		bar->dragging = false;
		bar->moved    = false;
		bar->end_move();
	} else if (sub == "dock") {
		// dock EDGE: the Dock edge row (a config change and the sync the Options window makes).
		std::string e;
		args >> e;
		bar->dock_to(Bar_dock::edge_from(e));
	} else if (sub == "expect-mode") {
		std::string want;
		args >> want;
		report(bar->floating == (want == "floating"), rest, bar->floating ? "floating" : "fixed");
	} else if (sub == "expect-edge") {
		std::string want;
		args >> want;
		report(want == Bar_dock::edge_name(bar->edge), rest, Bar_dock::edge_name(bar->edge));
	} else if (sub == "expect-orient") {
		std::string want;
		args >> want;
		report(bar->vertical() == (want == "vertical"), rest, bar->vertical() ? "vertical" : "horizontal");
	} else if (sub == "expect-docked") {
		// expect-docked EDGE: the bar is against that edge of the game area, centred along it.
		std::string e;
		args >> e;
		const Bar_dock::Edge want = Bar_dock::edge_from(e);
		const Point          at   = Bar_dock::dock_at(want, bar->bar.w, bar->bar.h, Area{0, 0, bar->area.w, bar->area.h});
		const int            gx   = bar->bar.x - bar->area.x;
		const int            gy   = bar->bar.y - bar->area.y;
		report(bar->place == Place::dock && gx == at.x && gy == at.y, rest, std::to_string(gx) + "," + std::to_string(gy));
	} else if (sub == "expect-place") {
		std::string want;
		args >> want;
		report(want == place_name(bar->place), rest, place_name(bar->place));
	} else if (sub == "expect-moving") {
		std::string want;
		args >> want;
		report(bar->moving == (want == "yes"), rest, bar->moving ? "yes" : "no");
	} else if (sub == "move-mode") {
		// move-mode begin|key left|right|up|down|enter|escape|toggle: SHORTCUT_BAR_MOVE and its keys.
		std::string what;
		args >> what;
		if (what == "begin") {
			const bool ok = bar->begin_move();
			report(ok == (rest.find("refused") == std::string::npos), rest, ok ? "moving" : "refused");
		} else if (what == "action") {
			const int params[c_maxparams] = {-1, -1, -1, -1};
			if (auto func = GetExultAction("SHORTCUT_BAR_MOVE")) {
				func(params);
			}
		} else if (what == "key") {
			std::string k;
			args >> k;
			SDL_Event ev;
			SDL_zero(ev);
			ev.type    = SDL_EVENT_KEY_DOWN;
			ev.key.key = k == "left"    ? SDLK_LEFT
						 : k == "right" ? SDLK_RIGHT
						 : k == "up"    ? SDLK_UP
						 : k == "down"  ? SDLK_DOWN
						 : k == "enter" ? SDLK_RETURN
										: SDLK_ESCAPE;
			gumpman->handle_kbd_event(&ev);
		} else if (what == "pad") {
			std::string a;
			args >> a;
			gumpman->send_pad_action(
					a == "left"      ? Pad_logic::Win_action::left
					: a == "right"   ? Pad_logic::Win_action::right
					: a == "up"      ? Pad_logic::Win_action::up
					: a == "down"    ? Pad_logic::Win_action::down
					: a == "confirm" ? Pad_logic::Win_action::confirm
									 : Pad_logic::Win_action::back);
		}
	} else if (sub == "expect-pos") {
		// expect-pos X Y: relative to the game area.
		int x = 0;
		int y = 0;
		args >> x >> y;
		const int gx = bar->bar.x - bar->area.x;
		const int gy = bar->bar.y - bar->area.y;
		report(gx == x && gy == y, rest, std::to_string(gx) + "," + std::to_string(gy));
	} else if (sub == "game-area") {
		// game-area W H: another game area size on the same display.
		int w = 320;
		int h = 200;
		args >> w >> h;
		Image_window* iw = window()->get_win();
		window()->resized(
				unsigned(iw->get_display_width()), unsigned(iw->get_display_height()), false, unsigned(w), unsigned(h),
				unsigned(iw->get_scale_factor()), unsigned(iw->get_scaler()), iw->get_fill_mode(), unsigned(iw->get_fill_scaler()));
		window()->set_all_dirty();
	} else if (sub == "expect-pos-top" || sub == "expect-pos-default") {
		// Docked to the top edge, or at the default place, for the bar's size.
		const Area  a    = Area{0, 0, bar->area.w, bar->area.h};
		const Point want = sub == "expect-pos-top" ? dock_pos(bar->bar.w, a) : default_pos(bar->bar.w, a);
		const int   gx   = bar->bar.x - bar->area.x;
		const int   gy   = bar->bar.y - bar->area.y;
		report(gx == want.x && gy == want.y, sub, std::to_string(gx) + "," + std::to_string(gy));
	} else if (sub == "expect-area-at-most") {
		int most = 0;
		args >> most;
		report(bar->bar.w * bar->bar.h <= most, rest, std::to_string(bar->bar.w) + "x" + std::to_string(bar->bar.h));
	} else if (sub == "expect-inside") {
		const bool ok = bar->bar.x >= bar->area.x && bar->bar.y >= bar->area.y
						&& bar->bar.x + bar->bar.w <= bar->area.x + bar->area.w
						&& bar->bar.y + bar->bar.h <= bar->area.y + bar->area.h;
		report(ok, rest, ok ? "inside" : "outside");
	} else if (sub == "expect-saved-pos") {
		// expect-saved-pos X Y|none: the position kept for this game area.
		std::string a;
		std::string b;
		args >> a >> b;
		Point      p;
		const bool have = parse_pos(cfg_string(pos_key(game_name(), Area{0, 0, bar->area.w, bar->area.h}), ""), p);
		const bool ok   = a == "none" ? !have : have && p.x == std::stoi(a) && p.y == std::stoi(b);
		report(ok, rest, have ? format_pos(p) : "none");
	} else if (sub == "expect-rows") {
		int n = 0;
		args >> n;
		std::set<int> ys;
		for (const auto& b : bar->all) {
			ys.insert(b.rect.y);
		}
		report(static_cast<int>(ys.size()) == n, rest, std::to_string(ys.size()));
	} else if (sub == "expect-backing-alpha") {
		// expect-backing-alpha STYLE PCT: the backing's alpha for a style at a window opacity.
		std::string style;
		int         pct = 100;
		args >> style >> pct;
		const uint32 a   = look_for(style, pct).backing >> 24;
		std::string  got = std::to_string(a);
		bool         ok  = false;
		if (style == "classic") {
			ok = a <= 2;    // no backing
		} else {
			ok = a > 0 && a == static_cast<uint32>(std::max(1, (style == "ultima" ? 150 : 140) * pct / 100));
		}
		report(ok, rest, got);
	} else if (sub == "expect-style") {
		std::string want;
		args >> want;
		report(bar->style_name == want, rest, bar->style_name);
	} else if (sub == "expect-grip") {
		// The grip is on the bar and is not an icon.
		const bool ok = bar->grip.w > 0 && bar->bar.has_point(bar->grip.x, bar->grip.y)
						&& std::none_of(bar->all.begin(), bar->all.end(), [&](const Button& b) {
							   return b.rect.has_point(bar->grip.x + 1, bar->grip.y + 1);
						   });
		report(ok, rest, ok ? "grip" : "no grip");
	} else if (sub == "use-quick") {
		int         n = 0;
		std::string how;
		args >> n >> how;
		const bool ok = bar->use_quick(n - 1);
		report(ok == (how != "refused"), rest, ok ? "used" : "not used");
	} else if (sub == "assign") {
		int         n = 0;
		std::string kind;
		int         a = 0;
		int         b = -1;
		args >> n >> kind >> a >> b;
		const bool ok = kind == "item" ? bar->assign_item(n - 1, a, b) : bar->assign_spell(n - 1, a);
		report(ok, rest, ok ? "assigned" : "refused");
	} else if (sub == "clear-all") {
		g_slots.clear_all();
		bar->refresh();
	} else if (sub == "clear") {
		int n = 0;
		args >> n;
		bar->clear_slot(n - 1);
	} else if (sub == "expect-slot") {
		int         n = 0;
		std::string kind;
		args >> n >> kind;
		Game_quick_world world;
		const Slot_view  v  = g_slots.view_slot(bar->selected_npc(), n - 1, world);
		bool             ok = kind == "empty" ? v.ref.kind == Quick_ref::empty : false;
		if (kind == "item" || kind == "spell") {
			int number = 0;
			args >> number;
			ok = kind == "item" ? v.ref.kind == Quick_ref::item && v.ref.shape == number
								: v.ref.kind == Quick_ref::spell && v.ref.spell_id == number;
		}
		std::string word;
		while (args >> word) {
			if (word == "count") {
				int c = 0;
				args >> c;
				ok = ok && v.count == c;
			} else if (word == "usable") {
				std::string yn;
				args >> yn;
				ok = ok && v.usable == (yn == "yes");
			}
		}
		report(ok, rest,
			   "kind=" + std::to_string(v.ref.kind) + " count=" + std::to_string(v.count) + (v.usable ? " usable" : " not usable")
					   + " " + v.reason);
	} else if (sub == "drop") {
		// drop SLOT SHAPE FRAME: an item dropped on a quick slot, as the drag code does it.
		int slot  = 0;
		int shape = 0;
		int frame = -1;
		args >> slot >> shape >> frame;
		const TileRect r = bar->all.empty() ? TileRect() : TileRect();
		ignore_unused_variable_warning(r);
		int hitslot = -1;
		for (const auto& b : bar->all) {
			if (b.zone == zone_quick && b.index == slot - 1) {
				hitslot = bar->slot_at(b.rect.x + 2, b.rect.y + 2);
			}
		}
		const bool ok = hitslot >= 0 && bar->assign_item(hitslot, shape, frame);
		report(ok, rest, ok ? "assigned" : "no such slot");
	} else if (sub == "ctrl-spell") {
		// ctrl-spell SPELL yes|no: a Ctrl-click on a spell, as Spellbook_gump::do_spell sees it; yes if a slot took it.
		int         spell = 0;
		std::string want;
		args >> spell >> want;
		const SDL_Keymod old = SDL_GetModState();
		SDL_SetModState(static_cast<SDL_Keymod>(old | SDL_KMOD_LCTRL));
		const bool took = capture_spell(spell);
		SDL_SetModState(old);
		report(took == (want == "yes"), rest, took ? "captured" : "stock cast");
	} else if (sub == "drop-on") {
		// drop-on menu|game|play|quick INDEX SHAPE FRAME yes|no: an item dropped on the INDEXth button of a zone (1-based),
		// as drag.cc offers it; yes if a quick slot took it.
		std::string zone;
		int         index = 0;
		int         shape = 0;
		int         frame = 0;
		std::string want;
		args >> zone >> index >> shape >> frame >> want;
		const int z    = zone == "menu" ? zone_menu : zone == "game" ? zone_game : zone == "play" ? zone_play : zone_quick;
		int       seen = 0;
		bool      took = false;
		bool      hit  = false;
		for (const auto& b : bar->all) {
			if (b.zone == z && b.index >= 0 && ++seen == index) {
				hit  = true;
				took = capture_drop(b.rect.x + b.rect.w / 2, b.rect.y + b.rect.h / 2, shape, frame);
				break;
			}
		}
		report(hit && took == (want == "yes"), rest, !hit ? "no such button" : took ? "slot took it" : "stock drop");
	} else if (sub == "select") {
		int npc = -1;
		args >> npc;
		bar->select_member(npc);
		bar->update_gump();
	} else if (sub == "next-member") {
		bar->next_member();
		bar->update_gump();
	} else if (sub == "expect-selected") {
		int npc = -1;
		args >> npc;
		report(bar->selected_npc() == npc, rest, std::to_string(bar->selected_npc()));
	} else if (sub == "focus") {
		std::string what;
		args >> what;
		if (what == "enter") {
			bar->enter_focus();
			report(bar->focused, rest, bar->focused ? "focused" : "not focused");
		} else if (what == "leave") {
			bar->leave_focus();
		} else if (what == "next") {
			bar->focus_move(1);
		} else if (what == "prev") {
			bar->focus_move(-1);
		} else if (what == "activate") {
			const bool ok = bar->activate_focus();
			report(ok, rest, ok ? "activated" : "nothing to activate");
		} else if (what == "expect-on") {
			std::string id;
			args >> id;
			const bool ok = bar->focus >= 0 && bar->focus < static_cast<int>(bar->all.size()) && bar->all[bar->focus].id == id;
			report(ok, rest, bar->focus >= 0 ? bar->all[bar->focus].id : "none");
		} else if (what == "expect-pad") {
			// expect-pad yes|no: the pad's window actions go to the bar.
			std::string want;
			args >> want;
			Gump* g = gumpman->pad_gump();
			report((g == bar) == (want == "yes"), rest, g == bar ? "yes" : "no");
		} else if (what == "pad") {
			// pad left|right|confirm|back: a window action, as the controller sends it.
			std::string a;
			args >> a;
			const Pad_logic::Win_action act = a == "left"    ? Pad_logic::Win_action::left
											  : a == "right" ? Pad_logic::Win_action::right
											  : a == "back"  ? Pad_logic::Win_action::back
															 : Pad_logic::Win_action::confirm;
			gumpman->send_pad_action(act);
		} else if (what == "key") {
			// key left|right|enter|escape: a key as the main loop hands it to the keyboard focus.
			std::string k;
			args >> k;
			SDL_Event ev;
			SDL_zero(ev);
			ev.type         = SDL_EVENT_KEY_DOWN;
			ev.key.key      = k == "left" ? SDLK_LEFT : k == "right" ? SDLK_RIGHT : k == "enter" ? SDLK_RETURN : SDLK_ESCAPE;
			const bool took = gumpman->handle_kbd_event(&ev);
			report(took, rest, took ? "taken" : "not taken");
		} else if (what == "expect-walk") {
			// Every button is reached by moving focus alone, and the walk comes back to its start.
			bar->focus = -1;
			std::set<int> seen;
			for (size_t i = 0; i < bar->all.size(); ++i) {
				bar->focus_move(1);
				seen.insert(bar->focus);
			}
			report(seen.size() == bar->all.size() && !seen.empty(), rest,
				   std::to_string(seen.size()) + " of " + std::to_string(bar->all.size()));
		}
	} else if (sub == "paints") {
		std::string what;
		args >> what;
		static int stored = 0;
		if (what == "store") {
			stored = bar->paints;
		} else if (what == "expect-same") {
			report(bar->paints == stored, rest, std::to_string(bar->paints - stored) + " repaints");
		} else if (what == "expect-more") {
			report(bar->paints > stored, rest, std::to_string(bar->paints - stored) + " repaints");
		}
	} else if (sub == "expect-min-hit") {
		int min = 0;
		args >> min;
		bool ok = !bar->all.empty();
		for (const auto& b : bar->all) {
			ok = ok && b.rect.w >= min && b.rect.h >= min;
		}
		report(ok, rest, std::to_string(bar->all.empty() ? 0 : bar->all[0].rect.w) + " wide");
	} else if (sub == "expect-no-overlap") {
		bool ok = true;
		for (size_t i = 0; i < bar->all.size(); ++i) {
			ok = ok && bar->bar.has_point(bar->all[i].rect.x, bar->all[i].rect.y);
			for (size_t j = i + 1; j < bar->all.size(); ++j) {
				const TileRect& a = bar->all[i].rect;
				const TileRect& b = bar->all[j].rect;
				ok                = ok && !(a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h);
			}
		}
		report(ok, rest, ok ? "none overlap" : "overlap");
	} else if (sub == "key") {
		int n = 0;
		args >> n;
		SDL_Event ev;
		SDL_zero(ev);
		ev.type            = SDL_EVENT_KEY_DOWN;
		ev.key.key         = static_cast<SDL_Keycode>(SDLK_0 + n);
		ev.key.mod         = SDL_KMOD_NONE;
		const bool handled = keybinder->HandleEvent(ev);
		ev.type            = SDL_EVENT_KEY_UP;
		keybinder->HandleEvent(ev);
		report(handled, rest, handled ? "handled" : "not bound");
	} else if (sub == "paint") {
		window()->set_all_dirty();
		window()->paint();
	} else if (sub == "expect-dirty") {
		std::string want;
		args >> want;
		const bool dirty = bar->has_changed || bar->needs_render();
		report(dirty == (want == "yes"), rest, dirty ? "yes" : "no");
	} else if (sub == "cheats") {
		std::string onoff;
		args >> onoff;
		cheat.set_enabled(onoff == "on");
		bar->refresh();
	} else if (sub == "expect-idle") {
		const bool busy = window()->get_usecode()->in_usecode();
		report(!busy, rest, busy ? "usecode running" : "idle");
	} else if (sub == "expect-npc-flag") {
		int         npc = -1;
		int         flg = 0;
		std::string onoff;
		args >> npc >> flg >> onoff;
		Actor*     a  = actor_of(npc);
		const bool on = a && a->get_flag(flg);
		report(a && on == (onoff == "on"), rest, !a ? "no such NPC" : on ? "on" : "off");
	} else {
		report(false, rest, "unknown shortbar command");
	}
	return true;
}
