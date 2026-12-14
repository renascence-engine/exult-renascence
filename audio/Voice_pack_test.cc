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
#include "Voice_pack.h"

#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

/*
 *  Unit tests of the voice clip pack layer (contract .agents/tasks/voice/pack-format.md, section 7). No engine, no
 *  audio device. The pack on disk is made by the test in a folder of its own and removed by its exact path.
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

	void near_eq(double got, double want, const char* what) {
		checks++;
		if (std::fabs(got - want) > 1e-6) {
			failed++;
			std::printf("FAIL %s: got %.9f want %.9f\n", what, got, want);
		}
	}

	const char* const header
			= "# sir-voice-pack 1 game=si lang=en hash=fnv1a64 norm=1 audio=ogg-mono-22050\nhash\tspeaker\tkind\tms\tcast\tfile\n";

	void test_vectors() {
		// Contract section 1, the three vectors. The player's name in the first three is Zed.
		const std::string v1 = Voice_pack::normalise("  Hello,\n\tZed.  ", "Zed");
		expect_eq(v1, "Hello, {avatar}.", "vector 1 normalised");
		expect_eq(Voice_pack::hash_hex(v1), "10150a8c657a6342", "vector 1 hash");
		const std::string v2 = Voice_pack::normalise("Thou art welcome,  Zed.*Speak thy mind, and be quick about it!", "Zed");
		expect_eq(v2, "Thou art welcome, {avatar}. Speak thy mind, and be quick about it!", "vector 2 normalised");
		expect_eq(Voice_pack::hash_hex(v2), "c922d099738dc73a", "vector 2 hash");
		const std::string v3 = Voice_pack::normalise(
				"Caf\xc3\xa9\xc2\xa0\xe2\x80\x9c"
				"bark\xe2\x80\x9d",
				"Zed");
		expect_eq(
				v3,
				"Caf\xc3\xa9 \xe2\x80\x9c"
				"bark\xe2\x80\x9d",
				"vector 3 normalised");
		expect_eq(Voice_pack::hash_hex(v3), "3461cbe174a4a3ca", "vector 3 hash");
		expect_eq(Voice_pack::hash_hex(""), "cbf29ce484222325", "empty string hash");
		expect_eq(Voice_pack::key_of(" * \n", ""), "", "text empty after step 4 has no key");
	}

	void test_normalise_steps() {
		expect_eq(Voice_pack::normalise("Zed", "Zed"), "{avatar}", "name alone");
		expect_eq(
				Voice_pack::normalise("Zedd and Zed's zed Zed", "Zed"), "Zedd and Zed's zed {avatar}",
				"whole word, case sensitive, apostrophe is part of a word");
		expect_eq(Voice_pack::normalise("(Zed) Zed,Zed", "Zed"), "({avatar}) {avatar},{avatar}", "punctuation is a boundary");
		expect_eq(Voice_pack::normalise("Zed1 1Zed", "Zed"), "Zed1 1Zed", "digits are part of a word");
		expect_eq(Voice_pack::normalise("Hi Zed", ""), "Hi Zed", "an empty name is skipped");
		expect_eq(Voice_pack::normalise("a*b**c", ""), "a b c", "star is a space, runs collapse");
		expect_eq(
				Voice_pack::normalise(
						"a\r\nb\tc\xc2\x85"
						"d\xc2\xa0"
						"e\x0b"
						"f",
						""),
				"a b c d e f", "whitespace set");
		expect_eq(Voice_pack::normalise("\xc2\xa0 x \xc2\x85", ""), "x", "trim");
		expect_eq(Voice_pack::normalise("Ab,\"Cd\"  ^x", ""), "Ab,\"Cd\" ^x", "nothing else changes");
		expect_eq(
				Voice_pack::normalise(
						"\xc3\xa9"
						"e\xcc\x81",
						""),
				"\xc3\xa9"
				"e\xcc\x81",
				"no Unicode normalisation");
		expect_eq(Voice_pack::normalise("Zed\xc3\xa9", "Zed"), "Zed\xc3\xa9", "a multi-byte letter after the name is a word char");
	}

	void test_distance() {
		expect_eq(std::to_string(Voice_pack::distance(3, 4)).substr(0, 4), "5.00", "distance");
		const double want[][2] = {
				{ 0,  1.0},
                { 4,  1.0},
                { 8,  0.5},
                {16, 0.25}
        };
		for (const auto& w : want) {
			near_eq(Voice_pack::bark_gain(w[0]), w[1], ("gain at d=" + std::to_string(int(w[0]))).c_str());
		}
		near_eq(Voice_pack::bark_gain(16.01), 0.0, "gain beyond 16 tiles");
		near_eq(Voice_pack::bark_gain(10), 0.4, "gain at 10");
		double l, r;
		Voice_pack::pan_gains(0, l, r);
		near_eq(l, std::sqrt(0.5), "pan centre left");
		near_eq(r, std::sqrt(0.5), "pan centre right");
		Voice_pack::pan_gains(-16, l, r);
		near_eq(l, 1.0, "pan far west left");
		near_eq(r, 0.0, "pan far west right");
		Voice_pack::pan_gains(16, l, r);
		near_eq(l, 0.0, "pan far east left");
		near_eq(r, 1.0, "pan far east right");
		Voice_pack::pan_gains(40, l, r);
		near_eq(r, 1.0, "pan clamps east");
		Voice_pack::pan_gains(8, l, r);
		near_eq(l * l + r * r, 1.0, "equal power");
		// The combined cases of the contract: d = 0, 4, 8, 16 with dx = -16, 0, 16.
		for (const int d : {0, 4, 8, 16}) {
			for (const int dx : {-16, 0, 16}) {
				Voice_pack::pan_gains(dx, l, r);
				const double g = Voice_pack::bark_gain(d);
				near_eq(g * g * (l * l + r * r), g * g, "power is the gain squared");
			}
		}
	}

	std::string row(const char* hash, const char* speaker, const char* kind, const char* file) {
		return std::string(hash) + "\t" + speaker + "\t" + kind + "\t1200\tcast\t" + file + "\n";
	}

	void test_index() {
		const std::string H = "0123456789abcdef";
		Voice_pack::Index ix;
		std::string       why;
		const std::string tsv = std::string(header) + row("0123456789abcdef", "n1", "page", "clips/01/0123456789abcdef.n1.ogg")
								+ row("0123456789abcdef", "f3", "page", "clips/01/0123456789abcdef.f3.ogg")
								+ row("0123456789abcdef", "-", "page", "clips/01/0123456789abcdef.any.ogg")
								+ row("fedcba9876543210", "-", "bark", "clips/fe/fedcba9876543210.any.ogg")
								+ row("fedcba9876543210", "-", "page", "clips/fe/page.ogg") + "# comment\n"
								+ row("0123456789ABCDEF", "n1", "page", "clips/x.ogg")      // upper case hash
								+ row("0123456789abcdef", "x9", "page", "clips/x.ogg")      // bad speaker
								+ row("0123456789abcdef", "n2", "page", "../escape.ogg")    // leaves the folder
								+ row("0123456789abcdef", "n2", "page", "/abs.ogg")
								+ row("0123456789abcdef", "n2", "page", "c:/abs.ogg")
								+ row("0123456789abcdef", "n2", "tune", "clips/x.ogg") + "short\trow\n";
		expect(ix.parse(tsv, &why), "index parses", why);
		expect(ix.size() == 5, "five rows kept", std::to_string(ix.size()));
		expect(ix.skipped() == 7, "seven rows skipped", std::to_string(ix.skipped()));
		const Voice_pack::Entry* e = ix.find(H, 1, 3, false);
		expect(e && e->speaker == "n1", "lookup: n first");
		e = ix.find(H, 2, 3, false);
		expect(e && e->speaker == "f3", "lookup: f when n has none");
		e = ix.find(H, 2, 4, false);
		expect(e && e->speaker == "-", "lookup: any last");
		e = ix.find(H, 0, 0, false);
		expect(e && e->speaker == "-", "lookup: no speaker numbers use any only");
		expect(ix.find("00000000000000aa", 1, 3, false) == nullptr, "lookup: no hit");
		// A bark takes its bark row before the page row; a page takes either.
		e = ix.find("fedcba9876543210", 0, 0, true);
		expect(e && e->bark && e->file == "clips/fe/fedcba9876543210.any.ogg", "bark row first");
		e = ix.find("fedcba9876543210", 0, 0, false);
		expect(e && !e->bark, "page row for a page");
		// A row the caller rejects (file missing): the search goes on to the next speaker.
		e = ix.find(H, 1, 3, false, [](const Voice_pack::Entry& x) {
			return x.speaker != "n1";
		});
		expect(e && e->speaker == "f3", "rejected row: next speaker");
		e = ix.find(H, 1, 3, false, [](const Voice_pack::Entry&) {
			return false;
		});
		expect(e == nullptr, "every row rejected: no clip");
		expect_eq(Voice_pack::clip_name(H, "n1"), "clips/01/0123456789abcdef.n1.ogg", "clip name");
		expect_eq(Voice_pack::clip_name(H, "-"), "clips/01/0123456789abcdef.any.ogg", "clip name for any speaker");
		expect_eq(Voice_pack::clip_name("10150a8c657a6342", "n1"), "clips/10/10150a8c657a6342.n1.ogg", "contract example");
	}

	void test_header() {
		const std::string rows  = row("0123456789abcdef", "-", "page", "clips/01/a.ogg");
		const char* const bad[] = {
				"# sir-voice-pack 2 game=si hash=fnv1a64 norm=1 audio=ogg-mono-22050\n",
				"# sir-voice-pack 1 game=si hash=fnv1a32 norm=1 audio=ogg-mono-22050\n",
				"# sir-voice-pack 1 game=si hash=fnv1a64 norm=2 audio=ogg-mono-22050\n",
				"# sir-voice-pack 1 game=si hash=fnv1a64 norm=1 audio=flac-stereo-44100\n",
				"# sir-voice-pack 1 game=si hash=fnv1a64 norm=1\n",
				"# other-thing 1 hash=fnv1a64 norm=1 audio=ogg-mono-22050\n",
				"hash\tspeaker\n",
				"",
		};
		for (const char* h : bad) {
			Voice_pack::Index ix;
			std::string       why;
			expect(!ix.parse(std::string(h) + rows, &why) && !why.empty() && ix.size() == 0, "a wrong header ignores the pack", h);
		}
		Voice_pack::Index ix;
		expect(ix.parse("# sir-voice-pack 1 game=bg lang=fr hash=fnv1a64 norm=1 audio=ogg-mono-22050 extra=1 future\n" + rows),
			   "unknown key=value pairs in the header are ignored");
		expect(ix.size() == 1, "row kept after an unknown header pair");
		expect(ix.parse(
					   std::string("# sir-voice-pack 1 hash=fnv1a64 norm=1 audio=ogg-mono-22050\r\n")
					   + rows.substr(0, rows.size() - 1) + "\r\n"),
			   "CRLF is tolerated");
		expect(ix.size() == 1, "CRLF row kept");
	}

	// The folder search and a pack on disk, made here.
	namespace fs = std::filesystem;

	Voice_pack::Files disk() {
		Voice_pack::Files f;
		f.exists = [](const std::string& p) {
			return fs::is_regular_file(fs::path(p));
		};
		f.read = [](const std::string& p, std::string& out) {
			std::ifstream in(p, std::ios::binary);
			if (!in) {
				return false;
			}
			out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			return true;
		};
		return f;
	}

	void test_folders() {
		const fs::path root = fs::temp_directory_path() / ("voice_pack_test-" + std::to_string(::getpid()));
		fs::remove_all(root);    // Left over from a crashed run of this same process id only.
		const fs::path a = root / "a", b = root / "b", c = root / "c";
		fs::create_directories(a);
		fs::create_directories(b / "clips" / "01");
		fs::create_directories(c);
		std::ofstream(b / "index.tsv") << header << row("0123456789abcdef", "n1", "page", "clips/01/0123456789abcdef.n1.ogg")
									   << row("0123456789abcdef", "-", "page", "clips/01/0123456789abcdef.any.ogg");
		std::ofstream(c / "index.tsv") << "# sir-voice-pack 2\n";
		std::ofstream(b / "clips" / "01" / "0123456789abcdef.any.ogg") << "not really ogg";    // n1's clip is missing.
		const Voice_pack::Files f = disk();
		expect_eq(
				Voice_pack::choose_folder({a.string(), b.string(), c.string()}, f), b.string(), "first folder with an index wins");
		expect_eq(Voice_pack::choose_folder({"", a.string()}, f), "", "no folder has an index");
		expect_eq(
				Voice_pack::choose_folder({c.string(), b.string()}, f), c.string(),
				"packs are never merged: a bad first pack wins and is ignored");
		std::string tsv;
		expect(f.read((b / "index.tsv").string(), tsv), "index read");
		Voice_pack::Index ix;
		expect(ix.parse(tsv), "pack on disk parses");
		// Missing file: the n1 row is rejected, the any row is found.
		const Voice_pack::Entry* e = ix.find("0123456789abcdef", 1, 0, false, [&](const Voice_pack::Entry& x) {
			return f.exists(b.string() + "/" + x.file);
		});
		expect(e && e->speaker == "-", "missing file falls through to the next row");
		fs::remove(b / "clips" / "01" / "0123456789abcdef.any.ogg");
		e = ix.find("0123456789abcdef", 1, 0, false, [&](const Voice_pack::Entry& x) {
			return f.exists(b.string() + "/" + x.file);
		});
		expect(e == nullptr, "no file for any row: no clip, live TTS speaks");
		fs::remove_all(root);
		expect(!fs::exists(root), "test folder removed");
	}
}    // namespace

int main() {
	try {
		test_vectors();
		test_normalise_steps();
		test_distance();
		test_index();
		test_header();
		test_folders();
	} catch (...) {
		std::printf("voice_pack_test: exception\n");
		return 2;
	}
	std::printf("voice_pack_test: %d checks, %d failed\n", checks, failed);
	return failed ? 1 : 0;
}
