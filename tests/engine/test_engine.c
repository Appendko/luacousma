#include "lcm_engine.h"
#include "lcm_util.h"
#include "tinytest.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

static char P[1024];
static const char *fx(const char *dir, const char *name) { snprintf(P, sizeof P, "%s/%s", dir, name); return P; }

static float buf[2 * 96000];
static long idx_buf[96000];

/* Reads n frames (n <= 96000) from the nodevice engine, in 480-frame chunks with 1 ms pauses so the
 * stream job thread can decode; converts the left channel of the ramp fixture back to source frame
 * indices (value*32768 - 1, -1 for silence). */
static void read_idx(uint64_t n) {
    uint64_t got = 0;
    while (got < n) {
        uint64_t want = n - got > 480 ? 480 : n - got, r = 0;
        lcm_engine_read(buf + 2 * got, want, &r);
        got += r;
        lcm_sleep_ms(1);
    }
    for (uint64_t i = 0; i < n; ++i) idx_buf[i] = lroundf(buf[2 * i] * 32768.0f) - 1;
}

/* Skips up to 2 leading silent frames, then checks `count` frames follow the ramp from `start`,
 * wrapping from loop_e-1 back to loop_s (loop_e < 0: no wrap). Returns index after, or -1. */
static long seq(uint64_t n, uint64_t count, long start, long loop_s, long loop_e) {
    uint64_t i = 0;
    while (i < n && i < 2 && idx_buf[i] < 0) ++i;
    long expect = start;
    for (uint64_t k = 0; k < count; ++k, ++i) {
        if (i >= n || idx_buf[i] != expect) {
            fprintf(stderr, "  frame %llu: got %ld expected %ld\n", (unsigned long long)i, i < n ? idx_buf[i] : -999, expect);
            return -1;
        }
        if (++expect == loop_e) expect = loop_s;
    }
    return (long)i;
}

/* For a ramp file at `rate` played on the 48 kHz engine (miniaudio's linear resampler, no low-pass):
 * output frame n sits at source position q = n*rate/48000 - 1 (the resampler starts from one zero
 * history frame) and equals the linear interpolation of ramp samples floor(q) and its successor,
 * where the successor of loop_e-1 is loop_s (loop_e < 0: no loop). Returns the number of the n
 * frames (from the first with q >= 0) that differ by more than 0.02 of one ramp step. */
static long interp_bad(uint64_t n, uint32_t rate, long loop_s, long loop_e) {
    double step = (double)rate / 48000.0;
    uint64_t i = (uint64_t)ceil(1.0 / step - 1e-12);
    long a = 0, bad = 0;
    double frac = (double)i * step - 1.0;
    while (frac >= 1.0) { frac -= 1.0; ++a; }
    for (; i < n; ++i) {
        long nx = a + 1 == loop_e ? loop_s : a + 1;
        double want = (1.0 - frac) * (a + 1) + frac * (nx + 1), got = buf[2 * i] * 32768.0;
        if (fabs(got - want) > 0.02) {
            if (bad < 3) fprintf(stderr, "  frame %llu: got %.3f expected %.3f (source %ld+%.3f)\n", (unsigned long long)i, got, want, a, frac);
            ++bad;
        }
        frac += step;
        while (frac >= 1.0) { frac -= 1.0; a = a + 1 == loop_e ? loop_s : a + 1; }
    }
    return bad;
}

static lcm_play_opts opts(int loop) { lcm_play_opts o; memset(&o, 0, sizeof o); o.loop = loop; o.volume = 1.0f; return o; }

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures";
    char err[LCM_ERRSZ], warn[LCM_ERRSZ];
    lcm_handle h, h2, h3, h4;
    lcm_play_opts o = opts(0);
    lcm_open_opts oo;
    uint64_t ls, le;
    double sec, p1;
    float vol;
    memset(&oo, 0, sizeof oo);

    /* engine not open */
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "not open"));

    /* open: hard cap validation, refcount, first opener's settings win */
    oo.backend = LCM_BACKEND_NODEVICE; oo.sample_rate = 48000; oo.max_sounds = 70000;
    CHECK(lcm_engine_acquire(&oo, err, sizeof err) == -1 && strstr(err, "max_sounds"));
    CHECK(lcm_engine_refcount() == 0);
    oo.max_sounds = 3;
    CHECK(lcm_engine_acquire(&oo, err, sizeof err) == 0);
    CHECK(lcm_engine_refcount() == 1 && lcm_engine_max_sounds() == 3 && lcm_engine_sample_rate() == 48000);
    CHECK(lcm_engine_channels() == 2);
    CHECK(lcm_engine_acquire(NULL, err, sizeof err) == 0 && lcm_engine_refcount() == 2 && lcm_engine_max_sounds() == 3);
    lcm_engine_release();
    CHECK(lcm_engine_refcount() == 1);

    /* 1. one-shot: the ramp plays once (frame-exact), then the sound ends and is reaped */
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0 && warn[0] == 0);
    CHECK(lcm_get_state(h) == LCM_PLAYING);
    CHECK(lcm_get_length(h, &sec) && fabs(sec - 20000.0 / 48000.0) < 1e-9);
    CHECK(!lcm_get_loop_points(h, &ls, &le));
    read_idx(24000);
    {
        long nx = seq(24000, 19999, 0, 0, -1);   /* final frame may be dropped by miniaudio */
        CHECK(nx > 0);
        int tail_ok = 1;
        for (long i = nx + 1; nx > 0 && i < 24000; ++i) if (idx_buf[i] != -1) tail_ok = 0;
        CHECK(tail_ok);
    }
    CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_live_count() == 0);
    CHECK(!lcm_get_position(h, &sec) && !lcm_get_length(h, &sec));

    /* 2. loop points from arguments are frame-exact */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 1000; o.has_loop_end = 1; o.loop_end = 5000;
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 1000 && le == 5000);
    read_idx(40000);
    CHECK(seq(40000, 39000, 0, 1000, 5000) > 0);
    lcm_stop(h);
    CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_live_count() == 0);

    /* 3. loop without points loops the whole file */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 0 && le == 20000);
    read_idx(45000);
    CHECK(seq(45000, 44000, 0, 0, 20000) > 0);
    lcm_stop(h);

    /* 4. invalid loop arguments are errors and leak nothing */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 5000; o.has_loop_end = 1; o.loop_end = 1000;
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "invalid loop points"));
    o = opts(1); o.has_loop_end = 1; o.loop_end = 30000;
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "invalid loop points"));
    CHECK(lcm_live_count() == 0);

    /* 5. pause holds position and outputs silence; resume continues where it stopped */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    read_idx(2000);
    lcm_pause(h);
    CHECK(lcm_get_state(h) == LCM_PAUSED);
    CHECK(lcm_get_position(h, &p1));
    read_idx(1000);
    {
        int silent = 1;
        for (int i = 0; i < 1000; ++i) if (idx_buf[i] != -1) silent = 0;
        CHECK(silent);
    }
    CHECK(lcm_get_position(h, &sec) && sec == p1);
    lcm_resume(h);
    CHECK(lcm_get_state(h) == LCM_PLAYING);
    read_idx(1000);
    {
        int f = 0;
        while (f < 1000 && idx_buf[f] < 0) ++f;
        CHECK(f < 3 && labs(idx_buf[f] - 2000) <= 4);
        CHECK(idx_buf[999] - idx_buf[f] == 999 - f);
    }
    lcm_stop(h);

    /* 6. per-sound volume scales output; values are clamped to [0, 4] */
    o = opts(0); o.volume = 0.5f;
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    read_idx(1000);
    {
        float peak = 0;
        for (int i = 0; i < 1000; ++i) if (buf[2 * i] > peak) peak = buf[2 * i];
        CHECK(peak * 32768.0f > 0.5f * 995.0f && peak * 32768.0f < 0.5f * 1002.0f);
    }
    CHECK(lcm_set_volume(h, 9.0f) && lcm_get_volume(h, &vol) && vol == 4.0f);
    CHECK(lcm_set_volume(h, -1.0f) && lcm_get_volume(h, &vol) && vol == 0.0f);
    lcm_stop(h);

    /* 7. stale handles stay stopped after their slot is reused */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    lcm_stop(h);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h2, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(h2.slot == h.slot && h2.gen != h.gen);
    CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_get_state(h2) == LCM_PLAYING);
    CHECK(!lcm_set_volume(h, 0.1f) && !lcm_get_position(h, &sec));
    lcm_stop(h);   /* no effect on h2 */
    CHECK(lcm_get_state(h2) == LCM_PLAYING);
    lcm_stop(h2);

    /* 8. max_sounds is a hard cap on simultaneously live sounds */
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h2, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h3, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h4, err, sizeof err, warn, sizeof warn) == -1
          && strstr(err, "too many sounds (max_sounds = 3)"));
    lcm_stop(h2);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h4, err, sizeof err, warn, sizeof warn) == 0);
    lcm_stop_owner(NULL);
    CHECK(lcm_live_count() == 0);

    /* 9. owners: stop_owner only affects that owner's sounds */
    {
        static int ownerA, ownerB;
        o = opts(1); o.owner = &ownerA;
        CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
        CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h2, err, sizeof err, warn, sizeof warn) == 0);
        o.owner = &ownerB;
        CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h3, err, sizeof err, warn, sizeof warn) == 0);
        lcm_stop_owner(&ownerA);
        CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_get_state(h2) == LCM_STOPPED && lcm_get_state(h3) == LCM_PLAYING);
        CHECK(lcm_live_count() == 1);
        lcm_stop_owner(&ownerB);
    }

    /* 10. OGG: loop points from tags, real decoded audio, length from the probe */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "tagged_start_len.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0 && warn[0] == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 22050 && le == 66150);
    CHECK(lcm_get_length(h, &sec) && fabs(sec - 2.0) < 1e-9);
    read_idx(4800);
    {
        float peak = 0;
        for (int i = 0; i < 4800; ++i) if (fabsf(buf[2 * i]) > peak) peak = fabsf(buf[2 * i]);
        CHECK(peak > 0.3f);
    }
    lcm_stop(h);

    /* 11. an argument overrides only its own field */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 100;
    CHECK(lcm_play(fx(dir, "tagged_start_len.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 100 && le == 66150);
    lcm_stop(h);

    /* 12. out-of-range tags: warning + whole-file loop */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "tagged_out_of_range.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(strstr(warn, "ignored loop tags") != NULL);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 0 && le == 88200);
    lcm_stop(h);

    /* 13. malformed tag: warning + whole-file loop */
    CHECK(lcm_play(fx(dir, "tagged_bad.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(strstr(warn, "LOOPSTART") != NULL);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 0 && le == 88200);
    lcm_stop(h);

    /* 13b. malformed LOOPSTART with a valid LOOPEND: the tags are ignored as a whole (whole-file loop) */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "tagged_bad_start_valid_end.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(strstr(warn, "LOOPSTART") != NULL);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 0 && le == 88200);
    lcm_stop(h);
    /* ... and with both loop arguments given, the tag warning (which claims whole-file looping) is not emitted */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 100; o.has_loop_end = 1; o.loop_end = 2000;
    CHECK(lcm_play(fx(dir, "tagged_bad_start_valid_end.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(warn[0] == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 100 && le == 2000);
    lcm_stop(h);

    /* 13c. pausing in the window where miniaudio has reached the end but the end callback has not fired
     * yet must not leave a PAUSED zombie that replays from frame 0 on resume */
    o = opts(0);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    read_idx(1000);
    CHECK(lcm_engine_mark_at_end(h) == 0);
    lcm_pause(h);
    CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_live_count() == 0);
    lcm_resume(h);
    CHECK(lcm_get_state(h) == LCM_STOPPED && lcm_live_count() == 0);

    /* 14. tags do not imply looping */
    o = opts(0);
    CHECK(lcm_play(fx(dir, "tagged_start_len.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(!lcm_get_loop_points(h, &ls, &le));
    lcm_stop(h);

    /* 14b. 44.1 kHz files on the 48 kHz engine: length, loop points and position are in the FILE's frames */
    o = opts(0);
    CHECK(lcm_play(fx(dir, "untagged.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_length(h, &sec) && fabs(sec - 2.0) < 1e-9);   /* 88200 frames at 44100 Hz */
    lcm_stop(h);
    CHECK(lcm_play(fx(dir, "ramp_44k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_length(h, &sec) && fabs(sec - 20000.0 / 44100.0) < 1e-9);
    read_idx(24000);
    CHECK(interp_bad(21000, 44100, 0, -1) == 0);                 /* one-shot plays every file frame */
    CHECK(lcm_get_state(h) == LCM_STOPPED);
    /* loop_end is checked against the file's 20000 frames, not the 21769 engine-rate frames */
    o = opts(1); o.has_loop_end = 1; o.loop_end = 20001;
    CHECK(lcm_play(fx(dir, "ramp_44k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "invalid loop points"));
    /* loop inside the file, frame-exact in file frames */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 12345; o.has_loop_end = 1; o.loop_end = 17777;
    CHECK(lcm_play(fx(dir, "ramp_44k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 12345 && le == 17777);
    read_idx(60000);
    CHECK(interp_bad(60000, 44100, 12345, 17777) == 0);
    lcm_stop(h);
    /* loop_start > 0 with loop_end at end of file (the common LOOPSTART/LOOPLENGTH-to-EOF case) */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 5000;
    CHECK(lcm_play(fx(dir, "ramp_44k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(lcm_get_loop_points(h, &ls, &le) && ls == 5000 && le == 20000);
    read_idx(90000);
    CHECK(interp_bad(90000, 44100, 5000, 20000) == 0);
    lcm_stop(h);
    /* position is file frames / file rate: 48000 output frames = 1 s = 44100 file frames */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "ramp_44k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    read_idx(48000);
    lcm_pause(h);
    CHECK(lcm_get_position(h, &sec) && fabs(sec - (44100.0 - 2.0 * 20000.0) / 44100.0) < 0.02);
    lcm_stop(h);

    /* 14c. loop_start > 0 with loop_end at end of file, 48 kHz (sample-exact, every wrap) */
    o = opts(1); o.has_loop_start = 1; o.loop_start = 5000;
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    read_idx(90000);
    CHECK(seq(90000, 89000, 0, 5000, 20000) > 0);
    lcm_stop(h);

    /* 15. missing file */
    CHECK(lcm_play(fx(dir, "missing.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "cannot open"));
    CHECK(lcm_live_count() == 0);

#ifdef _WIN32
    /* 16. UTF-8 path with non-ASCII characters (テスト_ramp.wav in the working directory) */
    {
        wchar_t *src = lcm_utf8_to_wide(fx(dir, "ramp_48k.wav"));
        const wchar_t *dst = L"\x30c6\x30b9\x30c8_ramp.wav";
        CHECK(src && CopyFileW(src, dst, FALSE));
        free(src);
        o = opts(0);
        CHECK(lcm_play("\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88_ramp.wav", &o, &h, err, sizeof err, warn, sizeof warn) == 0);
        lcm_stop(h);
        DeleteFileW(dst);
    }
#endif

    /* 17. master volume */
    lcm_set_master_volume(2.0f);
    CHECK(lcm_get_master_volume() == 2.0f);
    lcm_set_master_volume(10.0f);
    CHECK(lcm_get_master_volume() == 4.0f);
    lcm_set_master_volume(1.0f);

    /* 18. release closes the engine; old handles stay stopped */
    o = opts(1);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    lcm_engine_release();
    CHECK(lcm_engine_refcount() == 0 && lcm_get_state(h) == LCM_STOPPED);
    CHECK(lcm_play(fx(dir, "ramp_48k.wav"), &o, &h, err, sizeof err, warn, sizeof warn) == -1 && strstr(err, "not open"));
    CHECK(lcm_engine_read(buf, 10, NULL) == -1 && lcm_engine_pump(10, NULL) == -1);
    return TT_DONE();
}
