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
#ifndef MUI_WORLD_MAP_H
#define MUI_WORLD_MAP_H
#include "Mui_window.h"
#include "Mui_world_icons.h"

#include <string>
#include <utility>
#include <vector>
class World_map_view;

/*
 *  The world map window (docs/world_map.md): the game's map picture with
 *  the unexplored land fogged, the places the Avatar has visited, the quest
 *  markers the journal's rule allows, the player's pins and the Avatar. A
 *  list at the side names everything drawn. All data comes from World_map
 *  (worldmap.h); the window keeps no game state of its own. The side column
 *  has filters, a hover panel, a legend and the list. The view moves to its
 *  target in about 160 ms and then stops painting.
 */
class Mui_world_map_window : public Mui_window {
public:
	// One thing on the map, as listed at the side.
	struct Item {
		enum class Kind {
			place,
			quest,
			pin
		};
		Kind        kind = Kind::place;
		std::string label;          // As listed.
		std::string name;           // The place, quest row or pin on its own (a quest row's label has the quest title in front).
		std::string role;           // Quest rows: giver, target, step, region.
		std::string quest_id;       // Quest rows: the quest.
		std::string quest_title;    // Quest rows: its title.
		int         span = 0;       // Places: the larger side of the region in tiles (when its name is drawn).
		int         tx = 0, ty = 0;
		int         pin_index = -1;                 // Pins: index in World_store::pins().
		bool        area      = false;              // A quest row placed at a region centre.
		bool        below     = false;              // Below ground: drawn at its surface entrance.
		Map_icon    icon      = Map_icon::place;    // Its glyph.
	};

	Mui_world_map_window();
	~Mui_world_map_window() override;
	bool key_down(SDL_Keycode chr, SDL_Keycode unicode) override;
	bool run() override;
	bool pad_action(Pad_logic::Win_action a) override;

	// The items shown (after the filters).
	const std::vector<Item>& items() const {
		return all;
	}

	int selected_index() const {
		return selected;
	}

	void select(int index);

	// Side column. Filters are local to the window (default on). Each kind of place has its own: named places with
	// no kind, landmarks (poi), towns, Serpent Gates, shrines, ways below ground and docks.
	enum class Filter {
		quests,
		places,
		poi,
		towns,
		gates,
		shrines,
		dungeons,
		docks,
		count
	};
	// The filter an item answers to (pins: none, always shown).
	static Filter filter_for(const Item& it);

	bool filter_on(Filter f) const {
		return filters[int(f)];
	}

	void set_filter(Filter f, bool on);
	// The item the panel describes: the one under the pointer, else the selected one (-1 = none).
	int                      panel_index() const;
	std::vector<std::string> panel_lines() const;
	// Glyph and label of every kind shown now (the Avatar always).
	std::vector<std::pair<Map_icon, std::string>> legend() const;
	std::string                                   kind_label(Map_icon icon) const;
	void                                          set_hover(int index);
	bool                                          is_tracked(const Item& it) const;
	// Follow the selected quest row on the map, or stop if it already is followed.
	void toggle_track();
	// Centre the view on the Avatar (zooming to 2 from the whole-island view).
	void centre_on_party();

	// The Avatar's tile on the map picture: its own when on the overworld, else the surface tile of the
	// entrance used (or the nearest one). False when the Avatar is on another map or nothing is known.
	bool avatar_map_tile(int& tx, int& ty) const;
	// The Avatar is below ground (off the overworld picture).
	bool below_ground() const;
	// Opened below ground: the view starts on the entrance (consumed by the first paint).
	bool centre_pending = false;

	void note_paint() {
		paint_count++;
	}

	unsigned paints() const {
		return paint_count;
	}

	// Counted by the last paint, for the self-test.
	double last_paint_ms  = 0;
	double first_paint_ms = -1;    // -1 until the first paint.
	int    names_drawn    = 0;
	int    halos_drawn    = 0;

	// The view: zoom 1 shows the whole island; more zooms in. ox, oy is the top left in picture pixels.
	struct Camera {
		int zoom = 1;
		int ox = 0, oy = 0;
	};

	Camera               cam;
	constexpr static int max_zoom = 8;
	// For the self-test: the map view's rectangle, and whether a terrain picture is loaded.
	const TileRect& view_rect() const;
	bool            has_terrain() const;
	// The window draws the detailed map (the cache is ready and the view uses it).
	bool detail_view() const;
	// The picture size in pixels; true when it is the illustrated map (not the cheat map).
	bool picture_info(int& w, int& h) const;
	// Self-test: the composed fog image (soft, 3x) and the picture size; see run_command "expect-map-fog".
	bool fog_check(std::string& got);

	// The map being shown and its picture (8-bit, cheat map layout).
	int map_num() const {
		return mapnum;
	}

	// Build the picture for the menu style and the map the party is on, and compose its fog, so the first opening
	// only draws (docs/world_map.md, timings). Once per game and style; nothing when the map is off.
	static void prepare();
	// Self-test commands (Mui_selftest calls this first); false if not ours.
	static bool run_command(const std::string& cmd, const std::string& rest, Mui_window* win);

protected:
	void        build(Mui_box& body) override;
	void        build_footer(Mui_box& footer) override;
	std::string default_help() const override;
	void        preferred_size(float& w, float& h) const override;
	bool        on_pad_secondary() override;
	bool        on_pad_tertiary() override;

	bool fills_display() const override {
		return true;
	}

private:
	std::vector<Item> everything;    // Every item the rules allow.
	std::vector<Item> all;           // After the filters.
	bool              filters[int(Filter::count)] = {true, true, true, true, true, true, true, true};
	int               hovered                     = -1;
	unsigned          paint_count                 = 0;
	int               detail_key                  = -1;    // State and progress of the detailed map last seen.
	int               selected                    = -1;
	int               mapnum                      = 0;
	World_map_view*   view                        = nullptr;
	void              load_items();
	bool              has_shrines() const;
	void              ask_pin();
	void              ask_remove();
	void              refresh(const std::string& focus_id);
	void              update_track_button();
};
#endif
