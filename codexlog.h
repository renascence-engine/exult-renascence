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
#ifndef CODEXLOG_H
#define CODEXLOG_H
#include "codex_defs.h"
#include "codex_state.h"
class Actor;
class Game_object;

/*
 *  The codex and the journey record. With config/gameplay/codex/enabled on, reads <PATCH>/codex.txt, counts what the
 *  party meets, kills and opens, and saves the counters in <GAMEDAT>/codex.txt. With the option off or no
 *  codex.txt in the patch folder nothing is read, counted, polled or written: every hook is one test of a flag.
 *  The hooks run on events (a first hostile target, a death, a book opened, gold removed), never per frame.
 */
class Codex_log {
public:
	static Codex_log& get_instance();

	// True only while the option is on and <PATCH>/codex.txt gave at least one entry. The hooks test this.
	static bool active() {
		return is_active;
	}

	// True while the option is on but the game or mod has no usable <PATCH>/codex.txt: the journal then says so.
	static bool no_data() {
		return !is_active && option_enabled();
	}

	// config/gameplay/codex/enabled (missing = no), show_stats (missing = no), show_total (missing = no),
	// journey (missing = yes).
	static bool option_enabled();
	static bool show_stats();
	static bool show_total();
	static bool journey_page();
	// Drop everything (new game, restore, world cleared).
	void clear();
	// Read codex.txt and the saved counters. Call when the world has been read.
	void load();
	// Write <GAMEDAT>/codex.txt (or remove it when nothing was counted). Called before a save.
	void write();
	// Hooks. Each does nothing unless active().
	// 'self' has chosen 'target' as its opponent: the first contact between the party and a creature.
	static void on_target(const Actor* self, const Game_object* target);
	// 'victim' died, 'attacker' dealt the blow (may be null).
	static void on_death(const Actor* victim, const Game_object* attacker);
	// A book or scroll was opened. 'shape' is the item's shape, or 0x10000 + the calling usecode function for a
	// book opened with no item (book_mode_ex).
	static void on_book(int shape, int frame, int quality);
	// The party lost 'count' of 'shape' to usecode (gold counts when it is the file's gold shape).
	static void on_items_removed(int shape, int count);

	const Codex_defs& get_defs() const {
		return defs;
	}

	Codex_counters& counters() {
		return count;
	}

	const Codex_counters& counters() const {
		return count;
	}

	// The game as codex conditions see it.
	Quest_world& world();
	// Test and tools: replace the loaded file's text (no game needed for the parse itself).
	int load_text(const std::string& text, std::vector<std::string>& errors);

	// What the journey page shows. Days is the game day, places the world map's visited places (-1 = map off).
	struct Journey {
		int  days   = 0;
		int  kills  = 0;
		long gold   = 0;
		int  places = -1;
	};

	Journey journey() const;

private:
	Codex_log() = default;
	Codex_defs     defs;
	Codex_counters count;
	bool           dirty = false;    // A counter changed since the last write.
	static bool    is_active;
};
#endif
