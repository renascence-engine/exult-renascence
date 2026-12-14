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
#ifndef TTS_H
#define TTS_H
#include "Speech.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

/*
 *  Read-aloud for the game. The one call the engine makes is say(); with
 *  config/audio/tts/enabled at its default (off) every call is a single
 *  boolean test, no backend is created and no thread or library is loaded.
 *
 *  The text is game text. It is cleaned (Speech_text), queued (Speech_queue)
 *  and given to the backend. A backend that renders hands PCM back, which is
 *  played through Exult's mixer at the speech volume, so it follows the
 *  volume, the pause and the mixer's own stop. Otherwise (no audio device
 *  for the mixer, or speech-dispatcher) the platform plays it.
 *
 *  Everything but the backend's Done callback runs on the main thread.
 */
class Tts {
public:
	static Tts& get();
	Tts(const Tts&)            = delete;
	Tts& operator=(const Tts&) = delete;

	bool enabled() const {
		return on;
	}

	// Read the config: creates the backend when read-aloud is on, drops it
	// when it is off. Called when a conversation starts.
	void configure();
	// Speak a line. A new line replaces the one being said. The speaker picks the
	// voice (per character), a speaker without a voice (the Avatar, creatures) is
	// not read.
	void say(const std::string& game_text, Speech_kind kind, const Speech_speaker& speaker);
	void say(const std::string& game_text, Speech_kind kind, const std::string& speaker_label = std::string());
	// Stop at once (a page was advanced, the window closed, Escape).
	void stop(const char* reason);
	// The conversation is over: stop and forget the speaker.
	void end_session();
	// Say the last line again.
	void repeat();
	// Main thread, now and then while a line is rendering.
	void pump();
	void set_paused(bool paused);
	bool busy() const;
	// True when a line is wanted by read-aloud or by the voice clip player (docs/voice_pack.md). The
	// conversation hooks test this, so a pack plays while read-aloud is off.
	bool lines_wanted() const;

	bool speak_choices() const {
		return choices_on_show;
	}

	// For the Options row.
	const char*               backend_name() const;
	bool                      backend_available() const;
	std::vector<Speech_voice> voices();
	// The language of the game text (en, fr, de, es).
	static std::string game_language();
	// Tests: use this backend instead of the configured one.
	void set_backend_for_test(std::unique_ptr<Speech_backend> b);

private:
	Tts() = default;
	~Tts();
	void                            log(const std::string& line) const;
	void                            on_audio(uint64_t generation, const Speech_pcm& pcm, bool ok);
	void                            start_playback();
	void                            stop_playing(const char* reason, uint64_t generation);
	std::unique_ptr<Speech_backend> make_backend(const std::string& which) const;
	void                            load_pronounce();
	void                            load_cast();
	std::string                     read_patch_file(const char* name);
	bool                            on              = false;
	bool                            choices_on_show = true;
	std::atomic<bool>               log_on{false};
	std::string                     voice_id;       // As set; empty or auto: the best installed.
	std::string                     voice_used;     // What is passed to the backend.
	std::string                     backend_key;    // Backend choice and command it was made for.
	std::string                     command;
	int                             command_rate = 22050;
	std::string                     language     = "en";
	Speech_text::Pronounce          pronounce;
	Speech_cast                     cast;
	Speech_cast_settings            cast_settings;
	std::vector<Speech_voice>       voice_list;    // What the backend offers, read when read-aloud is configured.
	bool                            use_ssml = true;
	std::string                     last_speaker_key;       // Who spoke the last line of this conversation.
	int                             pending_lead_ms = 0;    // Silence in front of the line being rendered.
	float                           rate            = 1.0f;
	int                             volume          = 100;    // Per cent, on top of the speech volume.
	std::string                     dump_dir;
	unsigned                        dump_count = 0;
	std::unique_ptr<Speech_backend> backend;
	Speech_queue                    queue;
	mutable std::mutex              play_mutex;    // play_id, play_gen and the mixer start/stop.
	// What the backend's thread rendered, waiting for the main thread to play it
	// (the mixer's sample reference counts are not safe to touch from two threads).
	Speech_pcm        ready_pcm;
	uint64_t          ready_gen = 0;
	std::atomic<bool> ready{false};
	int               play_id  = -1;
	uint64_t          play_gen = 0;
};
#endif
