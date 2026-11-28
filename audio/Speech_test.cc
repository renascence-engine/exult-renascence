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
		test_pick_voice();
		test_wav_read();
#ifndef _WIN32
		test_command();
#endif
		test_queue();
		test_wav();
		test_backend();
	} catch (...) {
		std::printf("speech_test: exception\n");
		return 2;
	}
	std::printf("speech_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
