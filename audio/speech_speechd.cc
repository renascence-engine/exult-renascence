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

#ifndef _WIN32

#	include <dlfcn.h>

#	include <algorithm>
#	include <chrono>
#	include <cmath>

/*
 *  Linux and other POSIX systems: speech-dispatcher through libspeechd,
 *  opened with dlopen at run time, so there is no link dependency and a
 *  machine without it simply reports the backend unavailable. The server
 *  plays the audio itself (the client library cannot hand PCM back), so
 *  this backend does not render to a buffer: stop is spd_cancel, pause is
 *  spd_pause, and Exult's speech volume is sent with spd_set_volume.
 *
 *  Compiled everywhere POSIX so CI sees it; only proven on a machine that
 *  has speech-dispatcher (see docs/tts.md).
 */
namespace {
	struct SPDConnection;

	struct SPDVoice {
		char* name;
		char* language;
		char* variant;
	};

	// Values from libspeechd.h.
	constexpr int kModeSingle   = 0;
	constexpr int kPriorityText = 3;

	class Speechd_backend : public Speech_backend {
	public:
		Speechd_backend() {
			const char* names[] = {"libspeechd.so.2", "libspeechd.so", "libspeechd.2.dylib"};
			for (const char* n : names) {
				lib = dlopen(n, RTLD_NOW | RTLD_LOCAL);
				if (lib) {
					break;
				}
			}
			if (!lib) {
				return;
			}
			open_fn   = sym<SPDConnection* (*)(const char*, const char*, const char*, int)>("spd_open");
			close_fn  = sym<void (*)(SPDConnection*)>("spd_close");
			say_fn    = sym<int (*)(SPDConnection*, int, const char*)>("spd_say");
			cancel_fn = sym<int (*)(SPDConnection*)>("spd_cancel");
			pause_fn  = sym<int (*)(SPDConnection*)>("spd_pause");
			resume_fn = sym<int (*)(SPDConnection*)>("spd_resume");
			volume_fn = sym<int (*)(SPDConnection*, int)>("spd_set_volume");
			rate_fn   = sym<int (*)(SPDConnection*, int)>("spd_set_voice_rate");
			pitch_fn  = sym<int (*)(SPDConnection*, int)>("spd_set_voice_pitch");
			voice_fn  = sym<int (*)(SPDConnection*, const char*)>("spd_set_synthesis_voice");
			list_fn   = sym<SPDVoice** (*)(SPDConnection*)>("spd_list_synthesis_voices");
			free_fn   = sym<void (*)(SPDVoice**)>("free_spd_voices");
			if (open_fn && close_fn && say_fn && cancel_fn) {
				conn = open_fn("exult", "exult", "exult", kModeSingle);
			}
		}

		~Speechd_backend() override {
			if (conn && close_fn) {
				close_fn(conn);
			}
			if (lib) {
				dlclose(lib);
			}
		}

		const char* name() const override {
			return "speech-dispatcher";
		}

		bool available() const override {
			return conn != nullptr;
		}

		bool renders_to_buffer() const override {
			return false;
		}

		std::vector<Speech_voice> voices() const override {
			std::vector<Speech_voice> out;
			if (conn && list_fn) {
				if (SPDVoice** list = list_fn(conn)) {
					for (size_t i = 0; list[i]; i++) {
						Speech_voice v;
						v.id       = list[i]->name ? list[i]->name : "";
						v.name     = v.id;
						v.language = list[i]->language ? list[i]->language : "";
						out.push_back(std::move(v));
					}
					if (free_fn) {
						free_fn(list);
					}
				}
			}
			return out;
		}

		void speak(const std::string& utf8, const Speech_request& req) override {
			if (!conn) {
				return;
			}
			cancel_fn(conn);
			if (voice_fn && !req.voice_id.empty()) {
				voice_fn(conn, req.voice_id.c_str());
			}
			if (rate_fn) {
				rate_fn(conn, std::clamp(int(std::lround((req.rate - 1.0f) * 100.0f)), -100, 100));
			}
			if (pitch_fn) {
				pitch_fn(conn, std::clamp(int(std::lround((req.pitch - 1.0f) * 100.0f)), -100, 100));
			}
			if (volume_fn) {    // 0..1 to -100..100.
				volume_fn(conn, std::clamp(int(std::lround(req.volume * 200.0f)) - 100, -100, 100));
			}
			if (say_fn(conn, kPriorityText, utf8.c_str()) > 0) {
				// No end-of-speech callback in single mode: estimate it.
				end = std::chrono::steady_clock::now() + std::chrono::milliseconds(70 * utf8.size() + 300);
			}
		}

		void stop() override {
			if (conn) {
				cancel_fn(conn);
			}
			end = std::chrono::steady_clock::time_point();
		}

		bool busy() const override {
			return std::chrono::steady_clock::now() < end;
		}

		void set_paused(bool paused) override {
			if (conn && pause_fn && resume_fn) {
				(paused ? pause_fn : resume_fn)(conn);
			}
		}

	private:
		template <class Fn>
		Fn sym(const char* n) const {
			return reinterpret_cast<Fn>(dlsym(lib, n));
		}

		void*                                 lib  = nullptr;
		SPDConnection*                        conn = nullptr;
		std::chrono::steady_clock::time_point end;
		SPDConnection* (*open_fn)(const char*, const char*, const char*, int) = nullptr;
		void (*close_fn)(SPDConnection*)                                      = nullptr;
		int (*say_fn)(SPDConnection*, int, const char*)                       = nullptr;
		int (*cancel_fn)(SPDConnection*)                                      = nullptr;
		int (*pause_fn)(SPDConnection*)                                       = nullptr;
		int (*resume_fn)(SPDConnection*)                                      = nullptr;
		int (*volume_fn)(SPDConnection*, int)                                 = nullptr;
		int (*rate_fn)(SPDConnection*, int)                                   = nullptr;
		int (*pitch_fn)(SPDConnection*, int)                                  = nullptr;
		int (*voice_fn)(SPDConnection*, const char*)                          = nullptr;
		SPDVoice** (*list_fn)(SPDConnection*)                                 = nullptr;
		void (*free_fn)(SPDVoice**)                                           = nullptr;
	};
}    // namespace

std::unique_ptr<Speech_backend> Make_speechd_speech_backend() {
	auto b = std::make_unique<Speechd_backend>();
	return b->available() ? std::unique_ptr<Speech_backend>(std::move(b)) : nullptr;
}

#else

std::unique_ptr<Speech_backend> Make_speechd_speech_backend() {
	return nullptr;
}

#endif
