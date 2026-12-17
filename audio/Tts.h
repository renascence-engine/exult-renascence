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
#include "Bark_filter.h"
#include "Speech.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
class Game_object;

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
	// Speak a line. A new line replaces the one being said, except that the line after an Avatar's
	// answer waits until the answer has been said. The speaker picks the voice (per character); a creature
	// is not read unless config/audio/tts/creatures or the cast file says so.
	void say(const std::string& game_text, Speech_kind kind, const Speech_speaker& speaker);
	void say(const std::string& game_text, Speech_kind kind, const std::string& speaker_label = std::string());
	// A line floated over a person's head (Usecode_internal::item_say, Game_object::say). Spoken when
	// config/audio/tts/barks allows, the speaker is a person near and on screen, and no conversation line is
	// being said; otherwise waits (at most about 3 s) or is dropped. Never replaces a line being spoken.
	void bark(const std::string& game_text, Game_object* speaker);
	// Main thread: called by the bark timer, about every 200 ms while a bark waits or is being said.
	void bark_tick(uint32_t now_ms);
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

	// For the Options row.
	const char*               backend_name() const;
	bool                      backend_available() const;
	std::vector<Speech_voice> voices();
	// The language of the game text (en, fr, de, es).
	static std::string game_language();
	// Tests: use this backend instead of the configured one.
	void set_backend_for_test(std::unique_ptr<Speech_backend> b);

private:
	Tts();
	~Tts();
	void                            log(const std::string& line) const;
	void                            flush_log() const;
	void                            on_audio(uint64_t generation, const Speech_pcm& pcm, bool ok);
	void                            start_playback();
	void                            stop_playing(const char* reason, uint64_t generation);
	std::unique_ptr<Speech_backend> make_backend(const std::string& which) const;
	void                            load_pronounce();
	void                            load_silent_shapes();
	bool                            on = false;
	bool                 configured    = false;    // configure() has run (it runs at the first bark if no conversation did).
	bool                 barks_on      = false;    // config/audio/tts/barks resolved: on while TTS is on.
	bool                 speaking_any() const;
	bool                 conversation_speaking() const;
	void                 schedule_bark_tick();
	Bark_filter::Pending pending_barks;
	class Bark_timer;
	std::unique_ptr<Bark_timer>     bark_timer;
	bool                            avatar_line_live() const;
	bool                            avatar_playing() const;
	bool                            avatar_is_female() const;
	void                            speak_now(const std::string& game_text, Speech_kind kind, const Speech_speaker& speaker);
	std::string                     avatar_voice_id;      // As set; empty or auto: another voice of the Avatar's gender.
	bool                            have_held = false;    // A line waits for the Avatar's answer to finish.
	std::string                     held_text;
	Speech_kind                     held_kind = Speech_kind::conversation;
	Speech_speaker                  held_speaker;
	Speech_kind                     last_kind = Speech_kind::conversation;
	void                            load_cast();
	std::string                     read_patch_file(const char* name);
	std::atomic<bool>               log_on{false};
	std::thread::id                 main_thread;    // The thread that may write the log (configure()'s).
	mutable std::mutex              log_mutex;
	mutable std::string             log_pending;    // Lines from the backend's thread.
	std::string                     voice_id;       // As set; empty or auto: the best installed.
	std::string                     voice_used;     // What is passed to the backend.
	std::string                     backend_key;    // Backend choice and command it was made for.
	std::string                     command;
	int                             command_rate = 22050;
	std::string                     language     = "en";
	Speech_text::Pronounce          pronounce;
	Bark_filter::Silent_shapes      silent_shapes;    // Shapes that never speak a bark (animals).
	float                           rate   = 1.0f;
	int                             volume = 100;    // Per cent, on top of the speech volume.
	std::string                     dump_dir;
	unsigned                        dump_count = 0;
	std::unique_ptr<Speech_backend> backend;
	Speech_queue                    queue;
	Speech_renderer                 renderer;    // Renders a line sentence by sentence.
	Speech_pacing                   pacing;
	bool                            warmed    = false;
	Speech_kind                     play_kind = Speech_kind::conversation;
	mutable std::mutex              play_mutex;    // play_id, play_gen and the mixer start/stop.
	// What the backend's thread rendered, waiting for the main thread to play it
	// (the mixer's sample reference counts are not safe to touch from two threads).
	Speech_pcm        ready_pcm;
	uint64_t          ready_gen = 0;
	std::atomic<bool> ready{false};
	int               play_id  = -1;
	uint64_t          play_gen = 0;

	// Voice per character (TTS 1.1).
	Speech_cast               cast;
	Speech_cast_settings      cast_settings;
	std::vector<Speech_voice> voice_list;    // What the backend offers, read when read-aloud is configured.
	bool                      use_ssml = true;
	std::string               last_speaker_key;       // Who spoke the last line of this conversation.
	int                       pending_lead_ms = 0;    // Silence in front of the line being rendered.
};
#endif
