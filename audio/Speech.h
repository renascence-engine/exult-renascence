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
#include <map>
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
	ui,
	avatar,    // The answer the player chose, said in the Avatar's voice.
	bark       // A short line over a person's head (Tts::bark); never replaces a conversation line.
};

struct Speech_voice {
	std::string id;
	std::string name;
	std::string language;           // BCP 47, e.g. en-GB.
	int         quality = 0;        // 0 standard (compact), 1 enhanced, 2 premium.
	bool        novelty = false;    // A novelty voice (Bells, Zarvox ...): never picked by itself.
	int         gender  = 0;        // 0 unknown, 1 male, 2 female.
};

// The gender of a voice, 0 male or 1 female: its own when the backend says (Speech_voice::gender 1 or 2), else a
// guess from the first name of the common system voices (Daniel, Serena, David, Zira ...), else -1.
int Speech_voice_gender(const Speech_voice& voice);

// The voice to use when none is set: the best quality installed for the
// language (en, fr, de, es), and among equal quality en-GB, en-AU, en-US
// (for other languages the language's own country first). -1 if none.
int Speech_pick_voice(const std::vector<Speech_voice>& voices, const std::string& language);
// The Avatar's voice: like Speech_pick_voice, but never avoid_id (the narrator's voice), and a voice of
// the Avatar's gender first (female or male; a voice of unknown gender ranks between). -1 if none.
int Speech_pick_avatar_voice(
		const std::vector<Speech_voice>& voices, const std::string& language, const std::string& avoid_id, bool female);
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
	// SSML for the same text, for a backend that supports_ssml() (phonemes). Empty: speak the plain text.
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

	// Never blocks. Replaces whatever is being spoken.
	virtual void speak(const std::string& utf8, const Speech_request& req) = 0;
	virtual void stop()                                                    = 0;
	virtual bool busy() const                                              = 0;

	// True when speak() understands Speech_request::ssml (phonemes, pitch and rate, pauses).
	virtual bool supports_ssml() const {
		return false;
	}

	// True when asking for one sentence after another costs next to nothing (the engine stays loaded), so a
	// line can be rendered a sentence at a time and its pauses set by Speech_renderer.
	virtual bool cheap_restart() const {
		return false;
	}

	// Load the engine and this voice now (nothing is audible), so the first line is not slow.
	virtual void warm_up(const std::string& /*voice_id*/) {}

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
	 *  Spoken forms of words (names the voice gets wrong). The Edition's own list is bundled
	 *  (data/tts_pronounce.txt, in exult.flx); a mod or player adds to it and overrides it with
	 *  <PATCH>/tts_pronounce.txt. One entry per line, '#' starts a comment:
	 *      word = respelling                  plain text said in its place
	 *      word = ipa:IPA phonemes | respelling   IPA for a voice that takes SSML, else the respelling
	 *  A word is letters, digits and inner apostrophes ("thou'rt"); a leading apostrophe ("'tis") is part
	 *  of it when the entry has one. A key that ends in '.' (an abbreviation, "dr.") also takes the
	 *  full stop of the text. Matched without regard to case; a later entry for a word replaces an earlier one.
	 *  A possessive 's after a word that has an entry is kept.
	 */
	class Pronounce {
	public:
		struct Entry {
			std::string respelling;    // Plain text said in its place (never empty).
			std::string ipa;           // IPA phonemes for an SSML backend, or empty.
		};

		// Returns the number of entries read.
		size_t parse(const std::string& file_text);
		// Replace the words that have an entry. With mark_phonemes, a word with IPA comes out as
		// "\x01" ipa "\x02" respelling "\x03", for Speech_text::plain or Speech_text::ssml to settle.
		std::string  apply(const std::string& text, bool mark_phonemes = false) const;
		const Entry* find(const std::string& lower_word) const;
		// The entry for a word as it is written. When the whole word has none, a leading apostrophe ("'Tis")
		// and a possessive "'s" are left out: lead and tail are the number of bytes of the word they take.
		const Entry* find_word(const std::string& word, size_t& lead, size_t& tail) const;

		bool empty() const {
			return words.empty();
		}

		size_t size() const {
			return words.size();
		}

		const std::map<std::string, Entry>& entries() const {
			return words;
		}

	private:
		std::map<std::string, Entry> words;    // Lower-case word.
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
		// Leave the IPA of the spoken forms in the text as marks (see Pronounce::apply).
		bool mark_phonemes = false;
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
	// The text without the phoneme marks of Pronounce::apply: the respellings stay.
	std::string plain(const std::string& marked);
	// True when the text has phoneme marks.
	bool has_phonemes(const std::string& marked);
	// An SSML document for the text: each marked word is a <phoneme alphabet="ipa"> element holding its
	// respelling. Everything is escaped. language is BCP 47 (en-GB), may be empty. A pitch or rate other than 1 is
	// written as <prosody>: AVSpeech ignores the utterance's own once it is made from SSML.
	std::string ssml(const std::string& marked, const std::string& language, float pitch = 1.0f, float rate = 1.0f);
	// The text cut into sentences (after . ! or ? and any closing quote, when a space follows and the next
	// letter is not lower case). Phoneme marks are never cut. Pieces with nothing to say join the one before.
	std::vector<std::string> split_sentences(const std::string& marked);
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
 *  Pacing. A voice pauses at every comma, colon and stop for about the same time (measured on macOS,
 *  Premium en-GB: 390 ms at a comma, 260 ms at a stop), so a line with many commas stutters. A line is
 *  rendered a sentence at a time (when the backend can restart cheaply), the pauses inside a sentence
 *  are cut to clause_pause_ms and the sentences are joined with sentence_pause_ms of silence, in one
 *  buffer, so the mixer plays it without a gap of its own.
 */
struct Speech_pacing {
	int  sentence_pause_ms = 280;     // Silence between two sentences.
	int  clause_pause_ms   = 110;     // What a pause inside a sentence is cut to.
	int  clause_min_ms     = 160;     // A silence at least this long inside a sentence is a clause pause.
	bool smooth            = true;    // False: the line is rendered whole and left as the voice made it.
};

// One rendered sentence with its edges trimmed and its inner pauses cut (see Speech_pacing).
Speech_pcm Speech_shape_sentence(const Speech_pcm& pcm, const Speech_pacing& pacing);
// Join a following sentence to what is rendered so far, with the sentence pause between.
void Speech_append_sentence(Speech_pcm& line, const Speech_pcm& sentence, const Speech_pacing& pacing);
// Silence of the given length at the format of the PCM.
void Speech_append_silence(Speech_pcm& line, int ms);

/*
 *  Renders one line through a backend: sentence by sentence (the next is asked for as soon as the last
 *  arrives) or whole, and hands back one buffer. The backend's Done callback goes to on_done(). Thread safe.
 */
class Speech_renderer {
public:
	// Ask the backend for the first sentence of the line (marked text, see Pronounce::apply).
	void start(
			Speech_backend& backend, const std::string& marked_text, const Speech_request& request, const Speech_pacing& pacing,
			const std::string& language);
	// A sentence came back. True when the line is complete: out holds all of it (empty if nothing rendered).
	// A generation that is not the line's is ignored (false).
	bool on_done(uint64_t generation, const Speech_pcm& pcm, bool ok, Speech_backend& backend, Speech_pcm& out);
	void cancel();
	bool active() const;

private:
	void                         ask(Speech_backend& backend);    // The caller holds the mutex.
	mutable std::recursive_mutex mutex;                           // A backend may call Done from inside speak().
	bool                         running = false;
	bool                         shaped  = false;
	std::vector<std::string>     sentences;
	size_t                       next = 0;
	Speech_request               req;
	Speech_pacing                pace;
	std::string                  lang;
	bool                         ssml_ok = false;
	Speech_pcm                   line;
	bool                         any = false;
};

/*
 *  Voice per character. A speaker is told apart by NPC number (stable for a
 *  save and a mod) or by the name shown. The voice comes from, in order:
 *  the cast file (<PATCH>/tts_names.txt), the Avatar's own words (the narrator's voice unless cast), silence for (by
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
	bool        avatar   = false;    // The Avatar: the narrator's voice unless the cast file names one.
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

/*
 *  The Avatar's answer (Speech_kind::avatar): the voice of avatar_voice_id when one is set, else the best other
 *  voice of the Avatar's gender, else the narrator's (voice_used) at a higher or lower pitch. Every other
 *  kind gets voice_used.
 */
Speech_voice_choice Speech_voice_for(
		Speech_kind kind, const std::vector<Speech_voice>& voices, const std::string& language, const std::string& voice_used,
		const std::string& avatar_voice_id, bool avatar_female);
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
struct Speech_ssml_pacing {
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
		const std::string& structured, const Speech_text::Pronounce* pronounce, const Speech_ssml_pacing& pacing,
		const std::string& language);
#endif
