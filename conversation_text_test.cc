/*
 *  Tests for Collapse_linebreak_indent(): retail Serpent Isle and Black Gate
 *  conversation text with CR/LF plus tabs inside a sentence.
 *
 *  Collapsed text equals the one-space text, so Font::paint_text_box lays it
 *  out like the one-space text: 1 line at 400 px, 2 lines at 300 px.
 *  Without the collapse the Caladin string is 2 lines at both widths.
 */
#include "conversation.h"

#include <cstdio>
#include <string>
static int failures = 0;

static void Check(const char* name, const std::string& in, const std::string& want) {
	std::string got = in;
	Collapse_linebreak_indent(got);
	if (got != want) {
		std::printf("FAIL %s: got [%s]\n", name, got.c_str());
		++failures;
	}
}

int main() try {
	// Retail strings with a CR/LF + indent run (first = reported, from fn 0x43F Caladin).
	struct Row {
		const char* name;
		const char* in;
		const char* want;
	};

	// clang-format off
	const Row rows[] = {
		{"caladin",
		 "We found evidence among the Goblins. Documents signed by\r\n\t\t\t\t\t\t\tthe traitor!",
		 "We found evidence among the Goblins. Documents signed by the traitor!"},
		{"draxinar",
		 "That is one of the worst nicknames I have ever\r\n\t\t\t\t\t\theard!",
		 "That is one of the worst nicknames I have ever heard!"},
		{"julia1",
		 "She doth refer to Lord\r\n\t\t\t\t\t\t\t\t\t\tBritish!",
		 "She doth refer to Lord British!"},
		{"julia2",
		 "She doth refer to Lord\r\n\t\t\t\t\t\t\t\t\t\t\tBritish!",
		 "She doth refer to Lord British!"},
		{"julia3",
		 "She doth refer to\r\n\t\t\t\t\t\t\t\t\t\t\t\tLord British!",
		 "She doth refer to Lord British!"},
		{"julia4",
		 "But what is improper about\r\n\t\t\t\t\t\t\t\t\thonesty?",
		 "But what is improper about honesty?"},
		{"topo1",
		 "Don't be so boastful. Thou art making a\r\n\t\t\t\t\t\tfool of thyself!",
		 "Don't be so boastful. Thou art making a fool of thyself!"},
		{"topo2",
		 "They'll want it back. Monitorians revere\r\n\t\t\t\t\t\ttheir dead.",
		 "They'll want it back. Monitorians revere their dead."},
		{"topo3",
		 "But we don't have it with\r\n\t\t\t\t\t\t\t\tus...",
		 "But we don't have it with us..."},
		{"topo4",
		 "Thou art a braggart. Thou art trying my\r\n\t\t\t\t\t\tpatience!",
		 "Thou art a braggart. Thou art trying my patience!"},
		{"shop",
		 "A shopkeeper? Surely thou art jesting?\r\n\t\t\t\t\t\t The Avatar is embarked on a Quest!",
		 "A shopkeeper? Surely thou art jesting? The Avatar is embarked on a Quest!"},
		{"debug",
		 "improperly maintained - see\r\n\t\t~PartyUtters function",
		 "improperly maintained - see ~PartyUtters function"},
		{"bg-flowers",
		 "I realize there are already \r\n\t\t\t\t\t\tvery beautiful flowers here, \r\n\t\t\t\t\t\tbut there can never be enough \r\n\t\t\t\t\t\tto demonstrate how much she is \r\n\t\t\t\t\t\tmissed.",
		 "I realize there are already  very beautiful flowers here,  but there can never be enough  to demonstrate how much she is  missed."},
		{"bg-creature",
		 "Why, by the stars, I believe it \r\n\t\t\t\tis a creature!",
		 "Why, by the stars, I believe it  is a creature!"},
	};
	// clang-format on
	for (const Row& r : rows) {
		Check(r.name, r.in, r.want);
	}
	// Breaks that are not followed by a blank stay.
	Check("bare-lf", "one\ntwo", "one\ntwo");
	Check("bare-crlf", "one\r\ntwo", "one\r\ntwo");
	Check("trailing-lf", "one\n", "one\n");
	Check("no-break", "plain text\twith a tab", "plain text\twith a tab");
	Check("empty", "", "");
	// A blank-led line after a collapsed run still breaks at the next bare LF.
	Check("two-lines", "a\r\n\tb\nc", "a b\nc");
	if (failures) {
		std::printf("%d failure(s)\n", failures);
		return 1;
	}
	std::printf("conversation_text_test: all passed\n");
	return 0;
} catch (...) {
	std::printf("conversation_text_test: unexpected exception\n");
	return 2;
}
