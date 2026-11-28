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

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <thread>

/*
 *  Test backend: "renders" a short tone (40 ms per character, at most 3 s)
 *  on its own thread, so the mixer path and the stale-buffer rules run
 *  without a real voice.
 */
namespace {
	class Fake_backend : public Speech_backend {
	public:
		Fake_backend()
				: worker([this] {
					  run();
				  }) {}

		~Fake_backend() override {
			{
				const std::lock_guard<std::mutex> lock(m);
				quit = true;
			}
			cv.notify_all();
			worker.join();
		}

		const char* name() const override {
			return "fake";
		}

		bool available() const override {
			return true;
		}

		bool renders_to_buffer() const override {
			return true;
		}

		std::vector<Speech_voice> voices() const override {
			return {
					{ "fake.low",  "Fake low", "en"},
                    {"fake.high", "Fake high", "en"}
            };
		}

		void speak(const std::string& utf8, const Speech_request& req) override {
			{
				const std::lock_guard<std::mutex> lock(m);
				text    = utf8;
				request = req;
				pending = true;
				working = true;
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
				Speech_pcm   pcm;
				const size_t frames = std::min<size_t>(line.size() * 40 * 22050 / 1000, 3 * 22050);
				pcm.samples.resize(frames);
				const double hz = req.voice_id == "fake.high" ? 660.0 : 440.0;
				for (size_t k = 0; k < frames; k++) {
					pcm.samples[k] = int16_t(6000.0 * std::sin(2.0 * 3.14159265358979 * hz * double(k) / 22050.0));
				}
				lock.lock();
				const bool wanted = mark == cancel && !pending;
				lock.unlock();
				if (wanted) {
					deliver(req.generation, pcm, true);
				}
				lock.lock();
				if (!pending) {
					working = false;
				}
			}
		}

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

std::unique_ptr<Speech_backend> Make_fake_speech_backend() {
	return std::make_unique<Fake_backend>();
}
