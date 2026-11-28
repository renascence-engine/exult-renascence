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

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <thread>

#ifdef _WIN32
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <windows.h>
#else
#	include <unistd.h>
#endif

/*
 *  A voice from a command the user names in config/audio/tts/command, for
 *  offline neural voices such as Piper (zirize's route, kept). The line is
 *  written to a temporary file that is the command's stdin; its stdout is
 *  read as a WAV, or as raw 16-bit mono PCM at config/audio/tts/command_rate
 *  when it is not a WAV. The audio goes through Exult's mixer.
 *
 *  The text never becomes part of the command line, so it cannot inject
 *  shell syntax; the command itself is the user's own setting. A stop or a
 *  newer line drops the result of a command that is still running (it is
 *  not killed; one line is short).
 */
namespace {
	// A temporary file holding the text; removed when it goes.
	class Text_file {
	public:
		explicit Text_file(const std::string& text) {
#ifdef _WIN32
			char dir[MAX_PATH + 1];
			char name[MAX_PATH + 1];
			if (GetTempPathA(sizeof dir, dir) == 0 || GetTempFileNameA(dir, "tts", 0, name) == 0) {
				return;
			}
			path    = name;
			FILE* f = std::fopen(name, "wb");
#else
			const char* tmp = std::getenv("TMPDIR");
			std::string tpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/exult-tts-XXXXXX";
			const int   fd  = mkstemp(tpl.data());
			if (fd < 0) {
				return;
			}
			path    = tpl;
			FILE* f = fdopen(fd, "wb");
#endif
			if (!f) {
				return;
			}
			ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
			ok = std::fclose(f) == 0 && ok;
		}

		~Text_file() {
			if (!path.empty()) {
				std::remove(path.c_str());
			}
		}

		Text_file(const Text_file&)            = delete;
		Text_file& operator=(const Text_file&) = delete;

		// The file as a shell redirection, or empty if it cannot be quoted.
		std::string redirect() const {
			if (!ok) {
				return std::string();
			}
#ifdef _WIN32
			if (path.find('"') != std::string::npos) {
				return std::string();
			}
			return " < \"" + path + "\"";
#else
			if (path.find('\'') != std::string::npos) {
				return std::string();
			}
			return " < '" + path + "'";
#endif
		}

	private:
		std::string path;
		bool        ok = false;
	};

	bool run_command(const std::string& command, const std::string& text, std::vector<uint8_t>& out) {
		const Text_file   input(text);
		const std::string redirect = input.redirect();
		if (redirect.empty()) {
			return false;
		}
		const std::string line = command + redirect;
#ifdef _WIN32
		FILE* p = _popen(line.c_str(), "rb");
#else
		FILE* p = popen(line.c_str(), "r");
#endif
		if (!p) {
			return false;
		}
		char   buf[16384];
		size_t got;
		while ((got = std::fread(buf, 1, sizeof buf, p)) > 0) {
			out.insert(out.end(), buf, buf + got);
			if (out.size() > (size_t(64) << 20)) {    // 64 MB is not one line.
				break;
			}
		}
#ifdef _WIN32
		const int status = _pclose(p);
#else
		const int status = pclose(p);
#endif
		return status == 0 && !out.empty();
	}

	class Command_backend : public Speech_backend {
	public:
		Command_backend(std::string cmd, int rate)
				: command(std::move(cmd)), raw_rate(rate), worker([this] {
					  run();
				  }) {}

		~Command_backend() override {
			{
				const std::lock_guard<std::mutex> lock(m);
				quit = true;
			}
			cv.notify_all();
			worker.join();
		}

		Command_backend(const Command_backend&)            = delete;
		Command_backend& operator=(const Command_backend&) = delete;

		const char* name() const override {
			return "command";
		}

		bool available() const override {
			return true;
		}

		bool renders_to_buffer() const override {
			return true;
		}

		std::vector<Speech_voice> voices() const override {
			return {
					{"command", "Command (config/audio/tts/command)", "", 0, false}
            };
		}

		void speak(const std::string& utf8, const Speech_request& req) override {
			{
				const std::lock_guard<std::mutex> lock(m);
				text    = utf8;
				request = req;
				pending = true;
				working = true;
				cancel++;
			}
			cv.notify_all();
		}

		void stop() override {
			const std::lock_guard<std::mutex> lock(m);
			pending = false;
			cancel++;
		}

		bool busy() const override {
			const std::lock_guard<std::mutex> lock(m);
			return working;
		}

	private:
		void run() {
			std::unique_lock<std::mutex> lock(m);
			while (!quit) {
				cv.wait(lock, [this] {
					return quit || pending;
				});
				if (quit) {
					break;
				}
				const std::string    line = text;
				const Speech_request req  = request;
				const unsigned       mark = cancel;
				pending                   = false;
				lock.unlock();
				std::vector<uint8_t> raw;
				Speech_pcm           pcm;
				bool                 good = run_command(command, line, raw);
				if (good && !Speech_from_wav(raw, pcm)) {
					pcm.rate     = raw_rate;
					pcm.channels = 1;
					pcm.samples.resize(raw.size() / 2);
					for (size_t k = 0; k < pcm.samples.size(); k++) {
						pcm.samples[k] = int16_t(uint16_t(raw[2 * k] | (raw[2 * k + 1] << 8)));
					}
				}
				lock.lock();
				const bool wanted = mark == cancel && !pending;
				lock.unlock();
				if (wanted) {
					deliver(req.generation, pcm, good && !pcm.samples.empty());
				}
				lock.lock();
				if (!pending) {
					working = false;
				}
			}
		}

		const std::string       command;
		const int               raw_rate;
		mutable std::mutex      m;
		std::condition_variable cv;
		std::string             text;
		Speech_request          request;
		bool                    pending = false;
		bool                    working = false;
		bool                    quit    = false;
		unsigned                cancel  = 0;
		std::thread             worker;
	};
}    // namespace

std::unique_ptr<Speech_backend> Make_command_speech_backend(const std::string& command, int raw_rate) {
	if (command.empty()) {
		return nullptr;
	}
	return std::make_unique<Command_backend>(command, raw_rate > 0 ? raw_rate : 22050);
}
