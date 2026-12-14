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
#include "font_map.h"
#include "game.h"
#include "gamewin.h"
#include "utils.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>

Tts& Tts::get() {
	static Tts instance;
	return instance;
}

Tts::~Tts() {
	if (backend) {    // The backend's thread may still call on_audio.
		backend->set_done(nullptr);
		backend->stop();
	}
}

void Tts::log(const std::string& line) const {
	if (log_on.load()) {
		std::cout << "TTS " << line << '\n' << std::flush;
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
	Voice_player::get().configure();    // Voice clips (docs/voice_pack.md): off unless config/audio/voice/enabled says so.
	std::string enabled;
	config->value("config/audio/tts/enabled", enabled, "off");
	const bool want = enabled == "on" || enabled == "yes";
	if (!want) {
		if (on) {
			stop("disabled");
		}
		on = false;
		backend.reset();
		return;
	}
	std::string which;
	std::string choices;
	std::string names;
	int         rate_pct = 100;
	config->value("config/audio/tts/backend", which, "auto");
	config->value("config/audio/tts/voice", voice_id, "");
	config->value("config/audio/tts/rate", rate_pct, 100);
	config->value("config/audio/tts/volume", volume, 100);
	config->value("config/audio/tts/speak_choices", choices, "on_show");
	config->value("config/audio/tts/speaker_names", names, "auto");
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
	choices_on_show             = choices == "on_show";
	cast_settings.per_character = per_char != "no";
	cast_settings.creatures     = creatures == "yes" || creatures == "on";
	use_ssml                    = ssml != "no" && ssml != "off";
	// Spoken names: with a voice for each person the voice says who it is.
	queue.set_speaker_names(names == "yes" || (names != "no" && !cast_settings.per_character));
	const char* env = std::getenv("EXULT_TTS_LOG");
	log_on.store(env && *env && *env != '0');
	const char* dir       = std::getenv("EXULT_TTS_DUMP");
	dump_dir              = dir ? dir : "";
	const std::string key = which + "|" + command + "|" + std::to_string(command_rate);
	if (backend && key != backend_key) {    // The choice of engine changed.
		backend->set_done(nullptr);
		backend->stop();
		backend.reset();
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
	if (on) {
		voice_list = backend->voices();
	}
	cast_settings.fixed_voice = voice_id == "auto" ? std::string() : voice_id;
	if (on && (voice_id.empty() || voice_id == "auto")) {
		const int pick = Speech_pick_voice(voice_list, language);
		if (pick >= 0) {
			const Speech_voice& v = voice_list[size_t(pick)];
			voice_used            = v.id;
			log("voice auto -> \"" + v.name + "\" " + v.language + " " + Speech_quality_name(v.quality) + " ("
				+ std::to_string(voice_list.size()) + " voices)");
		}
	} else {
		voice_used = voice_id;
	}
	if (on) {
		load_pronounce();
		load_cast();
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
	on = backend != nullptr;
	voice_list.clear();
	if (on) {
		voice_list = backend->voices();
	}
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
			queue.stop();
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
	if (kind == Speech_kind::choice && !choices_on_show) {
		return;
	}
	Speech_text::Options opt;
	if (Game_window* gwin = Game_window::get_instance()) {
		if (Main_actor* avatar = gwin->get_main_actor()) {
			opt.avatar_name = avatar->get_npc_name();
		}
	}
	opt.pronounce    = &pronounce;
	opt.byte_to_utf8 = [](unsigned char c) {
		char out[FONT_MAP_MAX_UTF8_BYTES + 1];
		translate_font_hex_to_utf8(c, out);
		return std::string(out);
	};
	Speech_speaker who_in = speaker;
	// The cast file matches the name as shown; the spoken form (pronunciation) is only for saying it.
	Speech_text::Options shown    = opt;
	shown.pronounce               = nullptr;
	who_in.name                   = Speech_text::clean_name(speaker.name, shown);
	const std::string spoken_name = Speech_text::clean_name(speaker.name, opt);
	// Narration (answers, signs) has no speaker and the narrator's voice.
	const Speech_voice_choice voice = Speech_choose_voice(voice_list, language, who_in, &cast, cast_settings);
	log("voice speaker=\"" + who_in.name + "\" npc=" + std::to_string(who_in.npc) + " face=" + std::to_string(who_in.face)
		+ " sex=" + std::to_string(who_in.sex) + " desc=\"" + who_in.desc + "\"" + (who_in.creature ? " creature" : "")
		+ (who_in.avatar ? " avatar" : "") + " -> "
		+ (voice.silent ? std::string("silent") : "\"" + voice.voice_name + "\" " + voice.language) + " pitch="
		+ std::to_string(voice.pitch).substr(0, 5) + " rate=" + std::to_string(voice.rate).substr(0, 5) + " how=" + voice.how);
	if (voice.silent) {
		stop("silent");
		return;
	}
	const std::string  text = Speech_text::clean(game_text, opt);
	Speech_queue::Line line;
	if (!queue.submit(text, kind, spoken_name, line)) {
		stop("nothing-to-say");
		return;
	}
	// The line before it is stale now; cut it off.
	stop_playing("new-line", line.generation);
	if (backend) {
		backend->stop();
	}
	Speech_request req;
	req.voice_id    = voice.voice_id.empty() ? voice_used : voice.voice_id;
	req.language    = language;
	req.rate        = std::clamp(rate * k_base_pace * voice.rate, 0.4f, 2.0f);
	req.pitch       = voice.pitch;
	req.generation  = line.generation;
	Audio* audio    = Audio::get_ptr();
	req.play_direct = !backend->renders_to_buffer() || !audio || !audio->is_audio_enabled();
	req.volume      = float(audio ? audio->get_speech_volume() : 100) / 100.0f * float(volume) / 100.0f;
	// Pauses at commas, stops, ellipses, dashes and paragraphs, where the voice engine reads SSML.
	if (use_ssml && backend->supports_ssml()) {
		Speech_text::Options so      = opt;
		so.structured                = true;
		so.pronounce                 = nullptr;
		const std::string structured = Speech_text::clean(game_text, so);
		// The line the queue made is the name (when due) and the plain text.
		const std::string lead
				= line.text.size() > text.size() ? line.text.substr(0, line.text.size() - text.size()) : std::string();
		Speech_pacing pacing;
		pacing.scale = std::clamp(1.0f / std::max(rate, 0.5f), 0.7f, 1.6f);
		pacing.pitch = req.pitch;
		pacing.rate  = req.rate;
		req.ssml     = Speech_ssml_build(lead + structured, &pronounce, pacing, voice.language);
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
		+ " direct=" + (req.play_direct ? "yes" : "no") + " ssml=" + (req.ssml.empty() ? "no" : "yes")
		+ " lead=" + std::to_string(pending_lead_ms) + " speaker=\"" + who_in.name + "\" text=\"" + line.text + "\"");
	if (!req.ssml.empty()) {
		log("ssml gen=" + std::to_string(line.generation) + " " + req.ssml);
	}
	backend->speak(line.text, req);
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
	queue.stop();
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
	if (on && queue.last(line)) {
		say(line.text, line.kind, std::string());
	}
}

void Tts::pump() {
	if (!on) {
		return;
	}
	if (backend && backend->busy()) {
		backend->pump();
	}
	if (ready.load()) {
		start_playback();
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

// The backend's thread: a line has been rendered. Only hands it over; the
// main thread plays it (pump).
void Tts::on_audio(uint64_t generation, const Speech_pcm& pcm, bool ok) {
	const std::lock_guard<std::mutex> lock(play_mutex);
	if (!queue.is_current(generation)) {
		log("drop gen=" + std::to_string(generation) + " (stale)");
		return;
	}
	if (!ok || pcm.samples.empty()) {
		log("nosound gen=" + std::to_string(generation) + " (render failed)");
		return;
	}
	ready_pcm = pcm;
	ready_gen = generation;
	ready.store(true);
}

// Main thread: play what the backend handed over, if it is still wanted.
void Tts::start_playback() {
	const std::lock_guard<std::mutex> lock(play_mutex);
	if (!ready.exchange(false)) {
		return;
	}
	const uint64_t generation = ready_gen;
	Speech_pcm     pcm        = std::move(ready_pcm);
	ready_pcm                 = Speech_pcm();
	if (pending_lead_ms > 0 && !pcm.samples.empty()) {    // A new speaker: a short silence first.
		const size_t frames = size_t(pcm.rate) * size_t(pending_lead_ms) / 1000;
		pcm.samples.insert(pcm.samples.begin(), frames * size_t(std::max(pcm.channels, 1)), int16_t(0));
	}
	if (!queue.is_current(generation)) {
		log("drop gen=" + std::to_string(generation) + " (stale)");
		return;
	}
	Audio* audio = Audio::get_ptr();
	if (!audio || !audio->is_audio_enabled()) {
		log("nosound gen=" + std::to_string(generation) + " (no audio)");
		return;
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
	// Audio::play drops its reference to the sample after leaving the mixer
	// lock; asking the mixer (under that lock) orders it before the audio
	// thread's own release at the end of the sample.
	Pentagram::AudioMixer* mixer   = Pentagram::AudioMixer::get_instance();
	const bool             playing = id >= 0 && mixer && mixer->isPlaying(id);
	log("start gen=" + std::to_string(generation) + " playing=" + (playing ? "yes" : "no")
		+ " frames=" + std::to_string(pcm.frames()) + " ms=" + std::to_string(pcm.frames() * 1000 / size_t(std::max(pcm.rate, 1)))
		+ " rate=" + std::to_string(pcm.rate) + " volume=" + std::to_string(vol) + " id=" + std::to_string(id));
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

// <PATCH>/tts_pronounce.txt: spoken forms of names and old words. Missing: none.
void Tts::load_pronounce() {
	pronounce              = Speech_text::Pronounce();
	const std::string text = read_patch_file("<PATCH>/tts_pronounce.txt");
	if (!text.empty()) {
		log("pronounce " + std::to_string(pronounce.parse(text)) + " words from <PATCH>/tts_pronounce.txt");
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
