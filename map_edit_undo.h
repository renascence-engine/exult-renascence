/*
 *  map_edit_undo.h - Undo and redo of map edits (Exult Studio and the map editor).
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

#ifndef MAP_EDIT_UNDO_H
#define MAP_EDIT_UNDO_H

class Game_object;
class Game_map;
class Map_undo_stack;

/*
 *  The edit sites call these.  A step is recorded only while map-editing
 *  is on and "config/mapedit/undo_depth" is above 0, so normal play
 *  records nothing.  Each note_*() call must come just before the change
 *  it describes.
 */
namespace Map_edit_undo {
	Map_undo_stack& get_stack();

	// Open and close a step.  Steps nest; the outermost one counts.
	bool begin(const char* label);    // Output: true if a step was opened.
	void end();

	// Opens a step for its lifetime (if map-editing).
	class Step {
		bool opened;

	public:
		explicit Step(const char* label) : opened(begin(label)) {}

		~Step() {
			if (opened) {
				end();
			}
		}

		Step(const Step&)            = delete;
		Step& operator=(const Step&) = delete;
	};

	// A mouse stroke (painting): one step from button-down to button-up.
	void begin_stroke(const char* label);
	void end_stroke();

	bool is_recording();
	// Before an object moves, changes shape or frame, or leaves the world.
	void note_object(Game_object* obj);
	// The same for each object inside 'obj' (when 'obj' is deleted).
	void note_contents(Game_object* obj);
	// Before a chunk's template number or its template's tiles change.
	void note_chunk(Game_map* map, int cx, int cy);

	bool undo();    // Output: false if there was nothing to undo.
	bool redo();
	// Forget every step.  'warn' tells the user (an edit that can't be undone).
	void clear(bool warn = false);
	// Tell Exult Studio whether undo and redo are possible.
	void send_status();
}    // namespace Map_edit_undo

#endif
