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
/*
 *  tone_pack: writes one Ogg Vorbis clip of a sine tone, mono, 22050 Hz, for the voice clip scenario
 *  (tests/sir/clip_pack_test.sh). A test tool only, built by the scenario in its own folder. Not speech.
 *    tone_pack OUT.ogg FREQ_HZ MILLISECONDS
 */
#include <vorbis/vorbisenc.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

int main(int argc, char** argv) {
	if (argc != 4) {
		std::fprintf(stderr, "usage: tone_pack OUT.ogg FREQ_HZ MILLISECONDS\n");
		return 2;
	}
	const double freq   = std::atof(argv[2]);
	const long   rate   = 22050;
	const long   frames = long(std::atof(argv[3]) * rate / 1000.0);
	std::FILE*   out    = std::fopen(argv[1], "wb");
	if (!out) {
		return 1;
	}
	vorbis_info vi;
	vorbis_info_init(&vi);
	if (vorbis_encode_init_vbr(&vi, 1, rate, 0.4f) != 0) {
		return 1;
	}
	vorbis_comment vc;
	vorbis_comment_init(&vc);
	vorbis_dsp_state vd;
	vorbis_block     vb;
	vorbis_analysis_init(&vd, &vi);
	vorbis_block_init(&vd, &vb);
	ogg_stream_state os;
	ogg_stream_init(&os, 1);
	ogg_packet h1, h2, h3;
	vorbis_analysis_headerout(&vd, &vc, &h1, &h2, &h3);
	ogg_stream_packetin(&os, &h1);
	ogg_stream_packetin(&os, &h2);
	ogg_stream_packetin(&os, &h3);
	ogg_page og;
	auto     flush_pages = [&](bool force) {
        while ((force ? ogg_stream_flush(&os, &og) : ogg_stream_pageout(&os, &og)) != 0) {
            std::fwrite(og.header, 1, size_t(og.header_len), out);
            std::fwrite(og.body, 1, size_t(og.body_len), out);
        }
	};
	flush_pages(true);
	long done = 0;
	while (done <= frames) {
		const long n = std::min(1024L, frames - done);
		if (n > 0) {
			float** buf = vorbis_analysis_buffer(&vd, int(n));
			for (long i = 0; i < n; i++) {
				buf[0][i] = float(0.3 * std::sin(2.0 * 3.14159265358979 * freq * double(done + i) / double(rate)));
			}
			vorbis_analysis_wrote(&vd, int(n));
		} else {
			vorbis_analysis_wrote(&vd, 0);    // End of the data.
		}
		while (vorbis_analysis_blockout(&vd, &vb) == 1) {
			vorbis_analysis(&vb, nullptr);
			vorbis_bitrate_addblock(&vb);
			ogg_packet op;
			while (vorbis_bitrate_flushpacket(&vd, &op)) {
				ogg_stream_packetin(&os, &op);
				flush_pages(false);
			}
		}
		if (n <= 0) {
			break;
		}
		done += n;
	}
	flush_pages(true);
	ogg_stream_clear(&os);
	vorbis_block_clear(&vb);
	vorbis_dsp_clear(&vd);
	vorbis_comment_clear(&vc);
	vorbis_info_clear(&vi);
	std::fclose(out);
	return 0;
}
