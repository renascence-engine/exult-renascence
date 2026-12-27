/*
 *  Map-editing undo stack (map_undo.cc): steps, nesting, empty steps, redo, depth.
 *  The actions here change an int, which stands in for a map edit.  Run by "make check".
 */

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "map_undo.h"

#include <cstdio>
#include <memory>

static int failures = 0;

static void expect(bool ok, const char* what) {
	if (!ok) {
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

namespace {
	// Records the value before the edit, and after it when the step closes.
	class Set_value : public Map_undo_action {
		int& value;
		int  before;
		int  after = 0;

	public:
		explicit Set_value(int& v) : value(v), before(v) {}

		void finish() override {
			after = value;
		}

		bool is_noop() const override {
			return before == after;
		}

		void undo() override {
			value = before;
		}

		void redo() override {
			value = after;
		}
	};

	// One edit: note, then change.
	void Edit(Map_undo_stack& stack, int& value, int to, const char* label = "edit") {
		stack.begin(label);
		stack.add(std::make_unique<Set_value>(value));
		value = to;
		stack.end();
	}
}    // namespace

int main() {
	{
		Map_undo_stack stack(50);
		int            v = 0;
		expect(!stack.can_undo() && !stack.can_redo(), "empty stack has nothing to undo or redo");
		expect(!stack.undo() && !stack.redo(), "undo and redo of an empty stack do nothing");
		Edit(stack, v, 1, "move");
		Edit(stack, v, 2, "delete");
		expect(stack.undo_count() == 2, "two edits are two steps");
		expect(stack.undo_label() == "delete", "undo label is the last step");
		expect(stack.undo() && v == 1, "undo restores the value before the last edit");
		expect(stack.redo_label() == "delete", "redo label is the undone step");
		expect(stack.undo() && v == 0, "second undo restores the first value");
		expect(!stack.can_undo() && stack.redo_count() == 2, "both steps can be redone");
		expect(stack.redo() && v == 1 && stack.redo() && v == 2, "redo repeats both edits");
		stack.undo();
		Edit(stack, v, 5);
		expect(!stack.can_redo() && v == 5, "a new edit clears redo");
	}
	{
		// Nested begin/end is one step; the outer label wins.
		Map_undo_stack stack(50);
		int            a = 0;
		int            b = 0;
		stack.begin("paste");
		stack.add(std::make_unique<Set_value>(a));
		a = 1;
		stack.begin("move");
		stack.add(std::make_unique<Set_value>(b));
		b = 2;
		expect(!stack.end(), "inner end does not close the step");
		expect(stack.end(), "outer end closes the step");
		expect(stack.undo_count() == 1 && stack.undo_label() == "paste", "nested steps are one step");
		stack.undo();
		expect(a == 0 && b == 0, "undo of a group undoes all of it");
		stack.redo();
		expect(a == 1 && b == 2, "redo of a group redoes all of it");
	}
	{
		// A step with no change is not kept; neither is an action added outside a step.
		Map_undo_stack stack(50);
		int            v = 3;
		Edit(stack, v, 3);
		expect(!stack.can_undo(), "a step that changed nothing is dropped");
		stack.add(std::make_unique<Set_value>(v));
		v = 4;
		expect(!stack.can_undo(), "no step without begin");
		// Undo is refused while a step is open.
		Edit(stack, v, 6);
		stack.begin("open");
		expect(!stack.undo() && v == 6, "no undo while a step is open");
		stack.end();
	}
	{
		// Changes made while undoing are not recorded.
		Map_undo_stack stack(50);
		int            v = 0;
		Edit(stack, v, 1);
		expect(!stack.is_applying(), "not applying outside undo");
		stack.undo();
		expect(!stack.is_recording(), "not recording after undo");
	}
	{
		// Depth: the oldest steps go; 0 turns recording off.
		Map_undo_stack stack(3);
		int            v = 0;
		for (int i = 1; i <= 5; i++) {
			Edit(stack, v, i);
		}
		expect(stack.undo_count() == 3, "depth 3 keeps three steps");
		while (stack.undo()) {
		}
		expect(v == 2, "the oldest steps were dropped");
		stack.set_depth(0);
		expect(!stack.can_undo() && !stack.can_redo(), "depth 0 clears the stack");
		Edit(stack, v, 9);
		expect(!stack.can_undo() && v == 9, "depth 0 records nothing and leaves edits alone");
		stack.set_depth(2);
		Edit(stack, v, 10);
		stack.clear();
		expect(!stack.can_undo(), "clear drops every step");
	}
	if (failures == 0) {
		std::printf("test_map_undo: all passed\n");
	}
	return failures == 0 ? 0 : 1;
}
