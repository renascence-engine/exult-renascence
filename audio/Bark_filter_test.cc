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
#include "Bark_filter.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

/*
 *  Unit tests of the bark filter and the pending list. No engine. Run by "make check".
 */
namespace {
	int checks = 0;
	int failed = 0;

	void expect(bool ok, const char* what) {
		checks++;
		if (!ok) {
			failed++;
			std::printf("FAIL %s\n", what);
		}
	}

	using namespace Bark_filter;

	Input person() {
		Input in;
		in.is_person = true;
		in.on_screen = true;
		in.distance  = 5;
		return in;
	}

	void test_decide() {
		expect(decide(person()) == Verdict::speak, "a person on screen is spoken");
		Input in     = person();
		in.is_person = false;
		expect(decide(in) == Verdict::drop, "not a person: dropped (labels, objects)");
		in           = person();
		in.is_avatar = true;
		expect(decide(in) == Verdict::drop, "the Avatar's own bark: dropped");
		in           = person();
		in.on_screen = false;
		expect(decide(in) == Verdict::drop, "off screen: dropped");
		for (const int d : {15, 16}) {
			in          = person();
			in.distance = d;
			expect(decide(in) == Verdict::speak, d == 15 ? "15 tiles is heard" : "16 tiles is heard");
		}
		in          = person();
		in.distance = 17;
		expect(decide(in) == Verdict::drop, "17 tiles is not heard");
		for (const int age : {2999, 3000, 3001}) {
			in                       = person();
			in.age_ms                = age;
			in.conversation_speaking = true;
			const Verdict want       = age == 2999 ? Verdict::wait : Verdict::drop;
			expect(decide(in) == want, age == 2999 ? "2999 ms waits" : age == 3000 ? "3000 ms is stale" : "3001 ms is stale");
		}
		in                       = person();
		in.conversation_speaking = true;
		expect(decide(in) == Verdict::wait, "a bark during a conversation waits");
	}

	Bark bark(uint64_t who, const char* text, int dist, uint32_t at) {
		Bark b;
		b.speaker   = who;
		b.text      = text;
		b.distance  = dist;
		b.queued_ms = at;
		return b;
	}

	void test_pending() {
		Pending p;
		expect(p.add(bark(1, "far", 12, 0)), "added");
		expect(p.add(bark(2, "near", 3, 10)), "added");
		expect(p.add(bark(3, "mid", 7, 20)), "added");
		Bark out;
		expect(p.take(out) && out.text == "near", "nearest first");
		expect(p.take(out) && out.text == "mid", "then the next nearest");
		expect(p.take(out) && out.text == "far", "then the last");
		expect(!p.take(out) && p.empty(), "empty after");
		// Cap of three: the fourth drops the farthest.
		Pending q;
		bool    dropped = false;
		q.add(bark(1, "a", 4, 0));
		q.add(bark(2, "b", 9, 0));
		q.add(bark(3, "c", 6, 0));
		expect(q.add(bark(4, "d", 2, 0), &dropped) && dropped && q.size() == 3, "a fourth drops one");
		bool seen_b = false;
		while (q.take(out)) {
			seen_b = seen_b || out.text == "b";
		}
		expect(!seen_b, "the farthest (b) was the one dropped");
		// A fourth that is itself the farthest is the one dropped.
		Pending r;
		r.add(bark(1, "a", 1, 0));
		r.add(bark(2, "b", 2, 0));
		r.add(bark(3, "c", 3, 0));
		r.add(bark(4, "d", 15, 0), &dropped);
		expect(dropped && r.size() == 3, "the new bark was the farthest and is dropped");
		// Repeat within 10 s.
		Pending s;
		expect(s.add(bark(7, "Hail.", 4, 1000)), "first");
		expect(!s.add(bark(7, "Hail.", 4, 10999)), "same speaker, same text, 9999 ms later: dropped");
		expect(s.add(bark(8, "Hail.", 4, 11000)), "another speaker, same text: kept");
		expect(s.add(bark(7, "Farewell.", 4, 11000)), "same speaker, other text: kept");
		expect(s.add(bark(7, "Hail.", 4, 11000)), "same speaker, same text, 10000 ms later: kept");
		// Stale.
		Pending t;
		t.add(bark(1, "old", 4, 0));
		t.add(bark(2, "new", 4, 2500));
		expect(t.drop_stale(2999) == 0, "2999 ms: nothing stale");
		expect(t.drop_stale(3000) == 1 && t.size() == 1, "3000 ms: the old one goes");
		expect(t.take(out) && out.text == "new", "the newer one stays");
	}

	void test_silent() {
		Input in        = person();
		in.non_speaking = true;
		expect(decide(in) == Verdict::drop, "a non-speaking creature (animal): dropped");
		Silent_shapes list;
		expect(list.empty() && !list.contains(496), "no list: nothing is silent");
		const std::string text = "# animals\nsi 495 496 0x375  # cat, dog, horse\nbg 100 101\nall 7\nsi junk 12x -1\n";
		expect(list.parse(text, "si") == 4, "si: three shapes and the shared one");
		expect(list.contains(495) && list.contains(496) && list.contains(0x375) && list.contains(7), "si shapes are listed");
		expect(!list.contains(100) && !list.contains(101), "bg shapes are not kept for si");
		expect(!list.contains(12) && !list.contains(497), "bad words and other shapes are not listed");
		expect(list.parse("si 495 8", "si") == 1, "a second list adds and skips repeats");
		list.clear();
		expect(list.parse(text, "bg") == 3 && list.contains(100) && !list.contains(495), "bg keeps bg and all");
	}

	// The bundled list (data/tts_bark_silent.txt): the farm animals and pets of each game are silent, people are not.
	void test_bundled() {
		const char*   srcdir = std::getenv("srcdir");
		std::ifstream in(std::string(srcdir ? srcdir : ".") + "/../data/tts_bark_silent.txt");
		expect(bool(in), "data/tts_bark_silent.txt can be read");
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		Silent_shapes     si;
		Silent_shapes     bg;
		si.parse(text, "si");
		bg.parse(text, "bg");
		for (const int shape :
			 {495, 496, 498, 500, 329, 970, 885, 874, 447, 302}) {    // SI: cat dog chicken cow pig sheep horse hound wolf bear
			expect(si.contains(shape), ("SI animal shape " + std::to_string(shape) + " is silent").c_str());
		}
		for (const int shape : {495, 496, 498, 500, 970, 727, 521, 523}) {    // BG: cat dog chicken cow sheep horse mouse rat
			expect(bg.contains(shape), ("BG animal shape " + std::to_string(shape) + " is silent").c_str());
		}
		for (const int shape :
			 {721, 793, 228, 247, 259, 319, 320, 321, 691, 533,
			  534}) {    // Avatar, Lord British, pikeman, ..., beast people, goblin, troll, wisp
			expect(!si.contains(shape) && !bg.contains(shape), ("shape " + std::to_string(shape) + " still speaks").c_str());
		}
	}
}    // namespace

int main() {
	test_decide();
	test_pending();
	test_silent();
	test_bundled();
	std::printf("bark_filter_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
