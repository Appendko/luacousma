/* gen_wav: writes 16-bit mono PCM WAV test fixtures.
 *   gen_wav ramp <out.wav> <rate> <frames>        sample i = (i % 30000) + 1
 *   gen_wav tone <out.wav> <rate> <frames> <hz>   sine, amplitude 0.5
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put16(FILE *f, unsigned v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }
static void put32(FILE *f, unsigned v) { put16(f, v & 0xFFFF); put16(f, v >> 16); }

int main(int argc, char **argv) {
    if (argc < 5) { fprintf(stderr, "usage: gen_wav ramp|tone out.wav rate frames [hz]\n"); return 2; }
    const char *mode = argv[1];
    unsigned rate = (unsigned)atoi(argv[3]), frames = (unsigned)atoi(argv[4]);
    double hz = argc > 5 ? atof(argv[5]) : 440.0;
    FILE *f = fopen(argv[2], "wb");
    if (!f) { perror(argv[2]); return 1; }
    fwrite("RIFF", 1, 4, f); put32(f, 36 + frames * 2); fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16); put16(f, 1); put16(f, 1); put32(f, rate); put32(f, rate * 2); put16(f, 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, frames * 2);
    for (unsigned i = 0; i < frames; ++i) {
        int s = strcmp(mode, "ramp") == 0
            ? (int)(i % 30000u) + 1
            : (int)lround(16383.0 * sin(2.0 * 3.14159265358979323846 * hz * i / rate));
        put16(f, (unsigned)(s & 0xFFFF));
    }
    fclose(f);
    return 0;
}
