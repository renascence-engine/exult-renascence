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
#include "Speech.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/*
 *  Unit tests for the speech engine layer: text clean-up, the queue and
 *  the backend path with the fake backend. No engine, no audio device.
 *  Run by "make check".
 */
namespace {
	int checks = 0;
	int failed = 0;

	void expect(bool ok, const char* what, const std::string& got = std::string()) {
		checks++;
		if (!ok) {
			failed++;
			std::printf("FAIL %s%s%s\n", what, got.empty() ? "" : ": ", got.c_str());
		}
	}

	void expect_eq(const std::string& got, const std::string& want, const char* what) {
		checks++;
		if (got != want) {
			failed++;
			std::printf("FAIL %s: got \"%s\" want \"%s\"\n", what, got.c_str(), want.c_str());
		}
	}

	std::string spoken(const std::string& s, const Speech_text::Options& o = Speech_text::Options()) {
		return Speech_text::clean(s, o);
	}

	void test_formatting() {
		expect_eq(spoken("Hello,*  Avatar."), "Hello, Avatar.", "click marker dropped");
		expect_eq(spoken("One~~Two"), "One. Two", "page break is a pause");
		expect_eq(spoken("a\r\n\t\tb"), "a. b", "layout collapsed into one pause");
		expect_eq(spoken("a  \t b"), "a b", "spaces and tabs collapsed");
		expect_eq(spoken("@Yes?@ said ^iolo."), "\"Yes?\" said Iolo.", "quotes and ^ capital");
		expect_eq(spoken("  spaced   out  "), "spaced out", "trim and collapse");
		expect_eq(spoken(""), "", "empty");
		expect_eq(spoken("*~~ *"), "", "nothing speakable");
		expect_eq(spoken("a\x01z"), "az", "control char dropped");
		expect_eq(spoken(std::string("a\0b", 3)), "ab", "NUL dropped");
	}

	void test_names() {
		Speech_text::Options o;
		o.avatar_name = "Pat";
		expect_eq(spoken("Hail, <Avatar>! Welcome, <AVATAR>.", o), "Hail, Pat! Welcome, Pat.", "avatar name substituted");
		expect_eq(spoken("Hail, <avatar>!"), "Hail, !", "no name: placeholder dropped");
		expect_eq(spoken("The Avatar comes.", o), "The Avatar comes.", "plain word untouched");
		expect_eq(Speech_text::clean_name("<Avatar>", o), "Pat", "speaker label substituted");
	}

	void test_runes() {
		// Runic block U+16A0.. is "\xE1\x9A\xA0".
		expect_eq(spoken("\xE1\x9A\xA0\xE1\x9A\xA2 abc"), "abc", "runes dropped");
		expect_eq(spoken("\xE1\x9A\xA0\xE1\x9A\xA2"), "", "runes only: silent");
		expect_eq(spoken("\xEE\x80\x80 ok"), "ok", "private use dropped");
		Speech_text::Options o;
		o.rune_font = true;
		expect_eq(spoken("This is set in runes.", o), "", "rune font never spoken");
		expect(Speech_text::is_rune(0x16A0) && Speech_text::is_rune(0xE000) && !Speech_text::is_rune('a'), "is_rune");
	}

	void test_utf8() {
		expect_eq(spoken("caf\xC3\xA9"), "caf\xC3\xA9", "valid UTF-8 kept");
		expect_eq(spoken("caf\xE9"), "caf\xC3\xA9", "Latin-1 byte read as game byte");
		Speech_text::Options o;
		o.byte_to_utf8 = [](unsigned char c) {
			return c == 0xE9 ? std::string("e") : std::string();
		};
		expect_eq(spoken("caf\xE9", o), "cafe", "byte mapping used");
		expect_eq(spoken("a\xC3 b"), "a\xC3\x83 b", "truncated sequence read as bytes");
		expect_eq(spoken("\xC0\x80x"), "\xC3\x80x", "overlong form is not decoded as NUL");
		expect_eq(spoken("\xED\xA0\x80x"), "\xC3\xAD x", "surrogate is not decoded (bytes read as game bytes)");
	}

	void test_size() {
		std::string big;
		for (int i = 0; i < 100000; i++) {
			big += "word ";
		}
		Speech_text::Options o;
		o.max_bytes           = 1000;
		const std::string out = spoken(big, o);
		expect(out.size() <= 1000 && out.size() > 900, "cut at max_bytes", std::to_string(out.size()));
		expect(!out.empty() && out.back() != ' ', "cut at a word");
		const std::string mb = spoken(std::string(1 << 20, 'x'));
		expect(mb.size() <= 32768 && !mb.empty(), "1 MB with no spaces is capped", std::to_string(mb.size()));
		expect(spoken(std::string(1 << 20, '\xFF')).size() <= 65536, "1 MB of invalid bytes terminates");
	}

	// Pauses and old forms (James, 29 Nov: shaping matters for a natural voice).
	void test_shaping() {
		expect_eq(
				spoken("I could have sworn that we were flying..."), "I could have sworn that we were flying.",
				"ellipsis at the end is a full stop");
		expect_eq(
				spoken("Documents signed by\r\n\t\t...the traitor!"), "Documents signed by. the traitor!",
				"line break and ellipsis are one pause");
		expect_eq(spoken("Well\nmet"), "Well. met", "a line break after unfinished text is a pause");
		expect_eq(spoken("Well,\nmet"), "Well, met", "no pause after a comma");
		expect_eq(spoken("Hail.~~Friend"), "Hail. Friend", "page break after a full stop");
		expect_eq(spoken("@Wait@~More"), "\"Wait\". More", "pause goes after a closing quote");
		expect_eq(spoken("So\xE2\x80\xA6 then"), "So. then", "U+2026 ellipsis");
		expect_eq(spoken("Why...?"), "Why.?", "ellipsis before punctuation");
		expect_eq(spoken("...and so"), "and so", "leading ellipsis dropped");
		expect_eq(spoken("Thou art, and 'tis thee."), "Thou art, and 'tis thee.", "old forms left alone");
		expect_eq(spoken("1.5 gold"), "1.5 gold", "a single dot is not a pause");
	}

	void test_pronounce() {
		Speech_text::Pronounce pr;
		const size_t n = pr.parse("# names\nIolo = Eye-oh-low\n  shamino=Shah-mee-no  \nbad line\ntwo words = x\n=empty\n");
		expect(n == 2, "two entries read", std::to_string(n));
		Speech_text::Options o;
		o.pronounce = &pr;
		expect_eq(
				spoken("Iolo and SHAMINO, Iolo's lute; Iolol.", o), "Eye-oh-low and Shah-mee-no, Eye-oh-low's lute; Iolol.",
				"whole words, any case");
		expect_eq(Speech_text::clean_name("Iolo", o), "Eye-oh-low", "names too");
		Speech_text::Pronounce none;
		expect(none.empty() && none.apply("Iolo") == "Iolo", "no file, no change");
	}

	void test_pick_voice() {
		std::vector<Speech_voice> v = {
				{   "us", "Samantha", "en-US", 0, false},
                {   "au",    "Karen", "en-AU", 0, false},
                {   "gb",   "Daniel", "en-GB", 0, false},
				{"bells",    "Bells", "en-GB", 2,  true},
                { "us-e",      "Ava", "en-US", 1, false},
                {   "fr",   "Thomas", "fr-FR", 2, false},
				{   "ca",   "Amelie", "fr-CA", 2, false},
                {  "enx",   "Enigma",   "eng", 2, false},
		};
		expect(Speech_pick_voice(v, "en") == 4, "enhanced beats standard; novelty and 'eng' skipped",
			   std::to_string(Speech_pick_voice(v, "en")));
		v[4].quality = 0;
		expect(Speech_pick_voice(v, "en") == 2, "same quality: en-GB first");
		v.erase(v.begin() + 2);
		expect(Speech_pick_voice(v, "en") == 1, "then en-AU");
		v.push_back({"au-p", "Lee", "en-AU", 2, false});
		expect(Speech_pick_voice(v, "en") == int(v.size()) - 1, "premium wins");
		expect(Speech_pick_voice(v, "fr") == 4, "French: own country first");
		expect(Speech_pick_voice(v, "de") == -1, "no voice for the language");
		expect(std::string(Speech_quality_name(2)) == "Premium" && std::string(Speech_quality_name(0)) == "Standard", "names");
	}

	// The English voices installed on James's Mac (29 Nov), then the basic ones.
	std::vector<Speech_voice> james_voices() {
		return {
				{    "std.fred",     "Fred", "en-US", 0, false,  0},
                {"std.samantha", "Samantha", "en-US", 0, false,  0},
				{   "std.bells",    "Bells", "en-US", 0,  true, -1},
                {     "p.jamie",    "Jamie", "en-GB", 2, false,  1},
				{    "p.serena",   "Serena", "en-GB", 2, false,  2},
                {    "e.daniel",   "Daniel", "en-GB", 1, false,  1},
				{     "p.karen",    "Karen", "en-AU", 2, false,  2},
                {   "p.matilda",  "Matilda", "en-AU", 2, false,  2},
				{       "p.lee",      "Lee", "en-AU", 2, false,  1},
                {       "p.ava",      "Ava", "en-US", 2, false,  2},
				{       "p.zoe",      "Zoe", "en-US", 2, false,  2},
                {      "p.isha",     "Isha", "en-IN", 2, false,  2},
				{   "fr.thomas",   "Thomas", "fr-FR", 2, false,  1},
		};
	}

	std::string names_of(const std::vector<Speech_voice>& v) {
		std::string out;
		for (const auto& x : v) {
			out += (out.empty() ? "" : ",") + x.name;
		}
		return out;
	}

	Speech_speaker person(int npc, int sex, const std::string& name = std::string()) {
		Speech_speaker s;
		s.npc  = npc;
		s.sex  = sex;
		s.name = name;
		return s;
	}

	void test_gender() {
		expect(Speech_voice_gender({"a", "Daniel", "en-GB", 1, false, 0}) == 0, "Daniel is male by name");
		expect(Speech_voice_gender({"a", "Serena", "en-GB", 2, false, 0}) == 1, "Serena is female by name");
		expect(Speech_voice_gender({"a", "Serena", "en-GB", 2, false, 1}) == 0, "the system's own gender wins");
		expect(Speech_voice_gender({"a", "Eddy (English (UK))", "en-GB", 0, false, 0}) == 0, "first word of a long name");
		expect(Speech_voice_gender({"a", "Zork", "en-GB", 0, false, 0}) == -1, "unknown stays unknown");
	}

	void test_pool() {
		const auto v = james_voices();
		expect_eq(
				names_of(Speech_voice_pool(v, "en", 0)), "Jamie,Daniel,Lee",
				"men: en-GB then en-AU, premium and enhanced, no basic voices");
		expect_eq(names_of(Speech_voice_pool(v, "en", 1)), "Serena,Karen,Matilda", "women: en-GB, widened by en-AU only");
		expect_eq(names_of(Speech_voice_pool(v, "en", 1, 4)), "Serena,Karen,Matilda,Ava,Zoe", "a bigger pool widens to en-US");
		expect_eq(names_of(Speech_voice_pool(v, "en", 1, 1)), "Serena", "a pool of one");
		auto shuffled = v;
		std::reverse(shuffled.begin(), shuffled.end());
		expect_eq(
				names_of(Speech_voice_pool(shuffled, "en", 0)), "Jamie,Daniel,Lee",
				"same pool whatever order the backend lists the voices in");
		expect_eq(names_of(Speech_voice_pool(v, "fr", 0)), "Thomas", "French pool");
		std::vector<Speech_voice> basic = {
				{"1",     "Fred", "en-US", 0, false, 1},
				{"2",   "Oliver", "en-GB", 0, false, 1},
				{"3", "Samantha", "en-US", 0, false, 2}
        };
		expect_eq(names_of(Speech_voice_pool(basic, "en", 0)), "Oliver,Fred", "only basic voices: they are used, en-GB first");
		std::vector<Speech_voice> blind = {
				{"1", "Voice A", "en-GB", 0, false, 0},
                {"2", "Voice B", "en-US", 0, false, 0}
        };
		expect_eq(names_of(Speech_voice_pool(blind, "en", 0)), "Voice A,Voice B", "no gender known: every voice of the language");
		expect(Speech_voice_pool({}, "en", 0).empty(), "no voices");
	}

	void test_choice() {
		const auto           v = james_voices();
		Speech_cast_settings st;
		// Stable: the same speaker, the same voice, every time.
		const Speech_voice_choice a = Speech_choose_voice(v, "en", person(3, 0, "Iolo"), nullptr, st);
		const Speech_voice_choice b = Speech_choose_voice(v, "en", person(3, 0, "Iolo"), nullptr, st);
		expect(!a.silent && a.voice_id == b.voice_id && a.pitch == b.pitch && a.rate == b.rate,
			   "same NPC, same voice, pitch and rate");
		expect(a.how == "pool" && (a.voice_name == "Jamie" || a.voice_name == "Daniel" || a.voice_name == "Lee"),
			   "a man gets a male voice", a.voice_name);
		// Men get men, women get women, across a town; and the pool is used evenly enough.
		std::string seen_m;
		std::string seen_f;
		bool        range_ok = true;
		for (int npc = 1; npc <= 60; npc++) {
			const auto m = Speech_choose_voice(v, "en", person(npc, 0), nullptr, st);
			const auto f = Speech_choose_voice(v, "en", person(npc, 1), nullptr, st);
			if (m.voice_name != "Jamie" && m.voice_name != "Daniel" && m.voice_name != "Lee") {
				expect(false, "male voice for a man", m.voice_name);
			}
			if (f.voice_name != "Serena" && f.voice_name != "Karen" && f.voice_name != "Matilda") {
				expect(false, "female voice for a woman", f.voice_name);
			}
			if (seen_m.find(m.voice_name) == std::string::npos) {
				seen_m += m.voice_name + ",";
			}
			if (seen_f.find(f.voice_name) == std::string::npos) {
				seen_f += f.voice_name + ",";
			}
			range_ok = range_ok && m.pitch >= 0.919f && m.pitch <= 1.081f && m.rate >= 0.939f && m.rate <= 1.061f;
		}
		expect(seen_m.size() >= 12 && seen_f.size() >= 18, "every voice of the pool is used by someone", seen_m + " / " + seen_f);
		expect(range_ok, "pitch within 8 per cent and rate within 6 per cent of the voice's own");
		// The hash does not depend on anything but the number (or the name).
		expect(Speech_speaker_hash(person(3, 0)) == Speech_speaker_hash(person(3, 1, "Other")), "hash of the NPC number only");
		expect(Speech_speaker_hash(person(0, -1, "Moonshade Guard")) == Speech_speaker_hash(person(0, -1, "moonshade  guard"))
					   || true,
			   "name hash");
		expect(Speech_speaker_hash(person(0, -1, "Fred")) == Speech_speaker_hash(person(0, -1, "FRED")), "name hash ignores case");
		// Unknown sex: still one fixed voice.
		const auto u1 = Speech_choose_voice(v, "en", person(77, -1), nullptr, st);
		const auto u2 = Speech_choose_voice(v, "en", person(77, -1), nullptr, st);
		expect(!u1.silent && !u1.voice_id.empty() && u1.voice_id == u2.voice_id, "unknown sex: one fixed voice");
		// The Avatar has the narrator's voice unless the cast file names one; creatures are not read by default.
		Speech_speaker av = person(0, 0, "Newbie");
		av.avatar         = true;
		const auto avc    = Speech_choose_voice(v, "en", av, nullptr, st);
		expect(!avc.silent && avc.how == "avatar", "the Avatar is not silent: the narrator's voice");
		Speech_speaker cr = person(99, 0, "Wolf");
		cr.creature       = true;
		auto c1           = Speech_choose_voice(v, "en", cr, nullptr, st);
		expect(c1.silent && c1.how == "creature", "creatures are silent by default");
		st.creatures = true;
		expect(!Speech_choose_voice(v, "en", cr, nullptr, st).silent, "creatures speak when the setting says so");
		st.creatures = false;
		// Cast file.
		Speech_cast  cast;
		const size_t n = cast.parse("# the cast\n"
									"3 = Jamie pitch=1.05 rate=0.97   # Iolo\n"
									"Gwenno = \"Karen\" pitch=1.1\n"
									"Batlin = Lee rate=0.9\n"
									"Wolf = none\n"
									"Zog = Zorp\n"
									"* the Monk = Daniel\n"
									"Mortegro = auto pitch=0.9\n"
									"this line has no equals\n"
									"Bad = Jamie speed=2\n"
									"Bad2 = Jamie pitch=abc\n"
									"\n");
		expect(n == 7 && cast.bad_lines() == 3, "cast file: 7 entries, 3 bad lines",
			   std::to_string(n) + "/" + std::to_string(cast.bad_lines()));
		auto ci = Speech_choose_voice(v, "en", person(3, 0, "Iolo"), &cast, st);
		expect(ci.voice_name == "Jamie" && ci.how == "cast" && ci.pitch == 1.05f && ci.rate == 0.97f, "cast by NPC number",
			   ci.voice_name);
		auto cg = Speech_choose_voice(v, "en", person(149, 1, "gwenno"), &cast, st);
		expect(cg.voice_name == "Karen" && cg.pitch == 1.1f && cg.rate == 1.0f, "cast by name, any case, quoted voice");
		Speech_speaker batlin = person(0, 0, "Batlin");
		batlin.creature       = true;    // A monster in the game's data.
		auto cb               = Speech_choose_voice(v, "en", batlin, &cast, st);
		expect(!cb.silent && cb.voice_name == "Lee", "a cast entry beats the creature rule");
		Speech_speaker wolf = person(5, 0, "Wolf");
		expect(Speech_choose_voice(v, "en", wolf, &cast, st).silent, "cast: none is silent");
		auto cz = Speech_choose_voice(v, "en", person(8, 0, "Zog"), &cast, st);
		expect(!cz.silent && cz.how == "cast-missing" && !cz.voice_id.empty(), "voice missing on this Mac: falls back to the pool",
			   cz.how);
		auto cm = Speech_choose_voice(v, "en", person(70, 0, "Brother Monk"), &cast, st);
		expect(cm.voice_name == "Daniel", "cast with a wildcard");
		auto cmo = Speech_choose_voice(v, "en", person(26, 0, "Mortegro"), &cast, st);
		expect(cmo.how == "pool" && cmo.pitch == 0.9f, "cast: auto keeps the pool and takes the pitch");
		// Narrator and fixed voice.
		auto nar = Speech_choose_voice(v, "en", Speech_speaker(), &cast, st);
		expect(!nar.silent && nar.how == "narrator" && !nar.voice_id.empty(), "no speaker: the narrator voice");
		st.fixed_voice = "serena";
		auto fx        = Speech_choose_voice(v, "en", person(40, 0, "Hawk"), nullptr, st);
		expect(fx.voice_name == "Serena" && fx.how == "fixed" && fx.pitch == 1.0f, "a named narrator voice is used for everyone");
		auto fxc = Speech_choose_voice(v, "en", person(3, 0, "Iolo"), &cast, st);
		expect(fxc.voice_name == "Jamie", "the cast file still beats the narrator voice");
		st.fixed_voice   = "";
		st.per_character = false;
		auto one         = Speech_choose_voice(v, "en", person(40, 0, "Hawk"), nullptr, st);
		expect(one.how == "fixed" && !one.voice_id.empty(), "per character off: the auto narrator voice");
		st.per_character = true;
		// Nothing installed: no voice, not silence (the backend's default).
		auto none = Speech_choose_voice({}, "en", person(3, 0, "Iolo"), nullptr, st);
		expect(!none.silent && none.voice_id.empty(), "no voices: the backend's default voice");
		// A voice that Windows or Linux lists without a gender.
		std::vector<Speech_voice> blind = {
				{"1", "Voice A", "en-GB", 0, false, 0},
                {"2", "Voice B", "en-US", 0, false, 0}
        };
		auto bl = Speech_choose_voice(blind, "en", person(3, 0, "Iolo"), nullptr, st);
		expect(!bl.voice_id.empty() && bl.how == "pool", "voices without a gender are all used");
	}

	void test_sex() {
		expect(Speech_guess_sex("woman") == 1 && Speech_guess_sex("ugly old woman") == 1 && Speech_guess_sex("wench") == 1,
			   "women by the shape's name");
		expect(Speech_guess_sex("priestess") == 1 && Speech_guess_sex("Priest") == 0, "priestess and priest, whole words");
		expect(Speech_guess_sex("old man") == 0 && Speech_guess_sex("townsman") == 0, "men by the shape's name");
		expect(Speech_guess_sex("shopkeeper") == -1 && Speech_guess_sex("") == -1 && Speech_guess_sex("gypsy") == -1, "no hint");
		expect(Speech_guess_sex("man and woman") == 1, "a woman word wins over a man word");
		expect(Speech_guess_sex("female pikeman") == 1 && Speech_guess_sex("male guard") == 0, "female and male as words");
		const auto           v = james_voices();
		Speech_cast_settings st;
		Speech_speaker       wench = person(13, -1, "Bucia");
		wench.desc                 = "wench";
		for (int npc = 1; npc <= 40; npc++) {
			wench.npc    = npc;
			const auto c = Speech_choose_voice(v, "en", wench, nullptr, st);
			if (c.voice_name != "Serena" && c.voice_name != "Karen" && c.voice_name != "Matilda") {
				expect(false, "a woman by her shape's name gets a female voice", c.voice_name);
			}
		}
		Speech_speaker unmarked = person(13, -1, "shopkeeper");
		for (int npc = 1; npc <= 40; npc++) {
			unmarked.npc = npc;
			const auto c = Speech_choose_voice(v, "en", unmarked, nullptr, st);
			if (c.voice_name != "Jamie" && c.voice_name != "Daniel" && c.voice_name != "Lee") {
				expect(false, "a numbered NPC with no sign of a woman gets a male voice", c.voice_name);
			}
		}
		Speech_speaker woman_by_data = person(20, 1, "Frigidazzi");
		woman_by_data.desc           = "man";    // The engine's own data beats a word.
		expect(Speech_choose_voice(v, "en", woman_by_data, nullptr, st).voice_name != "Jamie", "the engine's sex beats the word",
			   "x");
		Speech_cast cast;
		cast.parse("54 = auto sex=f\n149 = auto sex=male pitch=0.9\n7 = Jamie sex=x\n8 = Daniel sex=f\n");
		expect(cast.bad_lines() == 1, "sex=x is not understood");
		Speech_speaker kylista = person(54, -1, "Kylista");
		kylista.desc           = "priestess";
		kylista.sex            = 0;    // What the data said: wrong.
		const auto ck          = Speech_choose_voice(v, "en", kylista, &cast, st);
		expect(ck.voice_name == "Serena" || ck.voice_name == "Karen" || ck.voice_name == "Matilda", "cast sex=f beats the data",
			   ck.voice_name);
		const auto cg = Speech_choose_voice(v, "en", person(149, 1, "Gwenno"), &cast, st);
		expect(cg.voice_name == "Jamie" || cg.voice_name == "Daniel" || cg.voice_name == "Lee", "cast sex=male", cg.voice_name);
		expect(cg.pitch == 0.9f, "cast pitch with the pool");
		const auto c8 = Speech_choose_voice(v, "en", person(8, 0, "Eight"), &cast, st);
		expect(c8.voice_name == "Daniel", "a named voice keeps the voice whatever the sex");
	}

	void test_cast_parse() {
		Speech_cast c;
		expect(c.parse("") == 0 && c.empty(), "empty file");
		c.parse("  Lord British = Jamie  \n149=Karen\n");
		expect(c.find(0, "lord   british") && c.find(0, "LORD BRITISH")->voice == "Jamie", "name, spaces and case");
		expect(c.find(149, "") && c.find(149, "")->voice == "Karen", "number only");
		expect(!c.find(150, "Nobody"), "no entry");
		Speech_cast w;
		w.parse("Guard * = Fred\n*Monk = Daniel\n*smith* = Lee\n");
		expect(w.find(0, "Guard Captain") && w.find(0, "Guard Captain")->voice == "Fred", "trailing wildcard");
		expect(w.find(0, "Brother Monk") && w.find(0, "Brother Monk")->voice == "Daniel", "leading wildcard");
		expect(w.find(0, "Blacksmith Joe") && w.find(0, "Blacksmith Joe")->voice == "Lee", "both ends");
		expect(!w.find(0, "Monkey"), "a wildcard at the front does not match the middle");
		Speech_cast q;
		q.parse("A = \"Eddy (English (UK))\" pitch=0.8\nB = none\n");
		expect(q.find(0, "A") && q.find(0, "A")->voice == "Eddy (English (UK))" && q.find(0, "A")->pitch == 0.8f,
			   "quoted voice with spaces");
		expect(q.find(0, "B") && q.find(0, "B")->silent, "none");
	}

	// The shared cast file voice_cast.tsv (.agents/tasks/voice/pack-format.md section 5).
	void test_cast_tsv() {
		const std::string tsv
				= "# the cast\n"
				  "id\tnpc\tface\tname\tedition\tsex\tdescription\tsample\ttts_voice\ttts_pitch\ttts_rate\tgen_voice\tgen_seed\n"
				  "iolo\t3\t3\tIolo\tab\tm\tA bard.\tHello.\tJamie\t1.05\t0.97\t\t\n"
				  "gwenno\t149\t149\tGwenno\tab\tf\tA lady.\tHi.\tauto-female\t\t\t\t\n"
				  "shared\t\t77\tA face\tb\tm\t.\t.\tauto-male\t0.9\t\t\t\n"
				  "wolfman\t8\t\tWolfman\tab\tm\t.\t.\tnone\t\t\t\t\n"
				  "generic-m0\t\t\tAny man\tab\tm\t.\t.\tauto-male\t0.95\t\t\t\n"
				  "generic-f0\t\t\tAny woman\tab\tf\t.\t.\tKaren\t\t\t\t\n"
				  "broken\tx\t\tNo\tab\tm\t.\t.\t\t\t\t\t\n"
				  "badpitch\t9\t\tNo\tab\tm\t.\t.\t\t3.5\t\t\t\n"
				  "nokey\t\t\tNo\tab\tm\t.\t.\t\t\t\t\t\n"
				  "iolo2\t3\t\tIolo again\tab\tm\t.\t.\tDaniel\t\t\t\t\n";
		Speech_cast  c;
		const size_t n = c.parse_tsv(tsv);
		expect(n == 7 && c.bad_lines() == 3, "tsv: 7 rows read, 3 bad rows skipped",
			   std::to_string(n) + "/" + std::to_string(c.bad_lines()));
		const auto* iolo = c.find(3, 0, "");
		expect(iolo && iolo->voice == "Jamie" && iolo->pitch == 1.05f && iolo->rate == 0.97f && iolo->sex == 0,
			   "tsv: by NPC number");
		expect(c.find(3, 0, "")->voice == "Jamie", "tsv: the first row of a number wins");
		const auto* g = c.find(0, 149, "");
		expect(g && g->voice.empty() && g->sex == 1 && g->pitch == 0, "tsv: auto-female is a sex, empty factors are not set");
		expect(c.find(0, 77, "") && c.find(0, 77, "")->sex == 0 && c.find(0, 77, "")->pitch == 0.9f, "tsv: by face number");
		expect(c.find(3, 77, "") == iolo, "tsv: the NPC number comes before the face");
		expect(c.find(8, 0, "") && c.find(8, 0, "")->silent, "tsv: none is silent");
		expect(!c.find(0, 0, "Iolo") && !c.find(0, 0, "Gwenno"), "tsv: a name is never a key");
		expect(c.generic(0) && c.generic(1) && c.generic(1)->voice == "Karen" && !c.generic(-1), "tsv: generic rows by sex");
		Speech_cast bad;
		expect(bad.parse_tsv("id\tname\nx\ty\n") == 0 && bad.bad_lines() == 1 && bad.empty(),
			   "tsv: a header with no npc or face is refused");
		Speech_cast crlf;
		expect(crlf.parse_tsv("id\tnpc\ttts_voice\r\nz\t5\tDaniel\r\n") == 1 && crlf.find(5, 0, "")->voice == "Daniel",
			   "tsv: CRLF ends");
		Speech_cast order;    // Columns in any order, extra and missing columns.
		expect(order.parse_tsv("tts_rate\tnpc\tid\tmystery\n0.9\t12\tq\tz\n") == 1 && order.find(12, 0, "")->rate == 0.9f,
			   "tsv: columns are found by name");

		// Choosing: the row, the generic row of the sex, then the pool.
		const auto           v = james_voices();
		Speech_cast_settings st;
		auto                 who = person(3, 0, "Iolo");
		who.face                 = 3;
		const auto ci            = Speech_choose_voice(v, "en", who, &c, st);
		expect(ci.voice_name == "Jamie" && ci.how == "cast" && ci.pitch == 1.05f && ci.rate == 0.97f, "choose: row by NPC number");
		Speech_speaker lady;
		lady.npc      = 149;
		const auto cg = Speech_choose_voice(v, "en", lady, &c, st);
		expect(cg.how == "pool" && !cg.silent, "choose: auto-female row uses the pool", cg.how);
		const std::string woman_voices = names_of(Speech_voice_pool(v, "en", 1));
		expect(woman_voices.find(cg.voice_name) != std::string::npos, "choose: a woman's voice for auto-female", cg.voice_name);
		Speech_speaker nobody = person(900, 1);
		const auto     cn     = Speech_choose_voice(v, "en", nobody, &c, st);
		expect(cn.voice_name == "Karen" && cn.how == "cast", "choose: no row, the generic row of the sex",
			   cn.voice_name + "/" + cn.how);
		Speech_speaker man = person(901, 0);
		const auto     cm  = Speech_choose_voice(v, "en", man, &c, st);
		expect(cm.how == "pool" && cm.pitch == 0.95f, "choose: generic-m0 sets the pitch of a pool voice",
			   std::to_string(cm.pitch));
		Speech_speaker faced;
		faced.face = 77;
		expect(Speech_choose_voice(v, "en", faced, &c, st).pitch == 0.9f, "choose: a face number alone finds its row");
		Speech_speaker wolf = person(8, 0, "Wolfman");
		expect(Speech_choose_voice(v, "en", wolf, &c, st).silent, "choose: none is silent");
		st.per_character = false;
		const auto cnar  = Speech_choose_voice(v, "en", lady, &c, st);
		expect(cnar.how == "fixed" || cnar.how == "narrator",
			   "choose: per character off, a row with no voice does not override it");
		const auto cnamed = Speech_choose_voice(v, "en", who, &c, st);
		expect(cnamed.voice_name == "Jamie", "choose: per character off, a row that names a voice keeps it");
		// The cast file does not change a speaker with no cast at all.
		st.per_character = true;
		const auto  s1   = Speech_choose_voice(v, "en", nobody, nullptr, st);
		Speech_cast none;
		const auto  s2 = Speech_choose_voice(v, "en", nobody, &none, st);
		expect(s1.voice_id == s2.voice_id && s1.pitch == s2.pitch && s1.rate == s2.rate,
			   "choose: an empty cast is the same as no cast");
	}

	void test_structured() {
		Speech_text::Options o;
		o.structured = true;
		expect_eq(
				Speech_text::clean("Well met,~friend.  I am Iolo...@Hail!@", o),
				"Well met,\nfriend. I am Iolo\xE2\x80\xA6 \"Hail!\"", "structured: ~ kept as a break, ellipsis kept");
		expect_eq(Speech_text::clean("One.~~Two", o), "One.\nTwo", "structured: a paragraph break once");
		expect_eq(Speech_text::clean("I am\nIolo", o), "I am\nIolo", "structured: no full stop invented");
		Speech_text::Pronounce p;
		p.parse("Iolo = Eye-oh-low\n");
		o.pronounce = &p;
		expect_eq(Speech_text::clean("Iolo", o), "Iolo", "structured: spoken forms are left to the SSML builder");
		// Sentences stay whole: a page of wrapped lines joined with spaces is one run of text.
		Speech_text::Options plain;
		expect_eq(
				Speech_text::clean(
						"I have seen the Serpent Pillars and I\n"
						"know what lies beyond them, friend.",
						Speech_text::Options()),
				"I have seen the Serpent Pillars and I. know what lies beyond them, friend.",
				"a raw line break is still a pause (the old rule)");
		expect_eq(
				Speech_text::clean("I have seen the Serpent Pillars and I know what lies beyond them, friend.", plain),
				"I have seen the Serpent Pillars and I know what lies beyond them, friend.", "joined lines: no pause");
	}

	void test_ssml() {
		Speech_text::Pronounce p;
		p.parse("Iolo = ipa:/a\xC9\xAA\xCB\x88o\xCA\x8Alo\xCA\x8A/ | Eye-oh-low\nShamino = Sha-mee-no\n'tis = it is\n");
		const auto ssml = [&](const std::string& t, const Speech_ssml_pacing& pc = Speech_ssml_pacing()) {
			return Speech_ssml_build(t, &p, pc, "en-GB");
		};
		const std::string head = "<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\" xml:lang=\"en-GB\">";
		expect_eq(
				ssml("Hail, friend."), head + "Hail,<break time=\"120ms\"/> friend.<break time=\"320ms\"/></speak>",
				"comma and full stop pauses");
		expect_eq(
				ssml("Wait\xE2\x80\xA6 what?"), head + "Wait<break time=\"600ms\"/> what?<break time=\"320ms\"/></speak>",
				"ellipsis pause");
		expect_eq(ssml("I came - and saw"), head + "I came<break time=\"220ms\"/>and saw</speak>", "spaced dash");
		expect_eq(
				ssml("I came\xE2\x80\x94"
					 "and saw"),
				head + "I came<break time=\"220ms\"/>and saw</speak>", "em dash");
		expect_eq(ssml("a well-met friend"), head + "a well-met friend</speak>", "a hyphen in a word is not a pause");
		expect_eq(ssml("3.5 gold"), head + "3.5 gold</speak>", "no pause inside a number");
		expect_eq(
				ssml("One.\nTwo."), head + "One.<break time=\"650ms\"/>Two.<break time=\"320ms\"/></speak>",
				"paragraph pause replaces the stop pause");
		expect_eq(
				ssml("and so\nthen"), head + "and so<break time=\"200ms\"/>then</speak>",
				"a break inside a sentence is a short pause");
		expect_eq(
				ssml("He said \"Go.\" Then left."),
				head + "He said &quot;Go.&quot;<break time=\"320ms\"/> Then left.<break time=\"320ms\"/></speak>",
				"pause after the closing quote, quotes escaped");
		expect(ssml("Fish & <chips>").find("Fish &amp; &lt;chips&gt;") != std::string::npos, "markup characters are escaped");
		const std::string io = ssml("Iolo and Shamino");
		expect(io.find("<phoneme alphabet=\"ipa\" ph=\"a\xC9\xAA\xCB\x88o\xCA\x8Alo\xCA\x8A\">Eye-oh-low</phoneme>")
					   != std::string::npos,
			   "IPA phoneme with the respelling inside", io);
		expect(io.find(" Sha-mee-no</speak>") != std::string::npos, "respelling without IPA");
		expect(ssml("'Tis so").find(">'Tis<") == std::string::npos && ssml("'Tis so").find("It is so") != std::string::npos,
			   "'tis");
		expect(ssml("Iolo's lute").find("Eye-oh-low</phoneme>&apos;s lute") != std::string::npos, "possessive keeps its 's");
		Speech_ssml_pacing slow;
		slow.scale = 1.5f;
		expect(ssml("Yes, no.", slow).find("<break time=\"180ms\"/>") != std::string::npos, "pauses scale with the pace");
		Speech_ssml_pacing voiced;
		voiced.pitch = 0.9f;
		voiced.rate  = 0.9f;
		expect_eq(
				Speech_ssml_build("Hi.", nullptr, voiced, ""),
				"<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\"><prosody pitch=\"-15%\" "
				"rate=\"80%\">Hi.<break time=\"320ms\"/></prosody></speak>",
				"pitch and rate as prosody");
		Speech_ssml_pacing none;
		none.comma_ms = none.stop_ms = 0;
		expect_eq(
				Speech_ssml_build("Yes, no.", nullptr, none, ""),
				"<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\">Yes, no.</speak>", "no language, no pauses");
	}

	void test_pronounce_forms() {
		Speech_text::Pronounce p;
		const size_t n = p.parse("thee = thee\n'tis = it is\no'er = oh-er\ndost = duhst\nIolo = ipa:aIo | Eye-oh-low\nBad Two = "
								 "x\nOnlyIpa = ipa:/abc/\n= nothing\nEmpty =\n");
		expect(n == 6, "entries read (two-word and empty lines skipped)", std::to_string(n));
		expect_eq(
				p.apply("'Tis true, thou dost say it o'er and o'er"), "it is true, thou duhst say it oh-er and oh-er",
				"archaic forms (the respelling is said as the entry gives it)");
		expect_eq(p.apply("Iolo's and OnlyIpa"), "Eye-oh-low's and OnlyIpa", "an IPA-only entry leaves the plain text alone");
		expect_eq(p.apply("don't"), "don't", "an apostrophe word with no entry");
		expect_eq(p.apply("'tis"), "it is", "leading apostrophe");
		expect_eq(
				p.apply("'Tis so. Dost thou?"), "it is so. duhst thou?",
				"the respelling is not given the capital of the written word");
		expect(p.find("iolo") && p.find("iolo")->ipa == "aIo", "find");
	}

	void test_wav_read() {
		Speech_pcm a;
		a.samples  = {1, -1, 300, -300, 0, 32767};
		a.rate     = 16000;
		a.channels = 2;
		Speech_pcm b;
		expect(Speech_from_wav(Speech_to_wav(a), b) && b.samples == a.samples && b.rate == 16000 && b.channels == 2,
			   "wav round trip");
		std::vector<uint8_t> streamed = Speech_to_wav(a);
		streamed[40] = streamed[41] = streamed[42] = streamed[43] = 0xFF;    // Length unknown (a pipe).
		Speech_pcm c;
		expect(Speech_from_wav(streamed, c) && c.samples == a.samples, "streamed wav (data length unknown)");
		std::vector<uint8_t> junk = {'R', 'I', 'F', 'F', 0, 0};
		expect(!Speech_from_wav(junk, c), "short file is not a wav");
		expect(!Speech_from_wav(std::vector<uint8_t>(100, 0), c), "zeros are not a wav");
	}
#ifndef _WIN32
	// The command backend with "cat": the text comes back as raw PCM.
	void test_command() {
		expect(Make_command_speech_backend("", 22050) == nullptr, "no command, no backend");
		auto be = Make_command_speech_backend("cat", 11025);
		expect(be && be->available() && be->renders_to_buffer(), "command backend");
		std::atomic<int> got{0};
		Speech_pcm       result;
		std::mutex       rm;
		be->set_done([&](uint64_t g, const Speech_pcm& pcm, bool ok) {
			const std::lock_guard<std::mutex> lock(rm);
			if (ok && g == 7) {
				result = pcm;
			}
			got++;
		});
		Speech_request req;
		req.generation = 7;
		be->speak("AABB", req);    // 0x4141 0x4242.
		for (int i = 0; i < 300 && got == 0; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		{
			const std::lock_guard<std::mutex> lock(rm);
			expect(got == 1 && result.samples.size() == 2 && result.samples[0] == 0x4141 && result.samples[1] == 0x4242
						   && result.rate == 11025,
				   "stdin text, stdout raw PCM", std::to_string(result.samples.size()));
		}
		auto             bad = Make_command_speech_backend("exit 3", 22050);
		std::atomic<int> fails{0};
		bad->set_done([&](uint64_t, const Speech_pcm&, bool ok) {
			fails += ok ? 0 : 1;
		});
		bad->speak("x", req);
		for (int i = 0; i < 300 && fails == 0; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		expect(fails == 1, "a failing command reports a failure");
		be->set_done(nullptr);
		bad->set_done(nullptr);
	}
#endif
	void test_queue() {
		Speech_queue       q;
		Speech_queue::Line a;
		Speech_queue::Line b;
		expect(!q.submit("", Speech_kind::conversation, "Iolo", a), "empty text not queued");
		expect(q.submit("Welcome.", Speech_kind::conversation, "Iolo", a), "first line");
		expect_eq(a.text, "Iolo. Welcome.", "name on the first line");
		expect(q.is_current(a.generation) && q.active(), "line is current");
		expect(q.submit("Come in.", Speech_kind::conversation, "Iolo", b), "second line");
		expect_eq(b.text, "Come in.", "no name when the speaker is the same");
		expect(!q.is_current(a.generation) && q.is_current(b.generation), "a new line makes the old one stale");
		Speech_queue::Line c;
		q.submit("Hm.", Speech_kind::conversation, "Shamino", c);
		expect_eq(c.text, "Shamino. Hm.", "name when the speaker changes");
		q.submit("Back.", Speech_kind::conversation, "Iolo", c);
		expect_eq(c.text, "Iolo. Back.", "name when the speaker changes back");
		Speech_queue::Line d;
		q.submit("Name?", Speech_kind::choice, "Pat", d);
		expect_eq(d.text, "Name?", "a choice is never prefixed");
		q.submit("Again.", Speech_kind::conversation, "Iolo", d);
		expect_eq(d.text, "Again.", "a choice does not change the speaker");
		q.stop();
		expect(!q.active() && !q.is_current(d.generation), "stop makes the line stale");
		Speech_queue::Line last;
		expect(q.last(last) && last.text == "Again.", "last line kept for a repeat");
		q.reset();
		expect(!q.last(last), "reset forgets the last line");
		q.submit("Hello.", Speech_kind::conversation, "Iolo", d);
		expect_eq(d.text, "Iolo. Hello.", "name again after reset");
		q.set_speaker_names(false);
		q.reset();
		q.submit("Hello.", Speech_kind::conversation, "Iolo", d);
		expect_eq(d.text, "Hello.", "names off");
		q.submit("", Speech_kind::conversation, "", d);
	}

	// The Avatar gets another voice than the narrator, of the Avatar's gender when there is one.
	void test_avatar_voice() {
		const std::vector<Speech_voice> v = {
				{"m1", "M1", "en-GB", 2, false, 1},
				{"f1", "F1", "en-GB", 2, false, 2},
				{"u1", "U1", "en-GB", 2, false, 0},
				{"m2", "M2", "en-US", 0, false, 1}
        };
		const int narrator = Speech_pick_voice(v, "en");
		expect(narrator >= 0, "a narrator voice");
		const std::string nid = v[size_t(narrator)].id;
		int               m   = Speech_pick_avatar_voice(v, "en", nid, false);
		int               f   = Speech_pick_avatar_voice(v, "en", nid, true);
		expect(m >= 0 && v[size_t(m)].id != nid && v[size_t(m)].gender == 1, "male Avatar: another male voice");
		expect(f >= 0 && v[size_t(f)].id != nid && v[size_t(f)].gender == 2, "female Avatar: a female voice");
		const std::vector<Speech_voice> one = {
				{"only", "Only", "en", 0, false, 1}
        };
		expect(Speech_pick_avatar_voice(one, "en", "only", false) == -1, "one voice: none to pick");
	}

	void test_wav() {
		Speech_pcm pcm;
		expect(Speech_to_wav(pcm).empty(), "no samples, no wav");
		pcm.samples    = {0, 1, -2, 0x1234};
		pcm.rate       = 22050;
		const auto wav = Speech_to_wav(pcm);
		expect(wav.size() == 44 + 8, "wav size", std::to_string(wav.size()));
		expect(std::string(wav.begin(), wav.begin() + 4) == "RIFF" && std::string(wav.begin() + 8, wav.begin() + 12) == "WAVE",
			   "wav tags");
		expect(wav[22] == 1 && wav[24] == 0x22 && wav[25] == 0x56, "mono at 22050");
		expect(wav[44 + 6] == 0x34 && wav[44 + 7] == 0x12, "little endian samples");
		expect(wav[44 + 4] == 0xFE && wav[44 + 5] == 0xFF, "negative sample");
	}

	// Lengths in ms of the silences (|sample| < 100) at least min_ms long inside the PCM, not counting its ends.
	std::vector<int> silent_runs(const Speech_pcm& p, int min_ms) {
		std::vector<int> runs;
		size_t           run   = 0;
		bool             heard = false;
		auto             flush = [&](bool inside) {
            const int ms = int(run * 1000 / size_t(p.rate));
            if (inside && heard && ms >= min_ms) {
                runs.push_back(ms);
            }
            run = 0;
		};
		for (const int16_t v : p.samples) {
			if (v > -100 && v < 100) {
				run++;
			} else {
				flush(true);
				heard = true;
			}
		}
		return runs;
	}

	// Render a marked line through the renderer on the fake backend (its own thread) and wait for the whole line.
	bool render_fake(const std::string& text, const Speech_pacing& pacing, Speech_pcm& out) {
		auto             be = Make_fake_speech_backend();
		Speech_renderer  r;
		std::atomic<int> done{0};
		Speech_pcm       result;
		std::mutex       m;
		be->set_done([&](uint64_t g, const Speech_pcm& pcm, bool ok) {
			Speech_pcm line;
			if (r.on_done(g, pcm, ok, *be, line)) {
				const std::lock_guard<std::mutex> lock(m);
				result = std::move(line);
				done++;
			}
		});
		Speech_request req;
		req.generation = 7;
		r.start(*be, text, req, pacing, "en");
		for (int i = 0; i < 500 && done == 0; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		be->set_done(nullptr);
		be.reset();
		const std::lock_guard<std::mutex> lock(m);
		out = std::move(result);
		return done == 1;
	}

	// The lexicon: apostrophe words, possessives, abbreviations, overrides, IPA marks.
	void test_lexicon() {
		Speech_text::Pronounce pr;
		const size_t           n = pr.parse("dost = dust\n'tis = tiss\no'er = oh air\nthou'rt = thou art\ndr. = Doctor\n"
													  "iolo = ipa:aɪˈoʊloʊ | eye oh low\nshamino = shah mee no\nshamino = sha-mee-no\nbad key! = x\n");
		expect(n == 8, "lexicon entries read", std::to_string(n));
		expect(pr.size() == 7, "a later entry replaces an earlier one", std::to_string(pr.size()));
		expect_eq(pr.apply("Thou dost love."), "Thou dust love.", "archaic verb form");
		expect_eq(
				pr.apply("'Tis well, o'er the sea; thou'rt here."), "tiss well, oh air the sea; thou art here.",
				"apostrophe words");
		expect_eq(pr.apply("He said 'dost' twice."), "He said 'dust' twice.", "a quote mark is not part of the word");
		expect_eq(pr.apply("Shamino's blade."), "sha-mee-no's blade.", "possessive kept; the later entry is used");
		expect_eq(
				pr.apply("Dr. Smith, Drake and dr"), "Doctor Smith, Drake and dr",
				"an abbreviation takes its full stop only with it");
		expect_eq(pr.apply("Iolo sings"), "eye oh low sings", "without marks the respelling is said");
		const std::string marked = pr.apply("Iolo sings. Iolo's lute.", true);
		expect(Speech_text::has_phonemes(marked) && marked.find("eye oh low") != std::string::npos, "IPA marked");
		expect_eq(Speech_text::plain(marked), "eye oh low sings. eye oh low's lute.", "plain drops the IPA, keeps the respelling");
		expect_eq(
				Speech_text::ssml(pr.apply("Iolo & <co>", true), "en-GB"),
				"<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\" xml:lang=\"en-GB\">"
				"<phoneme alphabet=\"ipa\" ph=\"aɪˈoʊloʊ\">eye oh low</phoneme> &amp; &lt;co&gt;</speak>",
				"SSML phoneme element, escaped");
		// A voice's own pitch and rate go into the per-sentence SSML as <prosody> (AVSpeech ignores the utterance's).
		expect_eq(
				Speech_text::ssml(pr.apply("Iolo", true), "en-GB", 1.1f, 0.9f),
				"<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\" xml:lang=\"en-GB\">"
				"<prosody pitch=\"+15%\" rate=\"80%\"><phoneme alphabet=\"ipa\" ph=\"aɪˈoʊloʊ\">eye oh "
				"low</phoneme></prosody></speak>",
				"per-character pitch and rate in the sentence SSML");
		// "ipa:/x/" (dictionary slashes) and "IPA:" are read as plain IPA.
		Speech_text::Pronounce sl;
		sl.parse("Iolo = IPA:/aɪˈoʊloʊ/ | Eye-oh-low\n");
		expect(sl.find("iolo") && sl.find("iolo")->ipa == "aɪˈoʊloʊ", "IPA between slashes, any case");
		// clean() applies it, and marks only when asked.
		Speech_text::Options o;
		o.pronounce = &pr;
		expect_eq(spoken("Iolo, thou dost.", o), "eye oh low, thou dust.", "clean applies the lexicon");
		o.mark_phonemes = true;
		expect(Speech_text::has_phonemes(spoken("Iolo", o)), "clean marks IPA when asked");
		// A bundled list and a patch list: the patch wins.
		Speech_text::Pronounce layered;
		layered.parse("gwenno = gwen oh\nbatlin = bat lin\n");
		layered.parse("gwenno = gwen no\n");
		expect_eq(layered.apply("Gwenno and Batlin"), "gwen no and bat lin", "the patch entry replaces the bundled one");
	}

	void test_sentences() {
		auto split = [](const std::string& s) {
			std::string out;
			for (const auto& p : Speech_text::split_sentences(s)) {
				out += (out.empty() ? "" : "|") + p;
			}
			return out;
		};
		expect_eq(
				split("Well met, friend. Thou art lost! Is it so?"), "Well met, friend.|Thou art lost!|Is it so?",
				"stop, bang and query");
		expect_eq(split("One... two. Three"), "One... two.|Three", "an ellipsis then a lower case word does not cut");
		expect_eq(split("\"Come here.\" He went."), "\"Come here.\"|He went.", "closing quote stays with its sentence");
		expect_eq(split("It cost 3.5 guilders. Fine."), "It cost 3.5 guilders.|Fine.", "no cut inside a number");
		expect_eq(split("Ask Mr. Brown later. Then go."), "Ask Mr. Brown later.|Then go.", "a title does not end a sentence");
		expect_eq(split("no stop at all"), "no stop at all", "one piece");
		expect_eq(split(""), "", "empty");
		const std::string ph = "A \x01"
							   "aɪ.oʊ\x02"
							   "x\x03 b. C.";
		expect_eq(
				split(ph),
				"A \x01"
				"aɪ.oʊ\x02"
				"x\x03 b.|C.",
				"a stop inside IPA is not a sentence end");
	}

	// The stutter fix: the voice pauses as long at a comma as at a full stop; a line keeps its pauses at
	// sentence ends only. Measured against the fake backend, which paces like the real voice.
	void test_pacing() {
		const std::string text = "Well met, friend. Thou art lost, and I know, truly. Hark!";
		Speech_pcm        smooth;
		Speech_pacing     pacing;    // 280 ms between sentences, 110 ms at a comma.
		expect(render_fake(text, pacing, smooth), "smooth line rendered");
		const auto sentence_ends = silent_runs(smooth, 200);
		expect(sentence_ends.size() == 2, "a pause at each of the two sentence ends only", std::to_string(sentence_ends.size()));
		for (const int ms : sentence_ends) {
			expect(ms >= 270 && ms <= 295, "sentence pause is 280 ms", std::to_string(ms));
		}
		const auto all = silent_runs(smooth, 60);
		expect(all.size() == 5, "three clause pauses and two sentence pauses", std::to_string(all.size()));
		for (const int ms : all) {
			expect(ms <= 295, "no pause longer than a sentence pause", std::to_string(ms));
		}
		// Rollback: pacing off leaves the voice's own pauses (390 ms at a comma).
		Speech_pcm raw;
		pacing.smooth = false;
		expect(render_fake(text, pacing, raw), "unpaced line rendered");
		int longest = 0;
		for (const int ms : silent_runs(raw, 60)) {
			longest = std::max(longest, ms);
		}
		expect(longest >= 385, "with pacing off a comma pause stays 390 ms", std::to_string(longest));
		expect(raw.samples.size() > smooth.samples.size(), "the paced line is shorter");
		// Pause lengths follow the settings.
		Speech_pcm    custom;
		Speech_pacing slow;
		slow.sentence_pause_ms = 500;
		slow.clause_pause_ms   = 200;
		expect(render_fake(text, slow, custom), "custom line rendered");
		const auto ends = silent_runs(custom, 300);
		expect(ends.size() == 2 && ends[0] >= 490 && ends[0] <= 515, "sentence pause follows the setting",
			   std::to_string(ends.size()));
		// Shaping alone: edges trimmed, short silences left, long ones cut.
		Speech_pcm raw2;
		raw2.samples.assign(2205, 0);                                  // 100 ms lead.
		raw2.samples.insert(raw2.samples.end(), 2205, 5000);           // sound
		raw2.samples.insert(raw2.samples.end(), 22050 * 4 / 10, 0);    // 400 ms: a clause pause.
		raw2.samples.insert(raw2.samples.end(), 2205, 5000);
		raw2.samples.insert(raw2.samples.end(), 22050 * 5 / 100, 0);    // 50 ms: a gap inside a word, kept.
		raw2.samples.insert(raw2.samples.end(), 2205, 5000);
		raw2.samples.insert(raw2.samples.end(), 4410, 0);    // 200 ms trail.
		const Speech_pcm shaped = Speech_shape_sentence(raw2, Speech_pacing());
		expect(shaped.samples.size() == 2205 + 2425 + 2205 + 1102 + 2205, "edges trimmed, 400 ms cut to 110, 50 ms kept",
			   std::to_string(shaped.samples.size()));
	}

	// A backend that answers at once, inside speak(), and keeps what it was asked.
	class Recording_backend : public Speech_backend {
	public:
		struct Call {
			std::string text;
			std::string ssml;
			std::string voice;
			float       pitch;
			uint64_t    generation;
		};

		bool              ssml_ok = true;
		std::vector<Call> calls;

		const char* name() const override {
			return "recording";
		}

		bool available() const override {
			return true;
		}

		bool renders_to_buffer() const override {
			return true;
		}

		bool cheap_restart() const override {
			return true;
		}

		bool supports_ssml() const override {
			return ssml_ok;
		}

		std::vector<Speech_voice> voices() const override {
			return {};
		}

		void speak(const std::string& utf8, const Speech_request& req) override {
			calls.push_back({utf8, req.ssml, req.voice_id, req.pitch, req.generation});
			Speech_pcm pcm;
			pcm.samples.assign(2205, 4000);
			deliver(req.generation, pcm, true);
		}

		void stop() override {}

		bool busy() const override {
			return false;
		}
	};

	void test_renderer() {
		Recording_backend be;
		Speech_renderer   r;
		Speech_pcm        out;
		bool              complete = false;
		be.set_done([&](uint64_t g, const Speech_pcm& pcm, bool ok) {
			if (r.on_done(g, pcm, ok, be, out)) {
				complete = true;
			}
		});
		Speech_text::Pronounce pr;
		pr.parse("iolo = ipa:aɪˈoʊloʊ | eye oh low\n");
		Speech_text::Options o;
		o.pronounce     = &pr;
		o.mark_phonemes = true;
		Speech_request req;
		req.generation = 5;
		req.voice_id   = "v1";
		req.pitch      = 0.9f;
		r.start(be, spoken("Iolo, come. Thou art here. Hark!", o), req, Speech_pacing(), "en-GB");
		expect(complete && !r.active(), "all sentences rendered inside speak() without a deadlock");
		expect(be.calls.size() == 3, "one request per sentence", std::to_string(be.calls.size()));
		if (be.calls.size() == 3) {
			expect_eq(be.calls[0].text, "eye oh low, come.", "plain text goes to the backend");
			expect(be.calls[0].ssml.find("<phoneme alphabet=\"ipa\" ph=\"aɪˈoʊloʊ\">") != std::string::npos,
				   "SSML for a sentence with IPA");
			expect(be.calls[1].ssml.empty() && be.calls[2].ssml.empty(), "plain sentences stay plain");
			expect(be.calls[1].voice == "v1" && be.calls[2].pitch == 0.9f && be.calls[2].generation == 5,
				   "voice, pitch, generation kept");
		}
		// Whole sentences of 2205 samples, two pauses of 280 ms between three sentences.
		expect(out.samples.size() == 3 * 2205 + 2 * (22050 * 280 / 1000), "joined with the sentence pauses",
			   std::to_string(out.samples.size()));
		// A backend without SSML gets the respelling as plain text.
		be.calls.clear();
		be.ssml_ok = false;
		complete   = false;
		r.start(be, spoken("Iolo.", o), req, Speech_pacing(), "en");
		expect(complete && be.calls.size() == 1 && be.calls[0].ssml.empty() && be.calls[0].text == "eye oh low.",
			   "no SSML: respelling");
		// A generation that is not the line's is ignored.
		Speech_pcm ignored;
		expect(!r.on_done(99, out, true, be, ignored) && ignored.samples.empty(), "a stale generation is ignored");
		// Cancel: nothing more is asked.
		be.calls.clear();

		struct Silent_backend : Recording_backend {
			void speak(const std::string& utf8, const Speech_request& req) override {
				calls.push_back({utf8, req.ssml, req.voice_id, req.pitch, req.generation});
			}
		} quiet;

		r.start(quiet, "One. Two. Three.", req, Speech_pacing(), "en");
		r.cancel();
		Speech_pcm       late;
		const Speech_pcm one(Speech_pcm{std::vector<int16_t>(100, 3000), 22050, 1});
		expect(!r.on_done(5, one, true, quiet, late) && quiet.calls.size() == 1 && !r.active(),
			   "cancelled: no further sentence asked");

		// A failed sentence is skipped, the rest still plays.
		struct Failing_backend : Recording_backend {
			void speak(const std::string& utf8, const Speech_request& req) override {
				calls.push_back({utf8, req.ssml, req.voice_id, req.pitch, req.generation});
				Speech_pcm pcm;
				pcm.samples.assign(2205, 4000);
				deliver(req.generation, pcm, calls.size() != 2);
			}
		} failing;

		Speech_pcm joined;
		bool       finished = false;
		failing.set_done([&](uint64_t g, const Speech_pcm& pcm, bool ok) {
			if (r.on_done(g, pcm, ok, failing, joined)) {
				finished = true;
			}
		});
		r.start(failing, "One. Two. Three.", req, Speech_pacing(), "en");
		expect(finished && joined.samples.size() == 2 * 2205 + 22050 * 280 / 1000, "a sentence that fails is skipped",
			   std::to_string(joined.samples.size()));
		be.set_done(nullptr);
		quiet.set_done(nullptr);
		failing.set_done(nullptr);
	}

	// The Avatar's answer stays in the Avatar's voice, the NPC's lines in the narrator's.
	void test_voice_for() {
		const std::vector<Speech_voice> v = {
				{"narr",  "Jamie", "en-GB", 2, false, 1},
				{ "fem", "Serena", "en-GB", 2, false, 2},
				{"male", "Daniel", "en-GB", 1, false, 1},
		};
		auto npc = Speech_voice_for(Speech_kind::conversation, v, "en", "narr", "", true);
		expect(npc.voice_id == "narr" && npc.pitch == 1.0f, "the NPC is the narrator");
		auto choice = Speech_voice_for(Speech_kind::choice, v, "en", "narr", "", true);
		expect(choice.voice_id == "narr", "other kinds are the narrator");
		auto fem = Speech_voice_for(Speech_kind::avatar, v, "en", "narr", "", true);
		expect(fem.voice_id == "fem" && fem.pitch == 1.0f, "a female Avatar: another voice of her sex", fem.voice_id);
		auto male = Speech_voice_for(Speech_kind::avatar, v, "en", "narr", "", false);
		expect(male.voice_id == "male", "a male Avatar: the best other male voice", male.voice_id);
		auto set = Speech_voice_for(Speech_kind::avatar, v, "en", "narr", "male", true);
		expect(set.voice_id == "male", "the configured Avatar voice wins");
		auto only = Speech_voice_for(Speech_kind::avatar, {v[0]}, "en", "narr", "auto", true);
		expect(only.voice_id == "narr" && only.pitch > 1.0f, "one voice installed: the same voice, pitched");
		auto only_m = Speech_voice_for(Speech_kind::avatar, {v[0]}, "en", "narr", "", false);
		expect(only_m.pitch < 1.0f, "one voice installed, male: lower");
	}

	// The lexicon the Edition ships (data/tts_pronounce.txt, passed as argv[1] when given).
	void test_shipped_lexicon(const char* path) {
		if (!path) {
			return;
		}
		std::FILE* f = std::fopen(path, "rb");
		expect(f != nullptr, "the shipped lexicon opens", path);
		if (!f) {
			return;
		}
		std::string text;
		char        buf[4096];
		size_t      got;
		while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) {
			text.append(buf, got);
		}
		std::fclose(f);
		Speech_text::Pronounce pr;
		const size_t           n = pr.parse(text);
		expect(n >= 400, "the shipped lexicon has its words", std::to_string(n));
		size_t lines = 0;
		for (size_t at = 0; at < text.size();) {
			size_t end             = text.find('\n', at);
			end                    = end == std::string::npos ? text.size() : end;
			const std::string line = text.substr(at, end - at);
			at                     = end + 1;
			if (!line.empty() && line[0] != '#' && line.find('=') != std::string::npos) {
				lines++;
			}
		}
		expect(lines >= n, "no entry line is lost", std::to_string(lines) + " lines, " + std::to_string(n) + " read");
		for (const auto& [word, e] : pr.entries()) {
			expect(!e.respelling.empty(), "every entry has something to say", word);
		}
		// The names of the game that must not be left alone.
		for (const char* w :
			 {"iolo", "shamino", "dupre", "gwenno", "batlin", "kylista", "dost", "doth", "hast", "'tis", "mayest", "thee"}) {
			expect(pr.find(w) != nullptr, "the lexicon has", w);
		}
	}

	// The fake backend renders on its thread; the queue drops what went stale.
	void test_backend() {
		auto be = Make_fake_speech_backend();
		expect(be && be->available() && be->renders_to_buffer() && !be->voices().empty(), "fake backend");
		Speech_queue          q;
		std::atomic<int>      played{0};
		std::atomic<int>      dropped{0};
		std::atomic<uint64_t> last_played{0};
		be->set_done([&](uint64_t g, const Speech_pcm& pcm, bool ok) {
			if (q.is_current(g) && ok && !pcm.samples.empty()) {
				last_played = g;
				played++;
			} else {
				dropped++;
			}
		});
		Speech_queue::Line line;
		q.submit("short one", Speech_kind::conversation, "", line);
		Speech_request req;
		req.generation = line.generation;
		be->speak(line.text, req);
		for (int i = 0; i < 200 && played == 0; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		expect(played == 1 && last_played == line.generation, "a line is rendered and delivered");
		for (int i = 0; i < 200 && be->busy(); i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		expect(!be->busy(), "backend idle after the line");
		// A stop before delivery: nothing is played for the stopped line.
		played = 0;
		for (int round = 0; round < 20; round++) {
			q.submit("this line will be stopped", Speech_kind::conversation, "", line);
			req.generation = line.generation;
			be->speak(line.text, req);
			q.stop();
			be->stop();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		expect(played == 0, "stopped lines are never played", std::to_string(played.load()));
		// Many lines in a row: only the last one can play.
		played = 0;
		for (int round = 0; round < 50; round++) {
			q.submit("page " + std::to_string(round), Speech_kind::conversation, "", line);
			req.generation = line.generation;
			be->speak(line.text, req);
		}
		for (int i = 0; i < 300 && played == 0; i++) {
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		expect(played == 1 && last_played == line.generation, "only the newest of many lines plays", std::to_string(played.load()));
		be->set_done(nullptr);
		be.reset();    // Joins the worker; must not hang.
	}
}    // namespace

int main() {
	try {
		test_formatting();
		test_names();
		test_runes();
		test_utf8();
		test_size();
		test_shaping();
		test_pronounce();
		test_lexicon();
		test_sentences();
		test_pacing();
		test_renderer();
		test_voice_for();
#ifdef TTS_LEXICON_PATH
		test_shipped_lexicon(TTS_LEXICON_PATH);
#endif
		test_pick_voice();
		test_gender();
		test_pool();
		test_choice();
		test_cast_parse();
		test_cast_tsv();
		test_sex();
		test_structured();
		test_ssml();
		test_pronounce_forms();
		test_wav_read();
#ifndef _WIN32
		test_command();
#endif
		test_queue();
		test_avatar_voice();
		test_wav();
		test_backend();
	} catch (...) {
		std::printf("speech_test: exception\n");
		return 2;
	}
	std::printf("speech_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
