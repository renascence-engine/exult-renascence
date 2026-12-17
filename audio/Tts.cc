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
#include "Tts.h"

#include "Audio.h"
#include "AudioMixer.h"
#include "Configuration.h"
#include "Voice_player.h"
#include "actors.h"
#include "databuf.h"
#include "exult_flx.h"
#include "fnames.h"
#include "font_map.h"
#include "game.h"
#include "gamewin.h"
#include "objs.h"
#include "shapeid.h"
#include "shapeinf/npcdollinf.h"
#include "tqueue.h"
#include "utils.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

Tts& Tts::get() {
	static Tts instance;
	return instance;
}

// Runs about every 200 ms while a bark waits or is being said; nothing is queued otherwise.
class Tts::Bark_timer : public Time_sensitive {
public:
	void handle_event(unsigned long curtime, uintptr /*udata*/) override {
		Tts::get().bark_tick(static_cast<uint32_t>(curtime));
	}
};

Tts::Tts() = default;

// Who a person is, for the voice of a bark (a conversation brings the same from its faces). The sex is as the
// paperdoll code decides it: the sex flag, or the NPC's paperdoll entry. The data never says male.
static Speech_speaker speaker_of_npc(int npc_num) {
	Speech_speaker who;
	Game_window*   gwin = Game_window::get_instance();
	Actor*         npc  = gwin && npc_num > 0 ? gwin->get_npc(npc_num) : nullptr;
	if (!npc) {
		return who;
	}
	const bool           flag = npc->get_type_flag(Actor::tf_sex);
	const Paperdoll_npc* doll = ShapeID::get_info(npc->get_sexed_coloured_shape()).get_npc_paperdoll_safe(flag);
	who.name                  = npc->get_name();
	who.npc                   = npc_num;
	who.face                  = npc->get_face_shapenum() > 0 ? npc->get_face_shapenum() : 0;
	who.sex                   = flag || (doll && doll->is_npc_female()) ? 1 : -1;
	who.desc                  = npc->Game_object::get_name();
	who.creature              = npc->get_info().get_shape_class() == Shape_info::monster;
	who.avatar                = npc == gwin->get_main_actor();
	return who;
}

Tts::~Tts() {
	if (backend) {    // The backend's thread may still call on_audio.
		backend->set_done(nullptr);
		backend->stop();
	}
}

// A line of the diagnostic log (EXULT_TTS_LOG=1), ending in t=<ms since the first line>, so the gaps between
// the lines of one speech can be measured.
// Only the main thread writes to std::cout (it may be teed into the Game Doctor log); a line from the
// backend's thread waits in log_pending, keeping its time, until the main thread's next line or pump().
void Tts::log(const std::string& line) const {
	if (log_on.load()) {
		static const auto begin = std::chrono::steady_clock::now();
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
		const std::string                 text = "TTS " + line + " t=" + std::to_string(ms) + '\n';
		const std::lock_guard<std::mutex> lock(log_mutex);
		if (std::this_thread::get_id() != main_thread) {
			log_pending += text;
			return;
		}
		std::cout << log_pending << text << std::flush;
		log_pending.clear();
	}
}

void Tts::flush_log() const {
	if (log_on.load()) {
		const std::lock_guard<std::mutex> lock(log_mutex);
		if (!log_pending.empty()) {
			std::cout << log_pending << std::flush;
			log_pending.clear();
		}
	}
}

std::unique_ptr<Speech_backend> Tts::make_backend(const std::string& which) const {
	if (which == "fake") {
		return Make_fake_speech_backend();
	}
	if (which == "command" || (which == "auto" && !command.empty())) {
		return Make_command_speech_backend(command, command_rate);
	}
	if (which == "speechd") {
		return Make_speechd_speech_backend();
	}
	// auto, system: the platform voice, then speech-dispatcher.
	if (auto b = Make_system_speech_backend()) {
		return b;
	}
	if (which == "system") {
		return nullptr;
	}
	return Make_speechd_speech_backend();
}

void Tts::configure() {
	configured = true;
	Voice_player::get().configure();    // Voice clips (docs/voice_pack.md): off unless config/audio/voice/enabled says so.
	std::string enabled;
	config->value("config/audio/tts/enabled", enabled, "off");
	const bool want = enabled == "on" || enabled == "yes";
	if (!want) {
		if (on) {
			stop("disabled");
		}
		on       = false;
		barks_on = false;
		pending_barks.clear();
		backend.reset();
		warmed = false;
		return;
	}
	// Barks: auto is on in Enhanced and Modern, off in Classic (config/audio/tts/barks).
	std::string barks;
	config->value("config/audio/tts/barks", barks, "auto");
	if (barks == "on" || barks == "yes") {
		barks_on = true;
	} else if (barks == "off" || barks == "no") {
		barks_on = false;
	} else {
		std::string style;
		config->value("config/gameplay/menu_style", style, "classic");
		barks_on = !style.empty() && style != "classic";
	}
	std::string which;
	std::string avatar_v;
	std::string names;
	int         rate_pct = 100;
	config->value("config/audio/tts/backend", which, "auto");
	config->value("config/audio/tts/voice", voice_id, "");
	config->value("config/audio/tts/rate", rate_pct, 100);
	config->value("config/audio/tts/volume", volume, 100);
	config->value("config/audio/tts/avatar_voice", avatar_v, "");
	config->value("config/audio/tts/speaker_names", names, "no");
	std::string pace_mode;
	config->value("config/audio/tts/pacing", pace_mode, "smooth");
	config->value("config/audio/tts/pause_sentence", pacing.sentence_pause_ms, 280);
	config->value("config/audio/tts/pause_clause", pacing.clause_pause_ms, 110);
	pacing.smooth            = pace_mode != "off";
	pacing.sentence_pause_ms = std::clamp(pacing.sentence_pause_ms, 0, 2000);
	pacing.clause_pause_ms   = std::clamp(pacing.clause_pause_ms, 0, 1000);
	std::string per_char;
	std::string creatures;
	std::string ssml;
	config->value("config/audio/tts/voice_per_character", per_char, "yes");
	config->value("config/audio/tts/creatures", creatures, "no");
	config->value("config/audio/tts/ssml", ssml, "yes");
	config->value("config/audio/tts/command", command, "");
	config->value("config/audio/tts/command_rate", command_rate, 22050);
	command_rate                = std::clamp(command_rate, 8000, 96000);
	language                    = game_language();
	rate                        = float(std::clamp(rate_pct, 50, 200)) / 100.0f;
	volume                      = std::clamp(volume, 0, 100);
	avatar_voice_id             = avatar_v;
	cast_settings.per_character = per_char != "no";
	cast_settings.creatures     = creatures == "yes" || creatures == "on";
	use_ssml                    = ssml != "no" && ssml != "off";
	queue.set_speaker_names(names == "yes" || names == "on");
	const char* env = std::getenv("EXULT_TTS_LOG");
	main_thread     = std::this_thread::get_id();
	log_on.store(env && *env && *env != '0');
	const char* dir       = std::getenv("EXULT_TTS_DUMP");
	dump_dir              = dir ? dir : "";
	const std::string key = which + "|" + command + "|" + std::to_string(command_rate);
	if (backend && key != backend_key) {    // The choice of engine changed.
		backend->set_done(nullptr);
		backend->stop();
		backend.reset();
		warmed = false;
	}
	backend_key = key;
	if (!backend) {
		backend = make_backend(which);
		if (backend) {
			backend->set_done([this](uint64_t g, const Speech_pcm& p, bool ok) {
				on_audio(g, p, ok);
			});
		}
	}
	on = backend && backend->available();
	voice_used.clear();
	voice_list.clear();
	have_held = false;
	if (on) {
		voice_list = backend->voices();
	}
	cast_settings.fixed_voice = voice_id == "auto" ? std::string() : voice_id;
	if (on && (voice_id.empty() || voice_id == "auto")) {
		const std::vector<Speech_voice>& list = voice_list;
		const int                        pick = Speech_pick_voice(list, language);
		if (pick >= 0) {
			voice_used = list[size_t(pick)].id;
			log("voice auto -> \"" + list[size_t(pick)].name + "\" " + list[size_t(pick)].language + " "
				+ Speech_quality_name(list[size_t(pick)].quality) + " (" + std::to_string(list.size()) + " voices)");
		}
	} else {
		voice_used = voice_id;
	}
	if (on) {
		load_cast();
		load_pronounce();
		load_silent_shapes();
		if (!warmed && backend) {    // The first line of a voice is slow to start; make that happen now.
			backend->warm_up(voice_used);
			const std::string avatar_v
					= Speech_voice_for(Speech_kind::avatar, voice_list, language, voice_used, avatar_voice_id, avatar_is_female())
							  .voice_id;
			if (avatar_v != voice_used) {    // The Avatar's voice loads on first use too.
				backend->warm_up(avatar_v);
			}
			warmed = true;
		}
	}
	log(std::string("configure on=") + (on ? "yes" : "no") + " backend=" + (backend ? backend->name() : "none") + " voice=\""
		+ voice_id + "\" rate=" + std::to_string(rate_pct) + " volume=" + std::to_string(volume) + " per_character="
		+ (cast_settings.per_character ? "yes" : "no") + " creatures=" + (cast_settings.creatures ? "yes" : "no")
		+ " ssml=" + (use_ssml && backend && backend->supports_ssml() ? "yes" : "no"));
}

bool Tts::lines_wanted() const {
	return on || Voice_player::get().enabled();
}

void Tts::set_backend_for_test(std::unique_ptr<Speech_backend> b) {
	backend = std::move(b);
	if (backend) {
		backend->set_done([this](uint64_t g, const Speech_pcm& p, bool ok) {
			on_audio(g, p, ok);
		});
	}
	on         = backend != nullptr;
	configured = true;
	voice_list.clear();
	if (on) {
		voice_list = backend->voices();
	}
}

// The Avatar's answer is being rendered, or rendered and not yet started. (Once it plays, the next line
// is rendered at once and waits for it.)
bool Tts::avatar_line_live() const {
	return last_kind == Speech_kind::avatar && queue.active()
		   && (ready.load() || renderer.active() || (backend && backend->busy()));
}

// The Avatar's sex, for the choice of voice for the answer.
bool Tts::avatar_is_female() const {
	if (Game_window* gw = Game_window::get_instance()) {
		if (Main_actor* avatar = gw->get_main_actor()) {
			return avatar->get_type_flag(Actor::tf_sex);
		}
	}
	return false;
}

// The Avatar's answer is playing in the mixer.
bool Tts::avatar_playing() const {
	const std::lock_guard<std::mutex> lock(play_mutex);
	Pentagram::AudioMixer*            mixer = Pentagram::AudioMixer::get_instance();
	return play_id >= 0 && play_kind == Speech_kind::avatar && mixer && mixer->isPlaying(play_id);
}

// The pace the game reads at before the Options slider: a little slower than the voice's own.
constexpr static float k_base_pace = 0.9f;
// Silence in front of a line from a new speaker, in milliseconds.
constexpr static int k_new_speaker_ms = 350;

void Tts::say(const std::string& game_text, Speech_kind kind, const std::string& speaker_label) {
	Speech_speaker who;
	who.name = speaker_label;
	say(game_text, kind, who);
}

void Tts::say(const std::string& game_text, Speech_kind kind, const Speech_speaker& speaker) {
	// A page that has a clip in the voice pack is played from it, and the live voice stays quiet for it.
	Voice_player& clips = Voice_player::get();
	if (kind == Speech_kind::conversation && clips.enabled() && clips.play_page(game_text, speaker)) {
		if (on) {
			have_held = false;
			pending_barks.clear();
			queue.stop();
			renderer.cancel();
			stop_playing("clip", 0);
			if (backend) {
				backend->stop();
			}
		}
		return;
	}
	if (!on) {
		return;
	}
	if (kind != Speech_kind::bark) {    // A conversation line cuts a bark and drops the barks that wait.
		pending_barks.clear();
	}
	if (kind != Speech_kind::avatar && avatar_line_live()) {    // Let the Avatar finish, then the NPC answers.
		have_held    = true;
		held_text    = game_text;
		held_kind    = kind;
		held_speaker = speaker;
		log("hold kind=" + std::to_string(int(kind)) + " (the Avatar is speaking)");
		return;
	}
	have_held = false;
	speak_now(game_text, kind, speaker);
}

void Tts::speak_now(const std::string& game_text, Speech_kind kind, const Speech_speaker& speaker) {
	Speech_text::Options opt;
	if (Game_window* gwin = Game_window::get_instance()) {
		if (Main_actor* avatar = gwin->get_main_actor()) {
			opt.avatar_name = avatar->get_npc_name();
		}
	}
	opt.pronounce     = &pronounce;
	opt.mark_phonemes = backend && backend->supports_ssml() && use_ssml;
	opt.byte_to_utf8  = [](unsigned char c) {
        char out[FONT_MAP_MAX_UTF8_BYTES + 1];
        translate_font_hex_to_utf8(c, out);
        return std::string(out);
	};
	std::string text = Speech_text::clean(game_text, opt);
	// The cast file matches the name as shown; the spoken form (pronunciation) is only for saying it.
	Speech_speaker       who_in = speaker;
	Speech_text::Options shown  = opt;
	shown.pronounce             = nullptr;
	shown.mark_phonemes         = false;
	who_in.name                 = Speech_text::clean_name(speaker.name, shown);
	// A bark never says the name.
	const std::string who = kind == Speech_kind::bark ? std::string() : Speech_text::clean_name(speaker.name, opt);
	// The Avatar's chosen answer has its own voice (Speech_voice_for below); every other line is cast by its speaker:
	// the cast file, a pool of voices by sex, the narrator's voice for a line with no speaker. A speaker without a
	// voice (the Avatar's own words, creatures) is not read.
	Speech_voice_choice cast_pick;
	if (kind != Speech_kind::avatar) {
		cast_pick = Speech_choose_voice(voice_list, language, who_in, &cast, cast_settings);
		log("voice speaker=\"" + who_in.name + "\" npc=" + std::to_string(who_in.npc) + " face=" + std::to_string(who_in.face)
			+ " sex=" + std::to_string(who_in.sex) + " desc=\"" + who_in.desc + "\"" + (who_in.creature ? " creature" : "")
			+ (who_in.avatar ? " avatar" : "") + " -> "
			+ (cast_pick.silent ? std::string("silent") : "\"" + cast_pick.voice_name + "\" " + cast_pick.language)
			+ " pitch=" + std::to_string(cast_pick.pitch).substr(0, 5) + " rate=" + std::to_string(cast_pick.rate).substr(0, 5)
			+ " how=" + cast_pick.how);
		if (cast_pick.silent && kind != Speech_kind::bark) {
			stop("silent");
			return;
		}
		if (cast_pick.silent) {
			return;
		}
	}
	// Never say the speaker's name, even when the text itself begins "Name:".
	if (kind == Speech_kind::conversation && !who.empty() && text.compare(0, who.size() + 1, who + ":") == 0) {
		text.erase(0, who.size() + 1);
		text.erase(0, text.find_first_not_of(' '));
	}
	Speech_queue::Line line;
	if (!queue.submit(text, kind, who, line)) {
		if (kind == Speech_kind::bark) {    // Silent (runes only); leave what else is waiting alone.
			log("bark drop reason=nothing-to-say");
			return;
		}
		stop("nothing-to-say");
		return;
	}
	// The line before it is stale now; cut it off. The Avatar's answer, once it plays, is let finish: this
	// line is rendered while it plays and starts after it (start_playback).
	if (!(kind != Speech_kind::avatar && avatar_playing())) {
		stop_playing("new-line", line.generation);
	} else {
		const std::lock_guard<std::mutex> lock(play_mutex);
		ready.store(false);
		ready_pcm = Speech_pcm();
	}
	renderer.cancel();
	if (backend) {
		backend->stop();
	}
	Speech_request            req;
	const bool                female = kind == Speech_kind::avatar && avatar_is_female();
	const Speech_voice_choice pick   = kind == Speech_kind::avatar
											   ? Speech_voice_for(kind, voice_list, language, voice_used, avatar_voice_id, female)
											   : cast_pick;
	req.voice_id                     = pick.voice_id.empty() ? voice_used : pick.voice_id;
	req.pitch                        = pick.pitch;
	last_kind                        = kind;
	req.language                     = language;
	req.rate                         = kind == Speech_kind::avatar ? rate : std::clamp(rate * k_base_pace * pick.rate, 0.4f, 2.0f);
	req.generation                   = line.generation;
	Audio* audio                     = Audio::get_ptr();
	req.play_direct                  = !backend->renders_to_buffer() || !audio || !audio->is_audio_enabled();
	req.volume                       = float(audio ? audio->get_speech_volume() : 100) / 100.0f * float(volume) / 100.0f;
	// A line said whole (the platform plays it, or pacing is off, or the engine is slow to restart) is one SSML document
	// with pauses at commas, stops, ellipses, dashes and paragraphs. A line said by sentences (the default on macOS)
	// gets its pauses from Speech_pacing, and its SSML (phonemes, pitch, rate) is made per sentence by the renderer.
	const bool whole = req.play_direct || !(pacing.smooth && backend->cheap_restart());
	if (whole && use_ssml && backend->supports_ssml()) {
		Speech_text::Options so = opt;
		so.structured           = true;
		so.pronounce            = nullptr;
		so.mark_phonemes        = false;
		std::string structured  = Speech_text::clean(game_text, so);
		if (kind == Speech_kind::conversation && !who_in.name.empty()
			&& structured.compare(0, who_in.name.size() + 1, who_in.name + ":") == 0) {
			structured.erase(0, who_in.name.size() + 1);
			structured.erase(0, structured.find_first_not_of(' '));
		}
		// What the queue made is the name (when due) and the text.
		const std::string lead
				= line.text.size() > text.size() ? line.text.substr(0, line.text.size() - text.size()) : std::string();
		Speech_ssml_pacing sp;
		sp.scale = std::clamp(1.0f / std::max(rate, 0.5f), 0.7f, 1.6f);
		sp.pitch = req.pitch;
		sp.rate  = req.rate;
		req.ssml = Speech_ssml_build(lead + structured, &pronounce, sp, pick.language.empty() ? language : pick.language);
	}
	// A short silence before a new speaker, in the audio itself so every backend has it.
	const std::string key = who_in.npc > 0 ? "n" + std::to_string(who_in.npc) : "s" + who_in.name;
	{
		const std::lock_guard<std::mutex> lock(play_mutex);
		pending_lead_ms
				= kind == Speech_kind::conversation && !last_speaker_key.empty() && key != last_speaker_key ? k_new_speaker_ms : 0;
		last_speaker_key = kind == Speech_kind::conversation ? key : last_speaker_key;
	}
	log("say gen=" + std::to_string(line.generation) + " kind=" + std::to_string(int(kind))
		+ " direct=" + (req.play_direct ? "yes" : "no") + " voice=\"" + req.voice_id
		+ "\" pitch=" + std::to_string(req.pitch).substr(0, 4) + " ssml=" + (req.ssml.empty() ? "no" : "yes")
		+ " lead=" + std::to_string(pending_lead_ms) + " speaker=\"" + who + "\" text=\"" + Speech_text::plain(line.text) + "\"");
	if (!req.ssml.empty()) {
		log("ssml gen=" + std::to_string(line.generation) + " " + req.ssml);
	}
	if (req.play_direct) {    // The platform plays it: one piece, no pacing of ours.
		backend->speak(Speech_text::plain(line.text), req);
	} else {
		renderer.start(*backend, line.text, req, pacing, language);
	}
	backend->pump();
}

// Stop the sample of the line that is playing, if any.
void Tts::stop_playing(const char* reason, uint64_t generation) {
	const std::lock_guard<std::mutex> lock(play_mutex);
	ready.store(false);
	ready_pcm = Speech_pcm();
	if (play_id >= 0) {
		Pentagram::AudioMixer* mixer = Pentagram::AudioMixer::get_instance();
		const bool             still = mixer && mixer->isPlaying(play_id);
		if (mixer) {
			mixer->stopSample(play_id);
		}
		log("stop gen=" + std::to_string(play_gen) + " reason=" + reason + " cut=" + (still ? "yes" : "no (had finished)"));
		play_id = -1;
	}
	(void)generation;
}

void Tts::stop(const char* reason) {
	if (Voice_player::get().enabled()) {
		Voice_player::get().stop(reason);
	}
	if (!on) {
		return;
	}
	const bool was = queue.active();
	have_held      = false;
	pending_barks.clear();
	queue.stop();
	renderer.cancel();
	stop_playing(reason, 0);
	if (backend) {
		backend->stop();
	}
	if (was) {
		log(std::string("stop requested reason=") + reason);
	}
}

void Tts::end_session() {
	if (Voice_player::get().enabled()) {
		Voice_player::get().stop("closed");
	}
	if (!on) {
		return;
	}
	stop("closed");
	queue.reset();
	{
		const std::lock_guard<std::mutex> lock(play_mutex);
		last_speaker_key.clear();
	}
	log("end reason=closed");
}

void Tts::repeat() {
	Speech_queue::Line line;
	if (on && queue.last(line) && line.kind != Speech_kind::bark) {
		say(Speech_text::plain(line.text), line.kind, std::string());
	}
}

// Something is being rendered, is ready to start, or is playing.
bool Tts::speaking_any() const {
	return ready.load() || renderer.active() || busy();
}

// A conversation or Avatar line is being said, or one waits for the Avatar's answer to finish.
bool Tts::conversation_speaking() const {
	return have_held || (last_kind != Speech_kind::bark && speaking_any());
}

void Tts::schedule_bark_tick() {
	Game_window* gwin = Game_window::get_instance();
	if (!gwin) {
		return;
	}
	if (!bark_timer) {
		bark_timer = std::make_unique<Bark_timer>();
	}
	if (!bark_timer->in_queue()) {
		gwin->get_tqueue()->add(Game::get_ticks() + 200, bark_timer.get(), static_cast<uintptr>(0));
	}
}

void Tts::bark(const std::string& game_text, Game_object* speaker) {
	if (!configured) {    // No conversation has run yet: read the config now (one read, once).
		configure();
	}
	if (!on || !barks_on || !speaker) {
		return;
	}
	Game_window* gwin   = Game_window::get_instance();
	Main_actor*  avatar = gwin ? gwin->get_main_actor() : nullptr;
	if (!avatar) {
		return;
	}
	Actor*             actor = speaker->as_actor();
	Bark_filter::Input in;
	in.is_person    = actor && actor->get_npc_num() > 0;
	in.is_avatar    = actor && actor == avatar;
	in.non_speaking = in.is_person && silent_shapes.contains(speaker->get_shapenum());
	if (in.is_person && !in.is_avatar) {
		Game_object* outer = speaker->get_outermost();
		if (outer && outer->get_chunk()) {
			int x = 0;
			int y = 0;
			gwin->get_shape_location(outer, x, y);
			const TileRect game = gwin->get_game_rect();
			in.on_screen        = x >= game.x && y >= game.y && x < game.x + game.w && y < game.y + game.h;
		}
		in.distance = speaker->distance(avatar);
	}
	in.conversation_speaking = conversation_speaking();
	if (Bark_filter::decide(in) == Bark_filter::Verdict::drop) {
		log(std::string("bark drop reason=")
			+ (in.non_speaking                 ? "non-speaking"
			   : !in.is_person || in.is_avatar ? "not-a-person"
			   : !in.on_screen                 ? "off-screen"
											   : "far")
			+ " distance=" + std::to_string(in.distance));
		return;
	}
	Bark_filter::Bark b;
	b.speaker        = uint64_t(actor->get_npc_num());
	b.text           = game_text;
	b.distance       = in.distance;
	b.queued_ms      = Game::get_ticks();
	bool dropped_far = false;
	if (!pending_barks.add(b, &dropped_far)) {
		log("bark drop reason=repeat npc=" + std::to_string(b.speaker));
		return;
	}
	log("bark queued npc=" + std::to_string(b.speaker) + " distance=" + std::to_string(b.distance)
		+ (dropped_far ? " (the farthest waiting bark was dropped)" : ""));
	bark_tick(b.queued_ms);
}

void Tts::bark_tick(uint32_t now_ms) {
	pump();    // Starts a rendered line; lets the system voice deliver.
	if (!on) {
		pending_barks.clear();
		return;
	}
	if (const size_t n = pending_barks.drop_stale(now_ms)) {
		log("bark drop reason=stale count=" + std::to_string(n));
	}
	Bark_filter::Bark next;
	if (!pending_barks.empty() && !have_held && !speaking_any() && pending_barks.take(next)) {
		speak_now(next.text, Speech_kind::bark, speaker_of_npc(int(next.speaker)));
	}
	if (!pending_barks.empty() || (last_kind == Speech_kind::bark && speaking_any())) {
		schedule_bark_tick();
	}
}

void Tts::pump() {
	flush_log();
	if (!on) {
		return;
	}
	if (backend && backend->busy()) {
		backend->pump();
	}
	if (ready.load()) {
		start_playback();
	}
	if (have_held && !avatar_line_live()) {
		have_held = false;
		speak_now(held_text, held_kind, held_speaker);
	}
}

void Tts::set_paused(bool paused) {
	if (on && backend) {
		backend->set_paused(paused);
	}
}

bool Tts::busy() const {
	if (!on) {
		return false;
	}
	if (backend && backend->busy()) {
		return true;
	}
	const std::lock_guard<std::mutex> lock(play_mutex);
	Pentagram::AudioMixer*            mixer = Pentagram::AudioMixer::get_instance();
	return play_id >= 0 && mixer && mixer->isPlaying(play_id);
}

// The backend's thread: a sentence has been rendered. The renderer asks for the next one; when the line
// is whole, the main thread plays it (pump).
void Tts::on_audio(uint64_t generation, const Speech_pcm& pcm, bool ok) {
	if (!queue.is_current(generation)) {
		log("drop gen=" + std::to_string(generation) + " (stale)");
		return;
	}
	log("sentence gen=" + std::to_string(generation) + " ok=" + (ok ? "yes" : "no")
		+ " ms=" + std::to_string(pcm.frames() * 1000 / size_t(std::max(pcm.rate, 1))));
	Speech_pcm line;
	if (!backend || !renderer.on_done(generation, pcm, ok, *backend, line)) {
		if (!backend || !renderer.active()) {    // Played by the platform, or not asked of the renderer.
			if (!ok || pcm.samples.empty()) {
				log("nosound gen=" + std::to_string(generation) + " (nothing to play)");
			}
		}
		return;
	}
	const std::lock_guard<std::mutex> lock(play_mutex);
	if (!queue.is_current(generation)) {
		log("drop gen=" + std::to_string(generation) + " (stale)");
		return;
	}
	if (line.samples.empty()) {
		log("nosound gen=" + std::to_string(generation) + " (render failed)");
		return;
	}
	ready_pcm = std::move(line);
	ready_gen = generation;
	ready.store(true);
}

// Main thread: play what the backend handed over, if it is still wanted.
void Tts::start_playback() {
	if (last_kind != Speech_kind::avatar && avatar_playing()) {
		return;    // The Avatar is still saying the answer; this line follows it.
	}
	const bool after_avatar = play_kind == Speech_kind::avatar && last_kind != Speech_kind::avatar && play_id >= 0;
	const std::lock_guard<std::mutex> lock(play_mutex);
	if (!ready.exchange(false)) {
		return;
	}
	const uint64_t generation = ready_gen;
	Speech_pcm     pcm        = std::move(ready_pcm);
	ready_pcm                 = Speech_pcm();
	if (!queue.is_current(generation)) {
		log("drop gen=" + std::to_string(generation) + " (stale)");
		return;
	}
	Audio* audio = Audio::get_ptr();
	if (!audio || !audio->is_audio_enabled()) {
		log("nosound gen=" + std::to_string(generation) + " (no audio)");
		return;
	}
	if (!after_avatar && pending_lead_ms > 0 && !pcm.samples.empty()) {    // A new speaker: a short silence first.
		const size_t frames = size_t(pcm.rate) * size_t(pending_lead_ms) / 1000;
		pcm.samples.insert(pcm.samples.begin(), frames * size_t(std::max(pcm.channels, 1)), int16_t(0));
	}
	if (after_avatar) {    // The NPC answers a moment after the Avatar has spoken.
		Speech_pcm gap;
		gap.rate     = pcm.rate;
		gap.channels = pcm.channels;
		gap.samples.assign(
				size_t(pcm.rate) * size_t(pcm.channels) * size_t(std::max(pacing.sentence_pause_ms, 0)) / 1000, int16_t(0));
		gap.samples.insert(gap.samples.end(), pcm.samples.begin(), pcm.samples.end());
		pcm = std::move(gap);
	}
	const std::vector<uint8_t> wav = Speech_to_wav(pcm);
	if (!dump_dir.empty()) {
		char name[32];
		std::snprintf(name, sizeof name, "/line-%03u.wav", ++dump_count);
		std::ofstream(dump_dir + name, std::ios::binary)
				.write(reinterpret_cast<const char*>(wav.data()), std::streamsize(wav.size()));
	}
	auto buf = std::make_unique<uint8[]>(wav.size());
	std::copy(wav.begin(), wav.end(), buf.get());
	const int vol = std::clamp(audio->get_speech_volume() * 255 / 100 * volume / 100, 0, 255);
	const int id  = int(audio->play(std::move(buf), uint32(wav.size()), false, vol));
	play_id       = id;
	play_gen      = generation;
	play_kind     = last_kind;
	// Audio::play drops its reference to the sample after leaving the mixer
	// lock; asking the mixer (under that lock) orders it before the audio
	// thread's own release at the end of the sample.
	Pentagram::AudioMixer* mixer   = Pentagram::AudioMixer::get_instance();
	const bool             playing = id >= 0 && mixer && mixer->isPlaying(id);
	log("start gen=" + std::to_string(generation) + " playing=" + (playing ? "yes" : "no")
		+ " frames=" + std::to_string(pcm.frames()) + " ms=" + std::to_string(pcm.frames() * 1000 / size_t(std::max(pcm.rate, 1)))
		+ " rate=" + std::to_string(pcm.rate) + " volume=" + std::to_string(vol) + " id=" + std::to_string(id)
		+ (after_avatar ? " after-avatar" : ""));
}

std::string Tts::game_language() {
	switch (Game::get_game_message_language()) {
	case Game_Language::FRENCH:
		return "fr";
	case Game_Language::GERMAN:
		return "de";
	case Game_Language::SPANISH:
		return "es";
	default:
		return "en";
	}
}

// A text file of the mod's patch folder. Empty when there is none.
std::string Tts::read_patch_file(const char* name) {
	if (!is_system_path_defined("<PATCH>") || !U7exists(name)) {
		return std::string();
	}
	try {
		auto in = U7open_in(name, true);
		if (!in) {
			return std::string();
		}
		return std::string((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
	} catch (const std::exception& e) {
		log(std::string(name) + " not read: " + e.what());
		return std::string();
	}
}

// <PATCH>/voice_cast.tsv (the shared cast file) or, when there is none, <PATCH>/tts_names.txt.
// Missing: every speaker is cast by sex and hash.
void Tts::load_cast() {
	cast             = Speech_cast();
	std::string text = read_patch_file("<PATCH>/voice_cast.tsv");
	if (!text.empty()) {
		const size_t n = cast.parse_tsv(text);
		log("cast " + std::to_string(n) + " rows from <PATCH>/voice_cast.tsv (" + std::to_string(cast.bad_lines())
			+ " rows not understood)");
		if (n > 0) {
			return;
		}
		cast = Speech_cast();    // Not usable: fall back to the names file.
	}
	text = read_patch_file("<PATCH>/tts_names.txt");
	if (!text.empty()) {
		const size_t n = cast.parse(text);
		log("cast " + std::to_string(n) + " speakers from <PATCH>/tts_names.txt (" + std::to_string(cast.bad_lines())
			+ " lines not understood)");
	}
}

// The spoken forms of names and old words: the Edition's list (tts_pronounce.txt in exult.flx), then
// <PATCH>/tts_pronounce.txt, whose entries replace the bundled ones. A missing file adds nothing.
void Tts::load_pronounce() {
	pronounce = Speech_text::Pronounce();
	try {
		IExultDataSource ds(File_spec(BUNDLE_CHECK(BUNDLE_EXULT_FLX, EXULT_FLX)), EXULT_FLX_TTS_PRONOUNCE_TXT);
		if (ds.good() && ds.getSize() > 0) {
			const std::string text(reinterpret_cast<const char*>(ds.getPtr()), ds.getSize());
			log("pronounce " + std::to_string(pronounce.parse(text)) + " words from exult.flx");
		}
	} catch (const std::exception& e) {
		log(std::string("pronounce (bundled) not read: ") + e.what());
	}
	const char* name = "<PATCH>/tts_pronounce.txt";
	if (!is_system_path_defined("<PATCH>") || !U7exists(name)) {
		return;
	}
	try {
		auto in = U7open_in(name, true);
		if (!in) {
			return;
		}
		const std::string text((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
		log("pronounce " + std::to_string(pronounce.parse(text)) + " words from " + name);
	} catch (const std::exception& e) {
		log(std::string("pronounce not read: ") + e.what());
	}
}

// The shapes whose barks are never spoken (animals): the Edition's list (tts_bark_silent.txt in exult.flx), then
// <PATCH>/tts_bark_silent.txt, which adds to it. A missing file adds nothing.
void Tts::load_silent_shapes() {
	silent_shapes.clear();
	const std::string game = Game::get_game_type() == SERPENT_ISLE ? "si" : "bg";
	try {
		IExultDataSource ds(File_spec(BUNDLE_CHECK(BUNDLE_EXULT_FLX, EXULT_FLX)), EXULT_FLX_TTS_BARK_SILENT_TXT);
		if (ds.good() && ds.getSize() > 0) {
			const std::string text(reinterpret_cast<const char*>(ds.getPtr()), ds.getSize());
			log("silent shapes " + std::to_string(silent_shapes.parse(text, game)) + " from exult.flx");
		}
	} catch (const std::exception& e) {
		log(std::string("silent shapes (bundled) not read: ") + e.what());
	}
	const char* name = "<PATCH>/tts_bark_silent.txt";
	if (!is_system_path_defined("<PATCH>") || !U7exists(name)) {
		return;
	}
	try {
		auto in = U7open_in(name, true);
		if (!in) {
			return;
		}
		const std::string text((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
		log("silent shapes " + std::to_string(silent_shapes.parse(text, game)) + " from " + name);
	} catch (const std::exception& e) {
		log(std::string("silent shapes not read: ") + e.what());
	}
}

const char* Tts::backend_name() const {
	return backend ? backend->name() : "none";
}

bool Tts::backend_available() const {
	return backend && backend->available();
}

std::vector<Speech_voice> Tts::voices() {
	if (backend) {
		return backend->voices();
	}
	std::unique_ptr<Speech_backend> b = make_backend("auto");
	return b ? b->voices() : std::vector<Speech_voice>();
}
