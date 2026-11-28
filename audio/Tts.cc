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
	config->value("config/audio/tts/speaker_names", names, "yes");
	config->value("config/audio/tts/command", command, "");
	config->value("config/audio/tts/command_rate", command_rate, 22050);
	command_rate    = std::clamp(command_rate, 8000, 96000);
	language        = game_language();
	rate            = float(std::clamp(rate_pct, 50, 200)) / 100.0f;
	volume          = std::clamp(volume, 0, 100);
	choices_on_show = choices == "on_show";
	queue.set_speaker_names(names != "no");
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
	if (on && (voice_id.empty() || voice_id == "auto")) {
		const std::vector<Speech_voice> list = backend->voices();
		const int                       pick = Speech_pick_voice(list, language);
		if (pick >= 0) {
			voice_used = list[size_t(pick)].id;
			log("voice auto -> \"" + list[size_t(pick)].name + "\" " + list[size_t(pick)].language + " "
				+ Speech_quality_name(list[size_t(pick)].quality) + " (" + std::to_string(list.size()) + " voices)");
		}
	} else {
		voice_used = voice_id;
	}
	if (on) {
		load_pronounce();
	}
	log(std::string("configure on=") + (on ? "yes" : "no") + " backend=" + (backend ? backend->name() : "none") + " voice=\""
		+ voice_id + "\" rate=" + std::to_string(rate_pct) + " volume=" + std::to_string(volume));
}

void Tts::set_backend_for_test(std::unique_ptr<Speech_backend> b) {
	backend = std::move(b);
	if (backend) {
		backend->set_done([this](uint64_t g, const Speech_pcm& p, bool ok) {
			on_audio(g, p, ok);
		});
	}
	on = backend != nullptr;
}

void Tts::say(const std::string& game_text, Speech_kind kind, const std::string& speaker) {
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
	const std::string  text = Speech_text::clean(game_text, opt);
	const std::string  who  = Speech_text::clean_name(speaker, opt);
	Speech_queue::Line line;
	if (!queue.submit(text, kind, who, line)) {
		stop("nothing-to-say");
		return;
	}
	// The line before it is stale now; cut it off.
	stop_playing("new-line", line.generation);
	if (backend) {
		backend->stop();
	}
	Speech_request req;
	req.voice_id    = voice_used;
	req.language    = language;
	req.rate        = rate;
	req.generation  = line.generation;
	Audio* audio    = Audio::get_ptr();
	req.play_direct = !backend->renders_to_buffer() || !audio || !audio->is_audio_enabled();
	req.volume      = float(audio ? audio->get_speech_volume() : 100) / 100.0f * float(volume) / 100.0f;
	log("say gen=" + std::to_string(line.generation) + " kind=" + std::to_string(int(kind))
		+ " direct=" + (req.play_direct ? "yes" : "no") + " speaker=\"" + who + "\" text=\"" + line.text + "\"");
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
	if (!on) {
		return;
	}
	stop("closed");
	queue.reset();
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
	const uint64_t   generation = ready_gen;
	const Speech_pcm pcm        = std::move(ready_pcm);
	ready_pcm                   = Speech_pcm();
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

// <PATCH>/tts_pronounce.txt: spoken forms of names. Missing: none.
void Tts::load_pronounce() {
	pronounce        = Speech_text::Pronounce();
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
