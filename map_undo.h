/*
 *  map_undo.h - Undo and redo stack for map editing.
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

#ifndef MAP_UNDO_H
#define MAP_UNDO_H

#include <cstddef>
#include <deque>
#include <memory>
#include <string>
#include <vector>

/*
 *  One change inside an undo step.  It records the state before the change
 *  when it is created, and the state after it in finish().
 */
class Map_undo_action {
public:
	virtual ~Map_undo_action() = default;

	// Called once when the step closes, to record the state after the edit.
	virtual void finish() {}

	// True if before and after are the same (the action is then dropped).
	virtual bool is_noop() const {
		return false;
	}

	virtual void undo() = 0;
	virtual void redo() = 0;
};

/*
 *  The stack.  Edits are grouped into steps: begin() and end() nest, and
 *  everything added between the outermost pair is one step, undone and
 *  redone together.  A new step clears the redo list.  Nothing here knows
 *  about the game, so it can be tested on its own.
 */
class Map_undo_stack {
public:
	using Action_ptr = std::unique_ptr<Map_undo_action>;

	explicit Map_undo_stack(size_t depth = 50) : depth(depth) {}

	// Most steps kept.  0 turns recording off and clears the stack.
	void set_depth(size_t d);

	size_t get_depth() const {
		return depth;
	}

	// Open a step (nested calls join the outer step).
	void begin(const char* label);
	// Close a step.  Output: true if the outermost step closed with changes.
	bool end();

	bool is_open() const {
		return open > 0;
	}

	// True while changes should be added.
	bool is_recording() const {
		return open > 0 && depth > 0 && !applying;
	}

	// True while undo() or redo() runs.
	bool is_applying() const {
		return applying;
	}

	// Add a change to the open step.  Ignored when not recording.
	void add(Action_ptr action);

	bool undo();    // Output: false if there was nothing to undo.
	bool redo();    // Output: false if there was nothing to redo.

	bool can_undo() const {
		return !done.empty();
	}

	bool can_redo() const {
		return !undone.empty();
	}

	size_t undo_count() const {
		return done.size();
	}

	size_t redo_count() const {
		return undone.size();
	}

	// Labels of the steps undo() and redo() would apply ("" if none).
	std::string undo_label() const;
	std::string redo_label() const;
	// Drop every step, and the open one.
	void clear();

private:
	struct Step {
		std::string             label;
		std::vector<Action_ptr> actions;
	};

	size_t           depth;
	int              open     = 0;
	bool             applying = false;
	Step             pending;    // The step being recorded.
	std::deque<Step> done;       // Oldest first.
	std::deque<Step> undone;     // Most recently undone last.
};

#endif
