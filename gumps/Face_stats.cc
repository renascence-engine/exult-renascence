/*
Copyright (C) 2001-2025 The Exult Team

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

#include "Face_stats.h"

#include "Face_button.h"
#include "Gump_manager.h"
#include "Paperdoll_gump.h"
#include "Valuables_purse.h"
#include "actors.h"
#include "cheat.h"
#include "combat_opts.h"
#include "exult_flx.h"
#include "game.h"
#include "gamewin.h"
#include "palette.h"
#include "party.h"
#include "shapeid.h"

#define PALETTE_INDEX_RED   22
#define PALETTE_INDEX_GREEN 64
#define PALETTE_INDEX_BLUE  79

#define PORTRAIT_NUM_MODES 5

// Returns true if the actor has usable paperdoll info.
// Suppress face stats when no paperdoll data has been loaded
// (e.g. a new custom game).
static bool has_paperdoll_info(Actor* a) {
	if (a->get_info().get_npc_paperdoll()) {
		return true;
	}
	const Shape_info& inf1 = ShapeID::get_info(a->get_sexed_coloured_shape());
	if (inf1.get_npc_paperdoll()) {
		return true;
	}
	const Shape_info& inf2 = ShapeID::get_info(a->get_shape_real());
	return inf2.get_npc_paperdoll_safe(a->get_type_flag(Actor::tf_sex)) != nullptr;
}

#define PORTRAIT_WIDTH  40
#define PORTRAIT_HEIGHT 35

// Frames for the Badge shape
enum BadgeFrames {
	ASLEEP = 0,
	POISONED,
	CHARMED,
	HUNGRY,
	PROTECTED,
	CURSED,
	PARALYZED,
	FREEZING,
	NUM_BADGES
};

class Stat_bar : public Gump_button {
	Actor*        actor;
	int           prop;
	int           prop_max;
	unsigned char colour;

	int val;
	int max_val;

public:
	Stat_bar(Gump* par, int px, int py, Actor* a, int s, int m, unsigned char c);
	void double_clicked(int x, int y) override;
	void paint() override;

	bool activate(MouseButton button) override {
		return button == MouseButton::Left;
	}

	bool push(MouseButton button) override {
		return button == MouseButton::Left;
	}

	void unpush(MouseButton button) override {
		ignore_unused_variable_warning(button);
	}

	// update dirty region, if required
	void update_widget() override;

	bool is_draggable() const override {
		return false;
	}
};

Stat_bar::Stat_bar(Gump* par, int px, int py, Actor* a, int s, int m, unsigned char c)
		: Gump_button(par, EXULT_FLX_HP_BAR_SHP, px, py, SF_EXULT_FLX), actor(a), prop(s), prop_max(m), colour(c), val(-256),
		  max_val(-256) {
	gwin->add_dirty(get_rect());
	val     = actor->get_effective_prop(prop);
	max_val = actor->get_effective_prop(prop_max);
}

void Stat_bar::double_clicked(int x, int y) {
	ignore_unused_variable_warning(x, y);
	gumpman->add_gump(actor, game->get_shape("gumps/statsdisplay"));
}

/*
 *  Paint on screen.
 */

void Stat_bar::paint() {
	Gump_button::paint();

	if (Hires_sink* sink = Hires_sink::current()) {
		int px = x;
		int py = y;
		if (parent) {
			px += parent->get_x();
			py += parent->get_y();
		}
		sink->stat_bar(colour, val, max_val, px, py, 32, 3);
		return;
	}
	int width = (val * 32) / (max_val ? max_val : 1);

	if (width > 0) {
		if (width > 32) {
			width = 32;
		}

		int px = x;
		int py = y;

		if (parent) {
			px += parent->get_x();
			py += parent->get_y();
		}

		gwin->get_win()->fill8(colour, width, 3, px, py);
	}
}

/*
 *  Update Dirty Region
 */

void Stat_bar::update_widget() {
	if (val != actor->get_effective_prop(prop) || max_val != actor->get_effective_prop(prop_max)) {
		gwin->add_dirty(get_rect());
	}

	val     = actor->get_effective_prop(prop);
	max_val = actor->get_effective_prop(prop_max);
}

/*
 *  Portrait_button
 */

class Portrait_button : public Face_button {
protected:
	Stat_bar* hp;      // Bar for HP
	Stat_bar* mana;    // Bar for MANA
	bool      hit;
	bool      pois;
	bool      prot;
	bool      para;
	bool      charm;
	bool      curse;
	bool      freezing;
	bool      hungry;
	bool      asleep;

public:
	Portrait_button(Gump* par, int px, int py, Actor* a);
	~Portrait_button() override;
	void double_clicked(int x, int y) override;
	void paint() override;
	void paintBadge(int frame, int position);

	// update dirty region, if required
	void update_widget() override;

	Gump_button* on_button(int mx, int my) override;

	TileRect get_rect() const override;

	bool is_draggable() const override {
		return false;
	}
};

Portrait_button::Portrait_button(Gump* par, int px, int py, Actor* a)
		: Face_button(par, px + 14, py - 20, a), hp(nullptr), mana(nullptr) {
	hp = new Stat_bar(par, px + 4, py - 10, a, Actor::health, Actor::strength, PALETTE_INDEX_RED);

	if (actor->get_effective_prop(Actor::magic) > 0) {
		mana = new Stat_bar(par, px + 4, py - 5, a, Actor::mana, Actor::magic, PALETTE_INDEX_BLUE);
	}

	hit      = actor->was_hit();
	pois     = actor->get_flag(Obj_flags::poisoned);
	prot     = actor->get_flag(Obj_flags::protection);
	para     = actor->get_flag(Obj_flags::paralyzed);
	charm    = actor->get_flag(Obj_flags::charmed);
	curse    = actor->get_flag(Obj_flags::cursed);
	freezing = actor->get_flag(Obj_flags::freeze);
	hungry   = actor->get_property(static_cast<int>(Actor::food_level)) <= 9;
	asleep   = actor->get_flag(Obj_flags::asleep);

	gwin->add_dirty(get_rect());
}

Portrait_button::~Portrait_button() {
	delete hp;
	delete mana;
}

void Portrait_button::double_clicked(int x, int y) {
	if (hp && hp->on_button(x, y)) {
		hp->double_clicked(x, y);
	} else if (mana && mana->on_button(x, y)) {
		mana->double_clicked(x, y);
	} else if (Combat::is_paused() && gwin->in_combat()) {
		int ax = 0, ay = 0;
		gwin->get_shape_location(actor, ax, ay);
		gwin->paused_combat_select(ax, ay);
	} else if (actor->can_act_charmed()) {
		actor->show_inventory();
	}
}

Gump_button* Portrait_button::on_button(int x, int y) {
	Gump_button* ret = nullptr;
	if (hp && (ret = hp->on_button(x, y))) {
		return ret;
	} else if (mana && (ret = mana->on_button(x, y))) {
		return ret;
	} else {
		return Face_button::on_button(x, y);
	}
}

void Portrait_button::update_widget() {
	Face_button::update_widget();
	if (hp) {
		hp->update_widget();
	}
	if (mana) {
		mana->update_widget();
	}

	if (hit != actor->was_hit() || pois != actor->get_flag(Obj_flags::poisoned) || prot != actor->get_flag(Obj_flags::protection)
		|| para != actor->get_flag(Obj_flags::paralyzed) || charm != actor->get_flag(Obj_flags::charmed)
		|| curse != actor->get_flag(Obj_flags::cursed) || freezing != actor->get_flag(Obj_flags::freeze)
		|| hungry != (actor->get_property(static_cast<int>(Actor::food_level)) <= 9)
		|| asleep != actor->get_flag(Obj_flags::asleep)) {
		TileRect r = get_rect();
		gwin->add_dirty(r);
		hit      = actor->was_hit();
		pois     = actor->get_flag(Obj_flags::poisoned);
		prot     = actor->get_flag(Obj_flags::protection);
		para     = actor->get_flag(Obj_flags::paralyzed);
		charm    = actor->get_flag(Obj_flags::charmed);
		curse    = actor->get_flag(Obj_flags::cursed);
		freezing = actor->get_flag(Obj_flags::freeze);
		hungry   = actor->get_property(static_cast<int>(Actor::food_level)) <= 9;
		asleep   = actor->get_flag(Obj_flags::asleep);
		r        = get_rect();
		gwin->add_dirty(r);
	}
}

/*
 *  Paint on screen.
 */

void Portrait_button::paint() {
	Face_button::paint();
	Shape_frame* s = get_shape();
	if (s) {
		int sx = 0;
		int sy = 0;
		local_to_screen(sx, sy);
		// A native overlay pass draws the outline itself, from the same sprite as the face.
		auto outline = [&](Pixel_colors pix) {
			Hires_sink* sink = Hires_sink::current();
			if (!sink || !sink->outline(*this, sx, sy, Shape_manager::get_special_pixel(pix))) {
				sman->paint_outline(sx, sy, s, pix);
			}
		};
		if (hit) {
			outline(HIT_PIXEL);
		} else if (charm) {
			outline(CHARMED_PIXEL);
		} else if (para) {
			outline(PARALYZE_PIXEL);
		} else if (prot) {
			outline(PROTECT_PIXEL);
		} else if (curse) {
			outline(CURSED_PIXEL);
		} else if (pois) {
			outline(POISON_PIXEL);
		}
	}
	if (hp) {
		hp->paint();
	}
	if (mana) {
		mana->paint();
	}
	int badge = 0;
	// Badges paint over bars
	if (asleep) {
		paintBadge(ASLEEP, badge++);
	}
	if (pois) {
		paintBadge(POISONED, badge++);
	}
	if (charm) {
		paintBadge(CHARMED, badge++);
	}
	if (hungry && cheat.GetFoodUse() != Cheat::FoodUse::Disabled) {
		paintBadge(HUNGRY, badge++);
	}
	if (prot) {
		paintBadge(PROTECTED, badge++);
	}
	if (curse) {
		paintBadge(CURSED, badge++);
	}
	if (para) {
		paintBadge(PARALYZED, badge++);
	}
	if (freezing) {
		paintBadge(FREEZING, badge++);
	}
}

void Portrait_button::paintBadge(int frame, int position) {
	ShapeID sid(EXULT_FLX_FS_BADGES_SHP, frame, SF_EXULT_FLX);
	int     sx = position * 6 - 8;
	int     sy = 11;
	local_to_screen(sx, sy);
	sid.paint_shape(sx, sy);
}

TileRect Portrait_button::get_rect() const {
	TileRect rect = Face_button::get_rect();

	if (hp) {
		const TileRect r = hp->get_rect();
		rect             = rect.add(r);
	}
	if (mana) {
		const TileRect r = mana->get_rect();
		rect             = rect.add(r);
	}

	// always enlarge by 3 around the shape to account for badges and outlines
	rect.enlarge(3);

	return rect;
}

/*
 *  Face_stats
 */

Face_stats::Face_stats() : Gump(nullptr, 0, 0, 0, SF_GUMPS_VGA) {
	for (int i = 1; i < 8; i++) {
		npc_nums[i] = -1;
		party[i]    = nullptr;
	}

	create_buttons();
}

Face_stats::~Face_stats() {
	delete_buttons();

	gwin->set_all_dirty();
	self = nullptr;
}

/*
 *  Paint on screen.
 */

void Face_stats::paint() {
	for (auto* act : party) {
		if (act) {
			act->paint();
		}
	}
	// The face chosen while ordering the party (Shift+O), ringed: gold, or
	// green while picked up.
	if (order_place >= 0 && order_place + 1 < 8 && party[order_place + 1]) {
		const TileRect r   = party[order_place + 1]->get_rect();
		Palette*       pal = gwin->get_pal();
		const auto     c   = static_cast<unsigned char>(order_held ? pal->find_color(20, 60, 20) : pal->find_color(63, 50, 16));
		Image_buffer8* ib8 = gwin->get_win()->get_ib8();
		for (int t = 0; t < 2; ++t) {
			ib8->fill8(c, r.w + 2 * t, 1, r.x - t, r.y - 1 - t);
			ib8->fill8(c, r.w + 2 * t, 1, r.x - t, r.y + r.h + t);
			ib8->fill8(c, 1, r.h + 2 + 2 * t, r.x - 1 - t, r.y - 1 - t);
			ib8->fill8(c, 1, r.h + 2 + 2 * t, r.x + r.w + t, r.y - 1 - t);
		}
	}
}

int  Face_stats::order_place = -1;
bool Face_stats::order_held  = false;

void Face_stats::set_order_highlight(int place, bool held) {
	if (place == order_place && held == order_held) {
		return;    // No change, nothing to repaint.
	}
	order_place = place;
	order_held  = held;
	if (self) {
		gwin->add_dirty(self->get_rect());
		gwin->set_all_dirty();
	}
}

/*
 *  On a Button?
 */

Gump_button* Face_stats::on_button(int mx, int my) {
	for (auto* act : party) {
		if (act && act->on_button(mx, my)) {
			return act;
		}
	}

	return nullptr;
}

// add dirty region, if dirty
void Face_stats::update_gump() {
	for (auto* act : party) {
		if (act) {
			act->update_widget();
		}
	}
}

// Delete all the buttons
void Face_stats::delete_buttons() {
	gwin->add_dirty(get_rect());

	for (int i = 0; i < 8; i++) {
		if (party[i]) {
			delete party[i];
			party[i] = nullptr;
		}
		npc_nums[i] = -1;
	}

	resx  = 0;
	resy  = 0;
	gamex = 0;
	gamey = 0;
}

void Face_stats::create_buttons() {
	int  i;
	int  posx            = 0;
	int  posy            = 0;
	int  width           = PORTRAIT_WIDTH;
	int  black_bar_width = 0;
	int  height          = 0;
	bool vertical        = false;

	resx            = gwin->get_win()->get_full_width();
	resy            = gwin->get_win()->get_full_height();
	gamex           = gwin->get_game_width();
	gamey           = gwin->get_game_height();
	x               = 0;
	y               = gwin->get_win()->get_end_y();
	black_bar_width = (resx - gamex) / 2;

	party_size = partyman->get_count();

	int num_to_paint = 0;

	for (i = 0; i < party_size; i++) {
		const int num = partyman->get_member(i);
		Actor*    act = gwin->get_npc(num);
		assert(act != nullptr);
		// Show faces if in SI, or if paperdolls are allowed
		if (sman->can_use_paperdolls() ||
			// Otherwise, show faces also if the character
			// has paperdoll information
			has_paperdoll_info(act)) {
			++num_to_paint;
		}
	}

	if (mode == 0) {
		posx = 0;
	} else if (mode == 1) {
		posx = (resx - (num_to_paint + 1) * PORTRAIT_WIDTH) / 2;
	} else if (mode == 2) {
		posx  = resx - PORTRAIT_WIDTH;
		width = -PORTRAIT_WIDTH;
	} else if (mode == 3) {
		// if large black bars we dont want potraits floating in space so put
		// them next to the game window
		if (black_bar_width > (PORTRAIT_WIDTH * 2)) {
			posx = black_bar_width - PORTRAIT_WIDTH - 5;
		}
		// center potrait in blank space
		else if (black_bar_width > PORTRAIT_WIDTH) {
			posx = black_bar_width / 2 - PORTRAIT_WIDTH / 2;
		} else {
			posx = 0;
		}
		posy   = PORTRAIT_HEIGHT;
		width  = 0;
		height = PORTRAIT_HEIGHT;
		// center potraits in Y, mainly to avoid conflicting with other on
		// screeen controls
		y        = gamey / 2 - (PORTRAIT_HEIGHT * 4) / 2;
		vertical = true;
	}

	posx += gwin->get_win()->get_start_x();

	std::memset(party, 0, sizeof(party));

	Actor* main_actor = gwin->get_main_actor();
	if (has_paperdoll_info(main_actor)) {
		party[0] = new Portrait_button(this, posx, posy, main_actor);
	}

	for (i = 0; i < party_size; i++) {
		// if vertical display first 4 on left and last 4 on right
		if (vertical && i == 3) {
			if (black_bar_width > (PORTRAIT_WIDTH * 2)) {
				posx = gamex + 5;
			} else if (black_bar_width > PORTRAIT_WIDTH) {
				posx = black_bar_width + gamex - black_bar_width / 2 - PORTRAIT_WIDTH / 2;
			} else {
				posx = black_bar_width + gamex - PORTRAIT_WIDTH;
			}
			posy = 0;
		}
		npc_nums[i + 1] = partyman->get_member(i);
		Actor* act      = gwin->get_npc(npc_nums[i + 1]);
		assert(act != nullptr);
		// Show face if paperdoll data is actually available for this actor
		// (same 3-step lookup used by Face_button, avoids crash when data
		// files are missing).
		if (has_paperdoll_info(act)) {
			posx += width;
			posy += height;
			party[i + 1] = new Portrait_button(this, posx, posy, gwin->get_npc(npc_nums[i + 1]));
		} else {
			party[i + 1] = nullptr;
		}
	}

	region.x = region.y = region.w = region.h = 0;

	bool have_region = false;
	for (i = 0; i < 8; i++) {
		if (party[i]) {
			const TileRect r = party[i]->get_rect();
			region           = have_region ? region.add(r) : r;
			have_region      = true;
		}
	}
}

/*
 *  Multi-part HUD rendering: mode 3 splits the portraits into a left group
 *  (party[0..3]) and a right group (party[4..7]), each anchored to its own
 *  screen edge. Every other mode is a single part.
 */
int Face_stats::hud_part_count() const {
	return mode == 3 ? 2 : 1;
}

TileRect Face_stats::hud_part_rect(int part) {
	if (mode != 3) {
		return region;
	}
	const int lo = (part == 0) ? 0 : 4;
	const int hi = (part == 0) ? 4 : 8;
	TileRect  r(0, 0, 0, 0);
	bool      have = false;
	for (int i = lo; i < hi; i++) {
		if (party[i]) {
			const TileRect pr = party[i]->get_rect();
			r                 = have ? r.add(pr) : pr;
			have              = true;
		}
	}
	if (!have) {
		// This part has no portraits (e.g. the right column when there are
		// four or fewer party members). Return an empty rect so the caller
		// hides this part's layer instead of duplicating the other column.
		return TileRect(0, 0, 0, 0);
	}
	// Always reserve four portrait heights (from the top portrait down) so the
	// column is positioned as if there were four heads, regardless of how many
	// party members are present; the whole column is then centered vertically.
	const int four = 4 * PORTRAIT_HEIGHT;
	if (r.h < four) {
		r.h = four;
	}
	return r;
}

bool Face_stats::has_point(int x, int y) const {
	for (auto* act : party) {
		if (act && act->on_button(x, y)) {
			return true;
		}
	}
	return false;
}

/*
 *  Add an object.  If mx, my, sx, sy are all -1, the object's position
 *  is calculated by 'paint()'.  If they're all -2, it's assumed that
 *  obj->cx, obj->cy are already correct.
 *
 *  Output: false if cannot add it.
 */

bool Face_stats::add(
		Game_object* obj, int mx, int my,    // Mouse location.
		int sx, int sy,                      // Screen location of obj's hotspot.
		bool dont_check,                     // Skip volume check.
		bool combine                         // True to try to combine obj.  MAY
											 //   cause obj to be deleted.
) {
	if (sx < 0 && sy < 0 && my < 0 && mx < 0) {
		return false;
	}

	for (auto* act : party) {
		if (act && act->on_button(mx, my)) {
			return Valuables_purse::store(act->get_actor(), obj, combine) || act->get_actor()->add(obj, dont_check, combine);
		}
	}

	return false;
}

Container_game_object* Face_stats::find_actor(int mx, int my) {
	for (auto* act : party) {
		if (act && act->on_button(mx, my)) {
			return act->get_actor();
		}
	}

	return nullptr;
}

// Statics

int         Face_stats::mode = 0;
Face_stats* Face_stats::self = nullptr;

// Hide the gump without destroying it
void Face_stats::HideGump() {
	if (self) {
		gumpman->remove_gump(self);
		// remove_gump() detaches from gump manager, but a previously rendered
		// overlay layer can still remain visible until explicitly released.
		self->free_render_layer();
	}
}

// Show the gump if it exists
void Face_stats::ShowGump() {
	if (self) {
		gumpman->add_gump(self);
	}
}

// Check if the gump is currently visible
bool Face_stats::Visible() {
	if (!self) {
		return false;
	}

	for (auto it = gumpman->begin(); it != gumpman->end(); it++) {
		if (*it == self) {
			return true;
		}
	}
	return false;
}

// Creates if doesn't already exist
void Face_stats::CreateGump() {
	// Don't show face stats if paperdoll data hasn't been loaded (e.g. a
	// new custom game with no/empty paperdol_info.txt).
	Actor* main_actor = gwin->get_main_actor();
	if (!main_actor || !has_paperdoll_info(main_actor)) {
		return;
	}
	if (!self) {
		self = new Face_stats();
		gumpman->add_gump(self);
	}
}

// Removes is exists
void Face_stats::RemoveGump() {
	if (self) {
		gumpman->close_gump(self);
	}
}

// Increments the state of the gump
void Face_stats::AdvanceState() {
	if (!self) {
		CreateGump();
	} else {
		RemoveGump();

		mode++;
		mode %= PORTRAIT_NUM_MODES;
		if (mode) {
			CreateGump();
		}
	}
}

// Used for updating mana bar when magic value changes and when gwin resizes
void Face_stats::UpdateButtons() {
	if (!self) {
		return;
	} else {
		self->delete_buttons();
		self->create_buttons();
	}
}

void Face_stats::save_config(Configuration* config) {
	config->set("config/gameplay/facestats", self ? mode : -1, true);
}

void Face_stats::load_config(Configuration* config) {
	int nmode;
	config->value("config/gameplay/facestats", nmode, -1);
	if (self) {
		RemoveGump();
	}
	if (nmode >= 0) {
		mode = nmode % PORTRAIT_NUM_MODES;
		CreateGump();
	}
}
