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
#ifndef SPEECH_H
#define SPEECH_H
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
/*
 *  Read-aloud, engine side that knows nothing of Exult: the text clean-up,
 *  the speech queue and the backend interface. No SDL and no engine
 *  includes, so Speech_test links it on its own. Tts.{h,cc} joins it to the
 *  mixer, the config and the game.
 *
 *  Idea and approach (speak each conversation page when it is shown, name
 *  the speaker only when it changes, stop on the next page or when the
 *  window closes) are zirize's, from exult discussion #1074. This code is
 *  written fresh.
 */
enum class Speech_kind {
	conversation,
	choice,
	book,
	sign,
	ui
};

struct Speech_voice {
	std::string id;
	std::string name;
	std::string language;           // BCP 47, e.g. en-GB.
	int         quality = 0;        // 0 standard (compact), 1 enhanced, 2 premium.
	bool        novelty = false;    // A novelty voice (Bells, Zarvox ...): never picked by itself.
	int         gender  = -1;       // 0 male, 1 female, -1 not known (the backend does not say).
};

// The gender of a voice: its own when it says (0 or 1), else a guess from the
// first name of the common system voices (Daniel, Serena, David, Zira ...), else -1.
int Speech_voice_gender(const Speech_voice& voice);

// The voice to use when none is set: the best quality installed for the
// language (en, fr, de, es), and among equal quality en-GB, en-AU, en-US
// (for other languages the language's own country first). -1 if none.
int         Speech_pick_voice(const std::vector<Speech_voice>& voices, const std::string& language);
const char* Speech_quality_name(int quality);

// What a backend gets with a line. Rate and pitch are factors (1 = the
// voice's own).
struct Speech_request {
	std::string voice_id;
	std::string language    = "en";    // Of the game text.
	float       rate        = 1.0f;
	float       pitch       = 1.0f;
	float       volume      = 1.0f;     // Used by backends that play on their own.
	uint64_t    generation  = 0;        // Echoed back with the audio.
	bool        play_direct = false;    // Do not hand the audio back; play it on the platform output.
	// SSML for the same line, for a backend that supports_ssml(). Empty: speak
	// the plain text. A backend that cannot use it speaks the plain text.
	std::string ssml;
};

// Mono or stereo 16-bit PCM handed back by a backend that renders.
struct Speech_pcm {
	std::vector<int16_t> samples;
	int                  rate     = 22050;
	int                  channels = 1;

	size_t frames() const {
		return channels > 0 ? samples.size() / size_t(channels) : 0;
	}
};

class Speech_backend {
public:
	// Called on any thread when a line is rendered (ok) or failed (!ok).
	using Done = std::function<void(uint64_t generation, const Speech_pcm& pcm, bool ok)>;
	virtual ~Speech_backend();
	virtual const char* name() const      = 0;
	virtual bool        available() const = 0;
	// True: speak() hands the audio to the Done callback (Exult's mixer
	// plays it). False: the backend plays it on the platform output.
	virtual bool                      renders_to_buffer() const = 0;
	virtual std::vector<Speech_voice> voices() const            = 0;

	// True when speak() understands Speech_request::ssml (pauses, phonemes).
	virtual bool supports_ssml() const {
		return false;
	}

	// Never blocks. Replaces whatever is being spoken.
	virtual void speak(const std::string& utf8, const Speech_request& req) = 0;
	virtual void stop()                                                    = 0;
	virtual bool busy() const                                              = 0;

	// Only for backends that play on their own.
	virtual void set_paused(bool) {}

	// Called from the main thread; lets a backend service a run loop.
	virtual void pump() {}

	void set_done(Done cb) {
		const std::lock_guard<std::mutex> lock(done_mutex);
		done = std::move(cb);
	}

protected:
	void deliver(uint64_t generation, const Speech_pcm& pcm, bool ok) {
		Done cb;
		{
			const std::lock_guard<std::mutex> lock(done_mutex);
			cb = done;
		}
		if (cb) {
			cb(generation, pcm, ok);
		}
	}

private:
	std::mutex done_mutex;
	Done       done;
};

// Backend factories. Each returns nullptr when not built for the platform;
// a backend that is built can still report available() == false.
std::unique_ptr<Speech_backend> Make_system_speech_backend();     // macOS, Windows.
std::unique_ptr<Speech_backend> Make_speechd_speech_backend();    // Linux, speech-dispatcher.
std::unique_ptr<Speech_backend> Make_fake_speech_backend();       // Tests: a short tone.
// A user's command (Piper, espeak-ng ...): the text on its stdin, WAV or raw
// 16-bit mono PCM at raw_rate on its stdout. nullptr when command is empty.
std::unique_ptr<Speech_backend> Make_command_speech_backend(const std::string& command, int raw_rate);

/*
 *  Text clean-up. The input is game text (usecode strings as the game
 *  fonts hold them); the output is plain UTF-8 to speak, empty when there
 *  is nothing to say.
 */
namespace Speech_text {
	/*
	 *  Spoken forms of words (names the voice gets wrong), read from
	 *  <PATCH>/tts_pronounce.txt: one "Word = spoken form" per line, '#'
	 *  starts a comment. Whole words, matched without regard to case.
	 */
	class Pronounce {
	public:
		struct Entry {
			std::string respelling;    // Plain text said in its place. Empty: the word is left as it is.
			std::string ipa;           // IPA phonemes for an SSML backend. Empty: none.
		};

		// Returns the number of entries read. The form is "Word = respelling",
		// "Word = ipa:phonemes" or "Word = ipa:phonemes | respelling".
		size_t      parse(const std::string& file_text);
		std::string apply(const std::string& text) const;
		// The entry for a lower-case word (letters, digits, inner and leading
		// apostrophes), or null.
		const Entry* find(const std::string& lower_word) const;
		// The entry for a word as it is written. When the whole word has none, a
		// leading apostrophe ("'Tis") and a possessive "'s" are left out: lead and
		// tail are the number of bytes of the word they take.
		const Entry* find_word(const std::string& word, size_t& lead, size_t& tail) const;

		bool empty() const {
			return words.empty();
		}

	private:
		std::vector<std::pair<std::string, Entry>> words;    // Lower-case word, entry.
	};

	struct Options {
		// The Avatar's name. Replaces the placeholder <Avatar> (any case)
		// that a mod or the pronunciation file may use. Empty: the
		// placeholder is dropped.
		std::string avatar_name;
		// The text is set in a Serpentine rune font; never spoken.
		bool rune_font = false;
		// Bytes of 0x80 and above that are not part of a valid UTF-8
		// sequence. Null: Latin-1.
		std::function<std::string(unsigned char)> byte_to_utf8;
		// At most this many bytes of output (cut at a space).
		size_t max_bytes = 32768;
		// Spoken forms of words, or null.
		const Pronounce* pronounce = nullptr;
		// Keep what an SSML builder needs: an ellipsis stays U+2026, and a line
		// break or '~' becomes '\n' (a paragraph or a short pause, by what
		// comes before it). No '.' is inserted and the spoken forms are not
		// applied (Speech_ssml_build does that).
		bool structured = false;
	};

	// '*' and '\r' dropped, white space becomes one space, '^x' is x in
	// capitals, '@' is a quote, runes and control characters are dropped,
	// invalid UTF-8 is read as game bytes. A line break or '~' after
	// unfinished text, and an ellipsis, become a sentence pause ('.').
	// Old forms (thee, thou, 'tis) are left alone. Then the spoken forms.
	std::string clean(const std::string& game_text, const Options& opt);
	// Same rules for a speaker label.
	std::string clean_name(const std::string& label, const Options& opt);
	// True for the code points of the Runic block and the private use area.
	bool is_rune(uint32_t codepoint);
}    // namespace Speech_text

/*
 *  The queue: the one line being said, who said it, and the generation
 *  that lets a late buffer be told from a current one. A new line or a
 *  stop makes every older generation stale. Thread safe.
 */
class Speech_queue {
public:
	struct Line {
		uint64_t    generation = 0;
		std::string text;       // What is spoken: name (if due) and text.
		std::string speaker;    // Cleaned label of the speaker.
		Speech_kind kind = Speech_kind::conversation;
	};

	// Name the speaker in front of the text, only for the first line after
	// the speaker changed (or after reset()).
	void set_speaker_names(bool on);
	// Accept a line: returns the generation of the new line and the text to
	// speak. False (and no new generation) when nothing is left to say.
	bool submit(const std::string& text, Speech_kind kind, const std::string& speaker, Line& out);
	// Everything older than the returned generation is now stale.
	uint64_t stop();
	// The speaker and the last line are forgotten (conversation closed).
	void reset();
	// Is the audio of this generation still wanted?
	bool     is_current(uint64_t generation) const;
	uint64_t current() const;
	// True while a line was submitted and not stopped.
	bool active() const;
	// The last submitted line, for a repeat request.
	bool last(Line& out) const;

private:
	mutable std::mutex mutex;
	uint64_t           gen      = 0;
	bool               live     = false;
	bool               names    = true;
	bool               has_last = false;
	std::string        last_speaker;
	bool               spoke_speaker = false;
	Line               last_line;
};

// A WAV file image of the PCM (RIFF header and the samples), for
// Audio::play. Empty when there are no samples.
std::vector<uint8_t> Speech_to_wav(const Speech_pcm& pcm);
// Read a WAV file image (16-bit PCM, mono or stereo). False if it is not one.
bool Speech_from_wav(const std::vector<uint8_t>& wav, Speech_pcm& pcm);

/*
 *  Voice per character. A speaker is told apart by NPC number (stable for a
 *  save and a mod) or by the name shown. The voice comes from, in order:
 *  the cast file (<PATCH>/tts_names.txt), silence for the Avatar and (by
 *  default) creatures, the voice chosen in Options (when it names one), then
 *  a pool of the installed voices of the speaker's sex: one picked by a
 *  stable hash of the NPC number, with a small pitch and rate offset of its own.
 */
struct Speech_speaker {
	int         npc  = 0;            // NPC number, 0 when not known.
	int         face = 0;            // Face (portrait) number, 0 when not known.
	std::string name;                // As shown (cleaned), may be empty.
	int         sex = -1;            // 0 male, 1 female, -1 not known.
	std::string desc;                // What the game calls the shape (woman, wench, old man): a hint of the sex.
	bool        creature = false;    // Not a person (monster shape class): no voice by default.
	bool        avatar   = false;    // The Avatar's own words are never read.
};

struct Speech_cast_entry {
	std::string voice;             // A voice name or id. Empty or "auto": by the pool.
	bool        silent = false;    // "none": this speaker is not read.
	int         sex    = -1;       // "sex=f" or "sex=m": the sex for the pool; -1 not set.
	float       pitch  = 0;        // Factor, 0: not set.
	float       rate   = 0;        // Factor, 0: not set.
};

// <PATCH>/voice_cast.tsv (the shared cast file, docs/tts.md) fills the same table: rows are found by NPC number,
// then face number, then the generic row of the speaker's sex; never by name. Without that file
// <PATCH>/tts_names.txt is read:
// <PATCH>/tts_names.txt: "speaker = voice [pitch=1.05] [rate=0.95] [sex=f]" per line, '#'
// starts a comment. The speaker is an NPC number or a name (any case; a
// leading or trailing '*' is a wildcard). The voice is a name (in double
// quotes when it holds spaces), an identifier, "auto" or "none".
class Speech_cast {
public:
	// Returns the number of entries read; lines that are not understood are counted in bad_lines().
	size_t                   parse(const std::string& file_text);
	const Speech_cast_entry* find(int npc, const std::string& name) const;
	// The NPC number, then the face number, then the name.
	const Speech_cast_entry* find(int npc, int face, const std::string& name) const;
	// The tab-separated cast file (voice_cast.tsv). Returns the number of rows read; a header without
	// "id" and one of "npc" or "face" makes the whole file bad (counted once), a bad row is counted and skipped.
	size_t parse_tsv(const std::string& file_text);
	// The fallback row for a sex (0 male, 1 female): "generic-m*" or "generic-f*". Null when there is none.
	const Speech_cast_entry* generic(int sex) const;

	size_t bad_lines() const {
		return bad;
	}

	bool empty() const {
		return by_num.empty() && by_face.empty() && by_name.empty() && !generic_row[0].first && !generic_row[1].first;
	}

private:
	std::vector<std::pair<int, Speech_cast_entry>>         by_num;
	std::vector<std::pair<int, Speech_cast_entry>>         by_face;
	std::pair<bool, Speech_cast_entry>                     generic_row[2];    // Male, female.
	std::vector<std::pair<std::string, Speech_cast_entry>> by_name;           // Lower-case pattern.
	size_t                                                 bad = 0;
};

struct Speech_cast_settings {
	std::string fixed_voice;              // Narrator voice from Options. Empty or "auto": the pool.
	bool        per_character = true;     // False: everyone gets the narrator voice.
	bool        creatures     = false;    // True: creatures speak too (by the pool).
};

struct Speech_voice_choice {
	std::string voice_id;    // Empty: the backend's default voice.
	std::string voice_name;
	std::string language;    // Of the voice (en-GB), empty when not known.
	std::string how;         // cast, cast-missing, pool, fixed, narrator, creature, avatar.
	float       pitch  = 1.0f;
	float       rate   = 1.0f;
	bool        silent = false;
};

// 1 for a description with a word that names a woman (woman, wench, priestess), 0 for a man (man,
// townsman, king), else -1. English only; the cast file's sex= covers the rest.
int Speech_guess_sex(const std::string& description);
// A stable hash of a speaker (the NPC number, else the name): the same on every run and machine.
uint32_t Speech_speaker_hash(const Speech_speaker& who);
// The pool for a sex (0 or 1) and a language: the best installed qualities, accents en-GB, en-AU,
// en-US and others last, widened one accent at a time until it holds min_size voices.
// Sorted, so it does not depend on the order the backend lists the voices in.
std::vector<Speech_voice> Speech_voice_pool(
		const std::vector<Speech_voice>& voices, const std::string& language, int sex, size_t min_size = 3);
Speech_voice_choice Speech_choose_voice(
		const std::vector<Speech_voice>& voices, const std::string& language, const Speech_speaker& who, const Speech_cast* cast,
		const Speech_cast_settings& settings);

/*
 *  SSML for one line, from the structured text of Speech_text::clean
 *  (Options::structured; the speaker's name goes in front as text): pauses at commas, stops, ellipses, dashes and
 *  paragraph breaks, IPA phonemes for words with an "ipa:" spoken form (the
 *  respelling otherwise). Everything is escaped. language is the voice's
 *  (en-GB), written as xml:lang.
 */
struct Speech_pacing {
	int   comma_ms     = 120;
	int   colon_ms     = 200;
	int   stop_ms      = 320;    // . ! ?
	int   ellipsis_ms  = 600;
	int   dash_ms      = 220;
	int   paragraph_ms = 650;
	float scale        = 1.0f;    // Multiplies every pause.
	// The voice's own pitch and rate factors (1 = unchanged), written as <prosody>.
	// AVSpeech ignores the utterance's rate and pitch once the utterance is made from SSML.
	float pitch = 1.0f;
	float rate  = 1.0f;
};

std::string Speech_ssml_build(
		const std::string& structured, const Speech_text::Pronounce* pronounce, const Speech_pacing& pacing,
		const std::string& language);
#endif
