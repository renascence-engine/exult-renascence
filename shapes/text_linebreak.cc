/*
 *  Copyright (C) 2026  The Exult Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */
#include "text_linebreak.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace Line_breaker {
	namespace {
		// Same order as CLASSES in tools/sir/gen_linebreak.py.
		enum Cls : uint8_t {
			lb_BK,
			lb_CR,
			lb_LF,
			lb_NL,
			lb_SP,
			lb_ZW,
			lb_ZWJ,
			lb_CM,
			lb_WJ,
			lb_GL,
			lb_OP,
			lb_CL,
			lb_CP,
			lb_QU,
			lb_EX,
			lb_IS,
			lb_SY,
			lb_NU,
			lb_AL,
			lb_ID,
			lb_NS,
			lb_BA,
			lb_BB,
			lb_B2,
			lb_HY,
			lb_HH,
			lb_IN,
			lb_PR,
			lb_PO,
			lb_HL,
			lb_CB,
			lb_JL,
			lb_JV,
			lb_JT,
			lb_H2,
			lb_H3,
			lb_AI,
			lb_CJ
		};

		constexpr uint16_t flag_east_asian = 0x40;
		constexpr uint16_t flag_pi         = 0x80;
		constexpr uint16_t flag_pf         = 0x100;

		struct Row {
			char32_t first;
			char32_t last;
			uint16_t packed;
		};

		// Generated: first, last, class | flags, sorted, no overlaps. Code points not listed are AL.
		constexpr Row table[] = {
#include "text_linebreak_data.inc"
		};

		struct Props {
			Cls  cls;
			bool east_asian;
			bool pi;
			bool pf;
		};

		Props lookup(char32_t cp, const Break_rules& rules) {
			Props      result{lb_AL, false, false, false};
			const auto it = std::upper_bound(std::begin(table), std::end(table), cp, [](char32_t value, const Row& row) {
				return value < row.first;
			});
			if (it != std::begin(table) && cp <= std::prev(it)->last) {
				const uint16_t packed = std::prev(it)->packed;
				result.cls            = static_cast<Cls>(packed & 0x3F);
				result.east_asian     = (packed & flag_east_asian) != 0;
				result.pi             = (packed & flag_pi) != 0;
				result.pf             = (packed & flag_pf) != 0;
			}
			if (result.cls == lb_AI) {
				result.cls = rules.ai_ideographic ? lb_ID : lb_AL;
			} else if (result.cls == lb_CJ) {
				result.cls = rules.cj_strict ? lb_NS : lb_ID;
			}
			return result;
		}

		bool in(Cls c, std::initializer_list<Cls> set) {
			return std::find(set.begin(), set.end(), c) != set.end();
		}

		// One run of text with the combining mark sequences of LB9 and LB10 folded into their base characters.
		class Run {
			const char32_t*    text;
			size_t             n;
			std::vector<Cls>   raw;         // Class of each code point as found.
			std::vector<Props> props;       // Effective properties of each cluster base (LB9, LB10); undefined for marks.
			std::vector<bool>  absorbed;    // Mark folded into the base before it (LB9).
			std::vector<long>  base;        // Index of the cluster base at or before each position.
		public:
			Run(const char32_t* t, size_t count, const Break_rules& rules)
					: text(t), n(count), raw(count), props(count), absorbed(count, false), base(count) {
				for (size_t i = 0; i < n; ++i) {
					props[i] = lookup(text[i], rules);
					raw[i]   = props[i].cls;
					base[i]  = static_cast<long>(i);
					if (raw[i] == lb_CM || raw[i] == lb_ZWJ) {
						if (i > 0 && !in(props[static_cast<size_t>(base[i - 1])].cls, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW})) {
							absorbed[i] = true;    // LB9: X (CM | ZWJ)* is X.
							base[i]     = base[i - 1];
						} else {
							props[i] = Props{lb_AL, false, false, false};    // LB10: a stray mark is a letter.
						}
					}
				}
			}

			Cls cls(long i) const {
				return props[static_cast<size_t>(i)].cls;
			}

			const Props& at(long i) const {
				return props[static_cast<size_t>(i)];
			}

			// Base of the cluster before cluster base i, or -1.
			long prev_base(long i) const {
				return i > 0 ? base[static_cast<size_t>(i - 1)] : -1;
			}

			// Next cluster base after position i, or -1 at the end of the text.
			long next_base(long i) const {
				size_t t = static_cast<size_t>(i) + 1;
				while (t < n && absorbed[t]) {
					++t;
				}
				return t < n ? static_cast<long>(t) : -1;
			}

			// Base of the last character at or before k that is not a space, or -1.
			long skip_spaces(long k) const {
				long m = k;
				while (m >= 0 && raw[static_cast<size_t>(m)] == lb_SP) {
					--m;
				}
				return m >= 0 ? base[static_cast<size_t>(m)] : -1;
			}

			// NU (SY | IS)* ending at cluster base e.
			bool numeric_prefix(long e) const {
				while (e >= 0 && in(cls(e), {lb_SY, lb_IS})) {
					e = prev_base(e);
				}
				return e >= 0 && cls(e) == lb_NU;
			}

			Break after(size_t k) const;
		};

		Break Run::after(size_t kk) const {
			const long k = static_cast<long>(kk);
			if (kk + 1 >= n) {
				return mandatory;    // LB3.
			}
			const long j  = k + 1;
			const Cls  rk = raw[kk];
			const Cls  rj = raw[static_cast<size_t>(j)];
			// LB4, LB5, LB6, LB7: hard breaks and spaces.
			if (rk == lb_BK || rk == lb_LF || rk == lb_NL) {
				return mandatory;
			}
			if (rk == lb_CR) {
				return rj == lb_LF ? no_break : mandatory;
			}
			if (in(rj, {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW})) {
				return no_break;
			}
			// LB8: break after a zero width space, even through spaces.
			{
				long m = k;
				while (m >= 0 && raw[static_cast<size_t>(m)] == lb_SP) {
					--m;
				}
				if (m >= 0 && raw[static_cast<size_t>(m)] == lb_ZW) {
					return allowed;
				}
			}
			if (rk == lb_ZWJ) {    // LB8a.
				return no_break;
			}
			if (absorbed[static_cast<size_t>(j)]) {    // LB9.
				return no_break;
			}
			const long   p  = base[kk];
			const Cls    cp = cls(p);
			const Cls    cj = cls(j);
			const Props& pp = at(p);
			const Props& pj = at(j);
			const long   pb = prev_base(p);    // The character before p, for the rules that look two back.
			// LB11, LB12, LB12a.
			if (cj == lb_WJ || cp == lb_WJ || cp == lb_GL) {
				return no_break;
			}
			if (cj == lb_GL && !in(cp, {lb_SP, lb_HY, lb_HH})) {
				return no_break;
			}
			// LB13, LB14.
			if (in(cj, {lb_CL, lb_CP, lb_EX, lb_SY})) {
				return no_break;
			}
			const long q = skip_spaces(k);    // Base before any run of spaces.
			if (q >= 0 && cls(q) == lb_OP) {
				return no_break;
			}
			// LB15a: unresolved initial quote at the start, after a space or opener.
			if (q >= 0 && cls(q) == lb_QU && at(q).pi) {
				const long before = prev_base(q);
				if (before < 0 || in(cls(before), {lb_BK, lb_CR, lb_LF, lb_NL, lb_OP, lb_QU, lb_GL, lb_SP, lb_ZW})) {
					return no_break;
				}
			}
			// LB15b: unresolved final quote before a space, closer or the end.
			if (cj == lb_QU && pj.pf) {
				const long after = next_base(j);
				if (after < 0
					|| in(cls(after),
						  {lb_SP, lb_GL, lb_WJ, lb_CL, lb_QU, lb_CP, lb_EX, lb_IS, lb_SY, lb_BK, lb_CR, lb_LF, lb_NL, lb_ZW})) {
					return no_break;
				}
			}
			// LB15c, LB15d: a decimal mark after a space starts a number; otherwise it sticks to what is before.
			if (cj == lb_IS) {
				if (rk == lb_SP) {
					const long after = next_base(j);
					if (after >= 0 && cls(after) == lb_NU) {
						return allowed;
					}
				}
				return no_break;
			}
			// LB16, LB17.
			if (q >= 0 && in(cls(q), {lb_CL, lb_CP}) && cj == lb_NS) {
				return no_break;
			}
			if (q >= 0 && cls(q) == lb_B2 && cj == lb_B2) {
				return no_break;
			}
			// LB18.
			if (rk == lb_SP) {
				return allowed;
			}
			// LB19, LB19a: quotation marks.
			if (cj == lb_QU && !pj.pi) {
				return no_break;
			}
			if (cp == lb_QU && !pp.pf) {
				return no_break;
			}
			if (cj == lb_QU) {
				const long after = next_base(j);
				if (!pp.east_asian || after < 0 || !at(after).east_asian) {
					return no_break;
				}
			}
			if (cp == lb_QU && (!pj.east_asian || pb < 0 || !at(pb).east_asian)) {
				return no_break;
			}
			// LB20, LB20a.
			if (cj == lb_CB || cp == lb_CB) {
				return allowed;
			}
			if (in(cp, {lb_HY, lb_HH}) && in(cj, {lb_AL, lb_HL})
				&& (pb < 0 || in(cls(pb), {lb_BK, lb_CR, lb_LF, lb_NL, lb_SP, lb_ZW, lb_CB, lb_GL}))) {
				return no_break;
			}
			// LB21, LB21a, LB21b, LB22.
			if (in(cj, {lb_BA, lb_HH, lb_HY, lb_NS}) || cp == lb_BB) {
				return no_break;
			}
			if (in(cp, {lb_HY, lb_HH}) && pb >= 0 && cls(pb) == lb_HL && cj != lb_HL) {
				return no_break;
			}
			if (cp == lb_SY && cj == lb_HL) {
				return no_break;
			}
			if (cj == lb_IN) {
				return no_break;
			}
			// LB23, LB23a, LB24.
			if ((in(cp, {lb_AL, lb_HL}) && cj == lb_NU) || (cp == lb_NU && in(cj, {lb_AL, lb_HL}))) {
				return no_break;
			}
			if ((cp == lb_PR && cj == lb_ID) || (cp == lb_ID && cj == lb_PO)) {
				return no_break;
			}
			if ((in(cp, {lb_PR, lb_PO}) && in(cj, {lb_AL, lb_HL})) || (in(cp, {lb_AL, lb_HL}) && in(cj, {lb_PR, lb_PO}))) {
				return no_break;
			}
			// LB25: numbers.
			if (in(cj, {lb_PO, lb_PR})) {
				if (in(cp, {lb_CL, lb_CP}) && numeric_prefix(pb)) {
					return no_break;
				}
				if (numeric_prefix(p)) {
					return no_break;
				}
			}
			if (in(cp, {lb_PO, lb_PR}) && cj == lb_OP) {
				const long n1 = next_base(j);
				if (n1 >= 0 && cls(n1) == lb_NU) {
					return no_break;
				}
				if (n1 >= 0 && cls(n1) == lb_IS) {
					const long n2 = next_base(n1);
					if (n2 >= 0 && cls(n2) == lb_NU) {
						return no_break;
					}
				}
			}
			if (cj == lb_NU && (in(cp, {lb_PO, lb_PR, lb_HY, lb_IS}) || numeric_prefix(p))) {
				return no_break;
			}
			// LB26, LB27: Korean syllable blocks.
			if ((cp == lb_JL && in(cj, {lb_JL, lb_JV, lb_H2, lb_H3})) || (in(cp, {lb_JV, lb_H2}) && in(cj, {lb_JV, lb_JT}))
				|| (in(cp, {lb_JT, lb_H3}) && cj == lb_JT)) {
				return no_break;
			}
			if ((in(cp, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3}) && cj == lb_PO)
				|| (cp == lb_PR && in(cj, {lb_JL, lb_JV, lb_JT, lb_H2, lb_H3}))) {
				return no_break;
			}
			// LB28, LB29, LB30.
			if (in(cp, {lb_AL, lb_HL}) && in(cj, {lb_AL, lb_HL})) {
				return no_break;
			}
			if (cp == lb_IS && in(cj, {lb_AL, lb_HL})) {
				return no_break;
			}
			if (in(cp, {lb_AL, lb_HL, lb_NU}) && cj == lb_OP && !pj.east_asian) {
				return no_break;
			}
			if (cp == lb_CP && !pp.east_asian && in(cj, {lb_AL, lb_HL, lb_NU})) {
				return no_break;
			}
			return allowed;    // LB31.
		}
	}    // namespace

	std::vector<Break> find(const char32_t* text, size_t n, const Break_rules& rules) {
		std::vector<Break> result;
		if (n == 0) {
			return result;
		}
		const Run run(text, n, rules);
		result.reserve(n);
		for (size_t i = 0; i < n; ++i) {
			result.push_back(run.after(i));
		}
		return result;
	}
}    // namespace Line_breaker
