/* make_ogg: encodes a mono 16-bit WAV written by gen_wav (canonical 44-byte header) to Ogg Vorbis,
 * adding Vorbis comments given as KEY=VALUE arguments. Test-fixture tool only; never shipped.
 *   make_ogg in.wav out.ogg [KEY=VALUE ...] */
#include <stdio.h>
#include <stdlib.h>
#include <vorbis/vorbisenc.h>

static unsigned le32(const unsigned char *b) { return b[0] | b[1] << 8 | b[2] << 16 | (unsigned)b[3] << 24; }

static void write_page(FILE *out, const ogg_page *og) {
    fwrite(og->header, 1, (size_t)og->header_len, out);
    fwrite(og->body, 1, (size_t)og->body_len, out);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: make_ogg in.wav out.ogg [KEY=VALUE ...]\n"); return 2; }
    FILE *in = fopen(argv[1], "rb");
    if (!in) { perror(argv[1]); return 1; }
    unsigned char hdr[44];
    if (fread(hdr, 1, 44, in) != 44) { fprintf(stderr, "short header\n"); return 1; }
    unsigned rate = le32(hdr + 24), frames = le32(hdr + 40) / 2;
    FILE *out = fopen(argv[2], "wb");
    if (!out) { perror(argv[2]); return 1; }

    vorbis_info vi;
    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, 1, (long)rate, 0.2f) != 0) { fprintf(stderr, "encoder init failed\n"); return 1; }
    vorbis_comment vc;
    vorbis_comment_init(&vc);
    for (int i = 3; i < argc; ++i) vorbis_comment_add(&vc, argv[i]);

    vorbis_dsp_state vd;
    vorbis_block vb;
    ogg_stream_state os;
    ogg_page og;
    ogg_packet h, hc, hcode, op;
    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);
    ogg_stream_init(&os, 20261213);
    vorbis_analysis_headerout(&vd, &vc, &h, &hc, &hcode);
    ogg_stream_packetin(&os, &h);
    ogg_stream_packetin(&os, &hc);
    ogg_stream_packetin(&os, &hcode);
    while (ogg_stream_flush(&os, &og)) write_page(out, &og);

    unsigned done = 0;
    int eos = 0;
    while (!eos) {
        unsigned n = frames - done > 1024 ? 1024 : frames - done;
        if (n == 0) {
            vorbis_analysis_wrote(&vd, 0);
        } else {
            float **buf = vorbis_analysis_buffer(&vd, (int)n);
            for (unsigned i = 0; i < n; ++i) {
                unsigned char b[2];
                if (fread(b, 1, 2, in) != 2) b[0] = b[1] = 0;
                buf[0][i] = (float)(short)(b[0] | b[1] << 8) / 32768.0f;
            }
            vorbis_analysis_wrote(&vd, (int)n);
            done += n;
        }
        while (vorbis_analysis_blockout(&vd, &vb) == 1) {
            vorbis_analysis(&vb, NULL);
            vorbis_bitrate_addblock(&vb);
            while (vorbis_bitrate_flushpacket(&vd, &op)) {
                ogg_stream_packetin(&os, &op);
                while (!eos && ogg_stream_pageout(&os, &og)) {
                    write_page(out, &og);
                    if (ogg_page_eos(&og)) eos = 1;
                }
            }
        }
    }
    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);
    fclose(out);
    fclose(in);
    return 0;
}
