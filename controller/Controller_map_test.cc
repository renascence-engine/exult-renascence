/*
 *  Tests for the gamepad map parser and the pad arithmetic. No SDL, no game
 *  files, no window.
 *  Build and run:  make -C controller check
 */
#include "Controller_map.h"
#include "Pad_logic.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>
static int passed = 0;
static int failed = 0;
#define CHECK(cond)                                                                    \
	do {                                                                               \
		if (cond) {                                                                    \
			passed++;                                                                  \
		} else {                                                                       \
			failed++;                                                                  \
			std::cerr << "FAIL line " << __LINE__ << ": " #cond << '\n' << std::flush; \
		}                                                                              \
	} while (0)

static bool approx(float a, float b, float eps = 0.001F) {
	return std::fabs(a - b) <= eps;
}

static void test_buttons() {
	Pad_button::Id id;
	CHECK(Pad_button::from_name("a", id) && id == Pad_button::A);
	CHECK(Pad_button::from_name("VIEW", id) && id == Pad_button::View);
	CHECK(Pad_button::from_name("rt", id) && id == Pad_button::RT);
	CHECK(!Pad_button::from_name("LT", id));    // the left trigger is a modifier
	CHECK(!Pad_button::from_name("", id));
	CHECK(!Pad_button::from_name("Z", id));
	CHECK(Pad_button::key_token(Pad_button::LB) == "PAD_LB");
	for (int i = 0; i < Pad_button::Count; i++) {
		Pad_button::Id back;
		CHECK(Pad_button::from_name(Pad_button::name(static_cast<Pad_button::Id>(i)), back) && back == i);
	}
}

static void test_parse_good() {
	std::vector<std::string> err;
	const auto               m = Controller_map::load(
            "# comment\n"
						  "\n"
						  "world A = PAD_DOUBLE_CLICK   # use\n"
						  "world lt+lb = pad_target_next\n"
						  "world UP = USEITEM 178 0\n"
						  "window B = CLOSE_OR_MENU\n"
						  "  radial  RB  =  PAD_PARTY_NEXT  \n"
						  "world X = CALL_USECODE 0x10 -1\n",
            err);
	CHECK(err.empty());
	CHECK(m.entries().size() == 6);
	const std::string* a = m.action_for(Pad_button::A, Pad_context::world);
	CHECK(a && *a == "PAD_DOUBLE_CLICK");
	CHECK(m.action_for(Pad_button::A, Pad_context::window) == nullptr);
	CHECK(m.action_for(Pad_button::A, Pad_context::world, true) == nullptr);    // no LT+A
	a = m.action_for(Pad_button::LB, Pad_context::world, true);
	CHECK(a && *a == "PAD_TARGET_NEXT");
	CHECK(m.action_for(Pad_button::LB, Pad_context::world, false) == nullptr);
	a = m.action_for(Pad_button::B, Pad_context::window);
	CHECK(a && *a == "CLOSE_OR_MENU");
	a = m.action_for(Pad_button::RB, Pad_context::radial);
	CHECK(a && *a == "PAD_PARTY_NEXT");
	// Parameters.
	bool found = false;
	for (const auto& e : m.entries()) {
		if (e.button == Pad_button::Up) {
			found = e.params.size() == 2 && e.params[0] == 178 && e.params[1] == 0;
		}
		if (e.button == Pad_button::X) {
			CHECK(e.params.size() == 2 && e.params[0] == 16 && e.params[1] == -1);
		}
	}
	CHECK(found);
}

static void test_parse_malformed() {
	std::vector<std::string> err;
	const auto               m = Controller_map::load(
            "world A\n"                        // no '='
            "world = PAD_CLICK\n"              // no button
            "moon A = PAD_CLICK\n"             // bad context
            "world Q = PAD_CLICK\n"            // bad button
            "world LT = PAD_CLICK\n"           // LT is not a button
            "world B =\n"                      // no action
            "world X = USEITEM abc\n"          // bad parameter
            "world Y = USEITEM 1 2 3 4 5\n"    // too many parameters
            "world A B = PAD_CLICK\n"          // two buttons
            "world MENU = GAME_MENU\n"         // the one good line
            "\x01\xff garbage line\n",         // binary noise
            err);
	CHECK(err.size() >= 10);
	CHECK(m.entries().size() == 1);
	CHECK(m.action_for(Pad_button::Menu, Pad_context::world) != nullptr);
	CHECK(!err.empty() && err[0].rfind("line 1:", 0) == 0);
	// Empty and whitespace-only text.
	std::vector<std::string> e2;
	CHECK(Controller_map::load("", e2).entries().empty() && e2.empty());
	CHECK(Controller_map::load("   \n\t\n# only a comment\n", e2).entries().empty() && e2.empty());
	// A long line and a missing final newline.
	const std::string        big(100000, 'x');
	std::vector<std::string> e3;
	CHECK(Controller_map::load("world A = " + big, e3).entries().size() == 1);
	CHECK(Controller_map::load(big, e3).entries().empty());
}

static void test_duplicates() {
	std::vector<std::string> err;
	const auto m = Controller_map::load("world A = PAD_CLICK\nworld A = PAD_DOUBLE_CLICK\nworld LT+A = QUICKSAVE\n", err);
	CHECK(err.size() == 1);
	CHECK(m.entries().size() == 2);    // the later A replaced the first; LT+A is separate
	CHECK(*m.action_for(Pad_button::A, Pad_context::world) == "PAD_DOUBLE_CLICK");
	CHECK(*m.action_for(Pad_button::A, Pad_context::world, true) == "QUICKSAVE");
}

static void test_keys_text() {
	std::vector<std::string> err;
	const auto               m = Controller_map::load(
            "world A = PAD_CLICK\nworld LT+LB = PAD_TARGET_NEXT\nworld UP = USEITEM 178 0\nwindow B = X\n", err);
	const std::string t = m.to_keys_text(Pad_context::world);
	CHECK(t == "PAD_A\tPAD_CLICK\t#-\nShift-PAD_LB\tPAD_TARGET_NEXT\t#-\nPAD_UP\tUSEITEM 178 0\t#-\n");
	CHECK(m.to_keys_text(Pad_context::window) == "PAD_B\tX\t#-\n");
	CHECK(m.to_keys_text(Pad_context::radial).empty());
	CHECK(std::string(Controller_map::context_name(Pad_context::conversation)) == "conversation");
	Pad_context c;
	CHECK(Controller_map::context_from_name("radial", c) && c == Pad_context::radial);
	CHECK(!Controller_map::context_from_name("World", c));
}

static void test_stick() {
	using namespace Pad_logic;
	CHECK(shape_stick(0.1F, 0.1F, 0.25F).x == 0);
	CHECK(shape_stick(0, 0, 0.25F).y == 0);
	Stick s = shape_stick(1, 0, 0.25F);
	CHECK(approx(s.x, 1) && approx(s.y, 0));
	s = shape_stick(0.625F, 0, 0.25F);    // halfway between the dead zone and the edge
	CHECK(approx(s.x, 0.5F));
	s = shape_stick(1, 1, 0.25F);    // a corner is longer than 1: clamped
	CHECK(approx(std::sqrt((s.x * s.x) + (s.y * s.y)), 1) && s.x > 0 && approx(s.x, s.y));
	CHECK(approx(axis_to_float(32767), 1) && approx(axis_to_float(-32768), -1) && approx(axis_to_float(0), 0));
	CHECK(approx(axis_to_float(100000), 1) && approx(axis_to_float(-100000), -1));
	// Odd dead zones do not crash or divide by zero.
	s = shape_stick(1, 0, 5.0F);
	CHECK(std::isfinite(s.x));
	s = shape_stick(1, 0, -1.0F);
	CHECK(approx(s.x, 1));
}

static void test_cursor() {
	using namespace Pad_logic;
	Step st = cursor_step({1, 0}, 200, 100);    // full push, 0.1 s
	CHECK(approx(st.dx, 20) && approx(st.dy, 0));
	st = cursor_step({0.5F, 0}, 200, 100);    // half push is a quarter as fast
	CHECK(approx(st.dx, 5));
	st = cursor_step({1, 0}, 200, 5000);    // a stalled frame counts as 100 ms
	CHECK(approx(st.dx, 20));
	st = cursor_step({0, 0}, 200, 16);
	CHECK(st.dx == 0 && st.dy == 0);
	st = cursor_step({1, 0}, 0, 16);
	CHECK(st.dx == 0);
	Cursor c = move_cursor({10, 10}, {5.5F, -20}, 320, 200);
	CHECK(approx(c.x, 15.5F) && approx(c.y, 0));
	c = move_cursor({310, 190}, {50, 50}, 320, 200);
	CHECK(approx(c.x, 319) && approx(c.y, 199));
	c = move_cursor({0, 0}, {1, 1}, 0, 0);    // an empty screen
	CHECK(approx(c.x, 0) && approx(c.y, 0));
}

static void test_targets() {
	using namespace Pad_logic;
	const auto order = order_targets({
			{7,  25},
            {3,   4},
            {9,   4},
            {5, 100}
    });
	CHECK((order == std::vector<long>{3, 9, 7, 5}));    // nearest first, ties by id
	CHECK(next_target(order, -1) == 3);                 // none chosen yet: the nearest
	CHECK(next_target(order, 3) == 9);
	CHECK(next_target(order, 7) == 5);
	CHECK(next_target(order, 5) == 3);     // wraps
	CHECK(next_target(order, 42) == 3);    // the old target left
	CHECK(next_target({}, 3) == -1);
	CHECK(next_target({8}, 8) == 8);
	CHECK(order_targets({}).empty());
}

static void test_snap() {
	using namespace Pad_logic;
	const std::vector<Point> pts = {
			{100, 100},
            {150, 100},
            {100,  40},
            { 60, 100},
            {152, 130}
    };
	const Point from{100, 100};
	CHECK(pick_snap(from, 1, 0, pts) == 1);     // east: the one at 150 (the one on the cursor is skipped)
	CHECK(pick_snap(from, 0, -1, pts) == 2);    // north
	CHECK(pick_snap(from, -1, 0, pts) == 3);    // west
	CHECK(pick_snap(from, 0, 1, pts) == -1);    // south: none inside the cone
	CHECK(pick_snap(from, 0, 0, pts) == -1);    // no direction
	CHECK(pick_snap(from, 1, 0, {}) == -1);
	// The nearer of two in the cone wins.
	CHECK(pick_snap(
				  from, 1, 0,
				  {
						  {200, 100},
                          {130, 102}
    })
		  == 1);
}

static void test_radial() {
	using namespace Pad_logic;
	CHECK(pick_radial({0, -1}, 4) == 0);           // up
	CHECK(pick_radial({1, 0}, 4) == 1);            // right
	CHECK(pick_radial({0, 1}, 4) == 2);            // down
	CHECK(pick_radial({-1, 0}, 4) == 3);           // left
	CHECK(pick_radial({0.1F, -0.1F}, 4) == -1);    // inside the middle
	CHECK(pick_radial({0, -1}, 0) == -1);
	CHECK(pick_radial({-0.05F, -1}, 4) == 0);    // just left of up is still up
	CHECK(pick_radial({0.7F, 0.7F}, 8) == 3);    // down-right of eight
}

static void test_trigger() {
	using namespace Pad_logic;
	CHECK(!trigger_state(false, 0.3F));
	CHECK(trigger_state(false, 0.6F));
	CHECK(trigger_state(true, 0.4F));    // held: stays down above the lower level
	CHECK(!trigger_state(true, 0.3F));
	CHECK(!trigger_state(false, 0.5F));    // between the levels, not yet down
}

int main() {
	test_buttons();
	test_parse_good();
	test_parse_malformed();
	test_duplicates();
	test_keys_text();
	test_stick();
	test_cursor();
	test_targets();
	test_snap();
	test_radial();
	test_trigger();
	std::cout << "controller_map_test: " << passed << " passed, " << failed << " failed\n";
	return failed == 0 ? 0 : 1;
}
