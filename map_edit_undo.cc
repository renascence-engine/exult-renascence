/*
 *  map_edit_undo.cc - Undo and redo of map edits (Exult Studio and the map editor).
 *
 *  Copyright (C) 2026  The Exult Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */

/*
 *  How it works: every edit site opens a step and notes each object or
 *  chunk just before it changes.  An object's note keeps the object alive
 *  (a shared pointer) and records where it was: on the map (tile, map and
 *  its place in the chunk's list, so the map files are written in the same
 *  order again), inside a container, or nowhere.  A chunk's note records its
 *  template number and the tiles of that template.  When the step closes,
 *  the state after the edit is recorded too.  Undo puts the "before" state
 *  back; redo the "after" state.  Terrain objects (the tiles of a template
 *  that are objects) are not noted: their chunks are reloaded from the
 *  restored templates instead.
 */

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "map_edit_undo.h"

#include "Configuration.h"
#include "actors.h"
#include "cheat.h"
#include "chunks.h"
#include "chunkter.h"
#include "contain.h"
#include "effects.h"
#include "gamemap.h"
#include "gamewin.h"
#include "items.h"
#include "map_undo.h"
#include "objs.h"

#ifdef USE_EXULTSTUDIO
#	include "servemsg.h"
#	include "server.h"
#endif

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
	class Strings {
	public:
		static auto Undone() {
			return get_text_msg(0x1412 - msg_file_start);
		}

		static auto Redone() {
			return get_text_msg(0x1413 - msg_file_start);
		}

		static auto NothingToUndo() {
			return get_text_msg(0x1414 - msg_file_start);
		}

		static auto NothingToRedo() {
			return get_text_msg(0x1415 - msg_file_start);
		}

		static auto HistoryCleared() {
			return get_text_msg(0x1416 - msg_file_start);
		}
	};

	constexpr int default_depth = 50;
	constexpr int max_depth     = 1000;

	/*
	 *  The place of an object in a list (chunk or container).  -1 if not found.
	 */
	int Index_in_list(Object_list& list, const Game_object* obj) {
		Game_object* first = list.get_first();
		if (!first) {
			return -1;
		}
		int          i    = 0;
		Game_object* each = first;
		do {
			if (each == obj) {
				return i;
			}
			++i;
			each = each->get_next();
		} while (each != first);
		return -1;
	}

	/*
	 *  Move an object in a container's list to a given place.
	 */
	void Move_in_list(Object_list& list, Game_object* obj, int index) {
		if (index < 0 || Index_in_list(list, obj) == index) {
			return;
		}
		const Game_object_shared keep = obj->shared_from_this();
		list.remove(keep);
		Game_object* first = list.get_first();
		Game_object* at    = first;
		for (int i = 0; at && i < index; ++i) {
			at = at->get_next();
			if (at == first) {
				at = nullptr;
			}
		}
		if (at) {
			list.insert_before(keep, at);
		} else if (first) {
			list.append(keep);
		} else {
			list.insert(keep);
		}
	}

	/*
	 *  Where an object is, and what it looks like.
	 */
	struct Obj_place {
		enum Where : unsigned char {
			nowhere,
			world,
			inside
		};

		Where              where = nowhere;
		Tile_coord         tile{0, 0, 0};
		int                map   = -1;
		int                index = -1;    // Place in the chunk's or container's list.
		Game_object_shared owner;
		int                shape   = 0;
		int                frame   = 0;
		int                quality = 0;
		bool               unused  = false;    // Numbered NPC taken off the map.

		bool same(const Obj_place& o) const {
			// The list place is left out: putting back where it was is no change.
			return where == o.where && tile == o.tile && map == o.map && owner == o.owner && shape == o.shape && frame == o.frame
				   && quality == o.quality && unused == o.unused;
		}
	};

	Obj_place Capture(Game_object* obj) {
		Obj_place p;
		p.shape   = obj->get_shapenum();
		p.frame   = obj->get_framenum();
		p.quality = obj->get_quality();
		if (Actor* act = obj->as_actor()) {
			p.unused = act->get_npc_num() > 0 && act->is_unused();
		}
		if (Container_game_object* owner = obj->get_owner()) {
			p.where = Obj_place::inside;
			p.owner = owner->shared_from_this();
			p.tile  = Tile_coord(obj->get_tx(), obj->get_ty(), obj->get_lift());
			p.index = Index_in_list(owner->get_objects(), obj);
		} else if (Map_chunk* chunk = obj->get_chunk(); chunk && !obj->is_pos_invalid()) {
			p.where = Obj_place::world;
			p.tile  = obj->get_tile();
			p.map   = chunk->get_map()->get_num();
			p.index = Index_in_list(chunk->get_objects(), obj);
		}
		return p;
	}

	class Object_action;
	// Objects redone by the current redo, to be put in their list places afterwards.
	std::vector<Object_action*> redone;

	/*
	 *  One object's change.
	 */
	class Object_action : public Map_undo_action {
		Game_object_shared obj;
		Obj_place          before;
		Obj_place          after;

		void apply(const Obj_place& p, bool restore_index) {
			Game_window* gwin = Game_window::get_instance();
			Game_object* o    = obj.get();
			if (o->get_owner() || o->get_chunk()) {
				Game_object_shared keep;
				o->remove_this(&keep);
			}
			o->set_shape(p.shape, p.frame);
			o->set_quality(p.quality);
			switch (p.where) {
			case Obj_place::world:
				o->set_invalid();
				o->move(p.tile.tx, p.tile.ty, p.tile.tz, p.map);
				if (restore_index && o->get_chunk()) {
					o->get_chunk()->set_object_index(o, p.index);
				}
				break;
			case Obj_place::inside: {
				auto* owner = p.owner ? p.owner->as_container() : nullptr;
				if (owner) {
					o->set_shape_pos(p.tile.tx, p.tile.ty);
					owner->add(o, true);
					if (restore_index && o->get_owner() == owner) {
						Move_in_list(owner->get_objects(), o, p.index);
					}
				}
				break;
			}
			case Obj_place::nowhere:
				break;
			}
			if (Actor* act = o->as_actor(); act && act->get_npc_num() > 0) {
				act->set_unused(p.unused);
			}
			gwin->set_all_dirty();
		}

	public:
		explicit Object_action(Game_object* o) : obj(o->shared_from_this()), before(Capture(o)) {}

		void finish() override {
			after = Capture(obj.get());
		}

		bool is_noop() const override {
			return before.same(after);
		}

		void undo() override {
			apply(before, true);
		}

		// Each object's place in its list is set once all of them are back (see settle()).
		void redo() override {
			apply(after, false);
			redone.push_back(this);
		}

		int after_index() const {
			return after.index;
		}

		// Put the object in its list place after the edit.
		void settle() {
			Game_object* o = obj.get();
			if (after.where == Obj_place::world && o->get_chunk()) {
				o->get_chunk()->set_object_index(o, after.index);
			} else if (after.where == Obj_place::inside && o->get_owner()) {
				Move_in_list(o->get_owner()->get_objects(), o, after.index);
			}
		}
	};

	/*
	 *  After a redo: the list places were recorded with every change done, so
	 *  set them lowest first.
	 */
	void Settle_redone() {
		std::stable_sort(redone.begin(), redone.end(), [](const Object_action* a, const Object_action* b) {
			return a->after_index() < b->after_index();
		});
		for (auto* act : redone) {
			act->settle();
		}
		redone.clear();
	}

	/*
	 *  The template changes of one step: template numbers of chunks, the
	 *  tiles of templates, and templates added at the end (copies made when
	 *  a chunk stops sharing its template).
	 */
	class Terrain_action : public Map_undo_action {
		using Flats = std::vector<unsigned char>;

		struct Cell {
			int   map;
			int   cx;
			int   cy;
			short before;
			short after;
		};

		std::vector<Cell>    cells;
		std::map<int, Flats> before;    // Template number -> tiles.
		std::map<int, Flats> after;
		int                  count_before;
		int                  count_after = 0;

		static int count() {
			return Game_window::get_instance()->get_map()->get_num_chunk_terrains();
		}

		static Flats snapshot(int tnum) {
			std::array<unsigned char, std::size_t{16} * 16 * 3> buf{};
			const int len = Game_map::get_terrain(tnum)->write_flats(buf.data(), Game_map::is_v2_chunks());
			return Flats(buf.begin(), buf.begin() + len);
		}

		static void restore(int tnum, const Flats& flats) {
			Chunk_terrain*      ter = Game_map::get_terrain(tnum);
			const Chunk_terrain saved(flats.data(), Game_map::is_v2_chunks());
			for (int ty = 0; ty < c_tiles_per_chunk; ty++) {
				for (int tx = 0; tx < c_tiles_per_chunk; tx++) {
					ter->set_flat(tx, ty, saved.get_flat(tx, ty));
				}
			}
			// Outside terrain-editing, render the restored tiles now.  (While
			// terrain-editing, its own commit does it.)
			if (Game_window::get_instance()->skip_lift != 0) {
				ter->commit_edits();
			}
		}

		static Game_map* map_of(int num) {
			return Game_window::get_instance()->get_map(num);
		}

		// Reload the terrain objects of every loaded chunk that uses a changed template or cell.
		void reload(const std::map<int, Flats>& changed) const {
			std::set<int> tnums;
			for (const auto& entry : changed) {
				tnums.insert(entry.first);
			}
			for (auto* map : Game_window::get_instance()->get_maps()) {
				if (!map) {
					continue;
				}
				for (int cy = 0; cy < c_num_chunks; cy++) {
					for (int cx = 0; cx < c_num_chunks; cx++) {
						Map_chunk* chunk = map->get_chunk_unsafe(cx, cy);
						const int  tnum  = map->get_terrain_num(cx, cy);
						if (chunk && chunk->get_terrain() && tnums.count(tnum)) {
							chunk->set_terrain(Game_map::get_terrain(tnum));
						}
					}
				}
			}
		}

		void set_cells(bool use_before) const {
			for (const auto& cell : cells) {
				Game_map* map = map_of(cell.map);
				if (map) {
					map->set_chunk_terrain(cell.cx, cell.cy, use_before ? cell.before : cell.after);
				}
			}
		}

	public:
		Terrain_action() : count_before(count()) {}

		void note_template(int tnum) {
			if (tnum >= 0 && tnum < count_before && !before.count(tnum)) {
				before[tnum] = snapshot(tnum);
			}
		}

		void note_cell(Game_map* map, int cx, int cy) {
			const int num = map->get_num();
			for (const auto& cell : cells) {
				if (cell.map == num && cell.cx == cx && cell.cy == cy) {
					return;
				}
			}
			const short tnum = map->get_terrain_num(cx, cy);
			cells.push_back({num, cx, cy, tnum, tnum});
			note_template(tnum);
		}

		void finish() override {
			count_after = count();
			for (const auto& entry : before) {
				after[entry.first] = snapshot(entry.first);
			}
			for (int t = count_before; t < count_after; t++) {
				after[t] = snapshot(t);
			}
			for (auto& cell : cells) {
				Game_map* map = map_of(cell.map);
				cell.after    = map ? map->get_terrain_num(cell.cx, cell.cy) : cell.before;
			}
		}

		bool is_noop() const override {
			if (count_before != count_after) {
				return false;
			}
			for (const auto& cell : cells) {
				if (cell.before != cell.after) {
					return false;
				}
			}
			return before == after;
		}

		void undo() override {
			set_cells(true);
			for (const auto& entry : before) {
				restore(entry.first, entry.second);
			}
			reload(before);
			// No chunk uses the added templates now.
			Game_map::truncate_terrains(count_before);
			Game_map::set_chunk_terrains_modified();
		}

		void redo() override {
			for (int t = count_before; t < count_after; t++) {
				Game_map::append_terrain(new Chunk_terrain(after[t].data(), Game_map::is_v2_chunks()));
			}
			for (const auto& entry : before) {
				restore(entry.first, after[entry.first]);
			}
			set_cells(false);
			reload(before);
			Game_map::set_chunk_terrains_modified();
		}
	};

	// State of the step being recorded.
	std::set<Game_object*> noted;
	Terrain_action*        terrain = nullptr;    // Owned by the stack's open step.
	bool                   stroke  = false;

	void Reset_step() {
		noted.clear();
		terrain = nullptr;
	}

	Terrain_action* Get_terrain_action() {
		if (!terrain) {
			auto act = std::make_unique<Terrain_action>();
			terrain  = act.get();
			Map_edit_undo::get_stack().add(std::move(act));
		}
		return terrain;
	}

	void Show(const char* text, const std::string& label = std::string()) {
		std::string msg = text ? text : "";
		if (!label.empty()) {
			msg += ' ';
			msg += label;
		}
		Game_window::get_instance()->get_effects()->center_text(msg.c_str());
	}

	// Undo or redo has moved and reloaded things the selection may hold.
	void After_apply() {
		Game_window* gwin = Game_window::get_instance();
		cheat.clear_selected();
		gwin->get_map()->set_map_modified();
		gwin->set_all_dirty();
	}
}    // namespace

Map_undo_stack& Map_edit_undo::get_stack() {
	static Map_undo_stack stack([] {
		int depth = default_depth;
		if (config) {
			config->value("config/mapedit/undo_depth", depth, default_depth);
		}
		return static_cast<size_t>(std::clamp(depth, 0, max_depth));
	}());
	return stack;
}

bool Map_edit_undo::begin(const char* label) {
	Map_undo_stack& stack = get_stack();
	if (!cheat.in_map_editor() || stack.get_depth() == 0 || stack.is_applying()) {
		return false;
	}
	if (!stack.is_open()) {
		Reset_step();
	}
	stack.begin(label);
	return true;
}

void Map_edit_undo::end() {
	Map_undo_stack& stack  = get_stack();
	const bool      pushed = stack.end();
	if (!stack.is_open()) {
		Reset_step();
		stroke = false;
	}
	if (pushed) {
		send_status();
	}
}

void Map_edit_undo::begin_stroke(const char* label) {
	if (!stroke && begin(label)) {
		stroke = true;
	}
}

void Map_edit_undo::end_stroke() {
	if (stroke) {
		stroke = false;
		end();
	}
}

bool Map_edit_undo::is_recording() {
	return get_stack().is_recording() && cheat.in_map_editor();
}

void Map_edit_undo::note_object(Game_object* obj) {
	if (!obj || obj->as_terrain() || !is_recording() || !noted.insert(obj).second) {
		return;
	}
	get_stack().add(std::make_unique<Object_action>(obj));
}

void Map_edit_undo::note_contents(Game_object* obj) {
	Container_game_object* cont = obj ? obj->as_container() : nullptr;
	if (!cont || obj->as_actor() || !is_recording()) {
		return;
	}
	// Last first, so undo (which runs backwards) refills the list in order.
	std::vector<Game_object*> contents;
	Game_object*              first = cont->get_objects().get_first();
	if (Game_object* each = first) {
		do {
			contents.push_back(each);
			each = each->get_next();
		} while (each != first);
	}
	for (auto it = contents.rbegin(); it != contents.rend(); ++it) {
		note_object(*it);
	}
}

void Map_edit_undo::note_chunk(Game_map* map, int cx, int cy) {
	if (!map || !is_recording()) {
		return;
	}
	Get_terrain_action()->note_cell(map, cx, cy);
}

bool Map_edit_undo::undo() {
	Map_undo_stack&   stack = get_stack();
	const std::string label = stack.undo_label();
	if (!stack.undo()) {
		Show(Strings::NothingToUndo());
		return false;
	}
	After_apply();
	Show(Strings::Undone(), label);
	send_status();
	return true;
}

bool Map_edit_undo::redo() {
	Map_undo_stack&   stack = get_stack();
	const std::string label = stack.redo_label();
	redone.clear();
	if (!stack.redo()) {
		Show(Strings::NothingToRedo());
		return false;
	}
	Settle_redone();
	After_apply();
	Show(Strings::Redone(), label);
	send_status();
	return true;
}

void Map_edit_undo::clear(bool warn) {
	Map_undo_stack& stack = get_stack();
	const bool      had   = stack.can_undo() || stack.can_redo();
	stack.clear();
	Reset_step();
	stroke = false;
	if (had) {
		if (warn) {
			Show(Strings::HistoryCleared());
		}
		send_status();
	}
}

void Map_edit_undo::send_status() {
#ifdef USE_EXULTSTUDIO
	if (client_socket < 0) {
		return;
	}
	const Map_undo_stack& stack = get_stack();
	std::string           data;
	data += static_cast<char>(stack.can_undo() ? 1 : 0);
	data += static_cast<char>(stack.can_redo() ? 1 : 0);
	data += stack.undo_label();
	data += '\0';
	data += stack.redo_label();
	data += '\0';
	Exult_server::Send_data(
			client_socket, Exult_server::undo_status, reinterpret_cast<const unsigned char*>(data.data()),
			static_cast<int>(data.size()));
#endif
}
