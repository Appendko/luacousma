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

    /* 14. tags do not imply looping */
    o = opts(0);
    CHECK(lcm_play(fx(dir, "tagged_start_len.ogg"), &o, &h, err, sizeof err, warn, sizeof warn) == 0);
    CHECK(!lcm_get_loop_points(h, &ls, &le));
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
