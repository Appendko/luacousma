/* lcm_engine.c - process-wide audio engine for Luacousma (no Lua dependency).
 * Locking: one spinlock guards mutation of G's slot table, G.live and the slot fields, and every
 * handle-based call (play/stop/pause/resume/get_ and set_volume/stop_owner/live_count). The audio thread
 * never takes it; it only sets lcm_slot.finished through the end callback. refcount, max_sounds,
 * sample_rate, channels and the master volume getters read without the lock: they are plain
 * script-thread reads, not safe against a concurrent acquire/release from another thread.
 *
 * Each sound is an ma_decoder (file read incrementally on the audio thread, at the file's own
 * sample rate) wrapped by ma_sound_init_from_data_source; the sound's resampler converts to the
 * engine rate. Loop points therefore live in file frames, and the loop wrap is a synchronous
 * decoder seek inside ma_data_source_read_pcm_frames, so loops are gapless and sample-exact.
 * (The resource manager's MA_SOUND_FLAG_STREAM seeks asynchronously on its job thread and returns
 * MA_BUSY meanwhile, which leaves silent gaps at loop wraps.) */
#include "lcm_engine.h"
#include "lcm_looptags.h"
#include "lcm_util.h"
#include "miniaudio.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ma_sound snd;             /* initialized from dec; uninit before dec */
    ma_decoder dec;
} lcm_voice;

/* MP3 seeks without a seek table decode from the start of the file; with one they decode at most
 * one seek interval. Other decoders ignore this. */
#define LCM_MP3_SEEK_POINTS 1024u

typedef struct {
    lcm_voice *v;             /* NULL = free slot */
    uint32_t gen;             /* equals lcm_handle.gen while this slot holds that sound */
    const void *owner;
    atomic_int finished;      /* set by the end callback (audio thread) or by stop */
    int paused;
    int looping;
    uint64_t loop_start, loop_end;
    uint32_t file_rate;       /* the file's own sample rate */
    uint64_t length;          /* file frames; 0 = unknown */
    float volume;
} lcm_slot;

static struct {
    int refcount;
    lcm_backend backend;
    int has_ctx;
    ma_context ctx;
    ma_engine engine;
    lcm_slot *slots;          /* allocated once per open; never reallocated while open */
    uint32_t max_sounds;
    uint32_t live;
} G;

static volatile ma_spinlock g_lock = 0;
static uint32_t g_gen = 0;    /* global, never reset: handles from an earlier open stay invalid */
static float g_master = 1.0f;

#define LOCK()   ma_spinlock_lock(&g_lock)
#define UNLOCK() ma_spinlock_unlock(&g_lock)

static float clampv(float v) {
    if (!(v >= 0.0f)) return 0.0f;    /* negative or NaN */
    return v > LCM_VOLUME_MAX ? LCM_VOLUME_MAX : v;
}

static uint32_t next_gen(void) {
    if (++g_gen == 0) ++g_gen;
    return g_gen;
}

static void on_end(void *ud, ma_sound *s) {
    (void)s;
    atomic_store(&((lcm_slot *)ud)->finished, 1);
}

static void free_slot_locked(lcm_slot *s) {
    ma_sound_uninit(&s->v->snd);       /* detaches from the graph; the audio thread no longer reads dec */
    ma_decoder_uninit(&s->v->dec);
    free(s->v);
    s->v = NULL;
    s->gen = 0;
    s->owner = NULL;
    G.live--;
}

static void reap_locked(void) {
    if (!G.slots) return;
    for (uint32_t i = 0; i < G.max_sounds; ++i)
        if (G.slots[i].v && atomic_load(&G.slots[i].finished)) free_slot_locked(&G.slots[i]);
}

static lcm_slot *get_locked(lcm_handle h) {
    if (!G.slots || h.gen == 0 || h.slot >= G.max_sounds) return NULL;
    lcm_slot *s = &G.slots[h.slot];
    if (!s->v || s->gen != h.gen || atomic_load(&s->finished)) return NULL;
    return s;
}

/* unknown length (0): loop_end 0 means "end of file" */
static int valid_range(uint64_t s, uint64_t e, uint64_t len) {
    if (len == 0) return e == 0 ? 1 : s < e;
    return s < e && e <= len;
}

int lcm_engine_acquire(const lcm_open_opts *opts, char *err, size_t errsz) {
    lcm_open_opts d;
    memset(&d, 0, sizeof d);
    if (opts) d = *opts;
    LOCK();
    if (G.refcount > 0) { G.refcount++; UNLOCK(); return 0; }
    uint32_t maxs = d.max_sounds ? d.max_sounds : LCM_MAX_SOUNDS_DEFAULT;
    if (maxs > LCM_MAX_SOUNDS_LIMIT) {
        lcm_errf(err, errsz, "max_sounds must be in 1..%u", LCM_MAX_SOUNDS_LIMIT);
        UNLOCK();
        return -1;
    }
    G.slots = (lcm_slot *)calloc(maxs, sizeof *G.slots);
    if (!G.slots) { lcm_errf(err, errsz, "out of memory"); UNLOCK(); return -1; }

    ma_engine_config ec = ma_engine_config_init();
    ec.sampleRate = d.sample_rate;
    if (d.backend == LCM_BACKEND_NODEVICE) {
        ec.noDevice = MA_TRUE;
        ec.channels = 2;
        if (!ec.sampleRate) ec.sampleRate = 48000;
    } else if (d.backend == LCM_BACKEND_NULL) {
        ma_backend b[1] = { ma_backend_null };
        if (ma_context_init(b, 1, NULL, &G.ctx) != MA_SUCCESS) {
            free(G.slots); G.slots = NULL;
            lcm_errf(err, errsz, "cannot initialize the null audio backend");
            UNLOCK();
            return -1;
        }
        G.has_ctx = 1;
        ec.pContext = &G.ctx;
    }
    ma_result r = ma_engine_init(&ec, &G.engine);
    if (r != MA_SUCCESS) {
        if (G.has_ctx) { ma_context_uninit(&G.ctx); G.has_ctx = 0; }
        free(G.slots); G.slots = NULL;
        lcm_errf(err, errsz, "no playback device: %s", ma_result_description(r));
        UNLOCK();
        return -1;
    }
    ma_engine_set_volume(&G.engine, g_master);
    G.backend = d.backend;
    G.max_sounds = maxs;
    G.live = 0;
    G.refcount = 1;
    UNLOCK();
    return 0;
}

void lcm_engine_release(void) {
    LOCK();
    if (G.refcount == 0) { UNLOCK(); return; }
    if (--G.refcount == 0) {
        for (uint32_t i = 0; i < G.max_sounds; ++i)
            if (G.slots[i].v) free_slot_locked(&G.slots[i]);
        ma_engine_uninit(&G.engine);      /* stops the device and joins the audio thread */
        if (G.has_ctx) { ma_context_uninit(&G.ctx); G.has_ctx = 0; }
        free(G.slots);
        G.slots = NULL;
        G.max_sounds = 0;
        G.live = 0;
    }
    UNLOCK();
}

int lcm_engine_refcount(void) { return G.refcount; }
uint32_t lcm_engine_max_sounds(void) { return G.max_sounds; }
uint32_t lcm_engine_sample_rate(void) { return G.refcount ? ma_engine_get_sample_rate(&G.engine) : 0; }
uint32_t lcm_engine_channels(void) { return G.refcount ? ma_engine_get_channels(&G.engine) : 0; }

int lcm_play(const char *path, const lcm_play_opts *o, lcm_handle *out,
             char *err, size_t errsz, char *warn, size_t warnsz) {
    lcm_play_opts d;
    memset(&d, 0, sizeof d);
    d.volume = 1.0f;
    if (o) d = *o;
    if (warn && warnsz) warn[0] = '\0';
    if (!path) { lcm_errf(err, errsz, "path is NULL"); return -1; }

    LOCK();
    reap_locked();
    if (G.refcount == 0) { lcm_errf(err, errsz, "audio engine is not open"); UNLOCK(); return -1; }
    uint32_t idx = UINT32_MAX;
    for (uint32_t i = 0; i < G.max_sounds; ++i)
        if (!G.slots[i].v) { idx = i; break; }
    if (idx == UINT32_MAX) {
        lcm_errf(err, errsz, "too many sounds (max_sounds = %u)", G.max_sounds);
        UNLOCK();
        return -1;
    }

    lcm_ogg_info ogg;
    memset(&ogg, 0, sizeof ogg);
    if (lcm_has_ext_ci(path, ".ogg")) lcm_ogg_probe(path, &ogg);

    lcm_voice *vc = (lcm_voice *)calloc(1, sizeof *vc);
    if (!vc) { lcm_errf(err, errsz, "out of memory"); UNLOCK(); return -1; }
    /* f32 for the sound's fast path; channels and sample rate stay the file's own (0 = native). */
    ma_decoder_config dc = ma_decoder_config_init(ma_format_f32, 0, 0);
    dc.seekPointCount = LCM_MP3_SEEK_POINTS;
#ifdef _WIN32
    wchar_t *wp = lcm_utf8_to_wide(path);
    ma_result r = wp ? ma_decoder_init_file_w(wp, &dc, &vc->dec) : MA_INVALID_ARGS;
    free(wp);
#else
    ma_result r = ma_decoder_init_file(path, &dc, &vc->dec);
#endif
    if (r != MA_SUCCESS) {
        free(vc);
        lcm_errf(err, errsz, "cannot open '%s': %s", path, ma_result_description(r));
        UNLOCK();
        return -1;
    }

    /* Everything below is in the file's own frames at the file's own rate. */
    ma_uint32 rate = 0;
    ma_uint64 len = 0;
    ma_decoder_get_data_format(&vc->dec, NULL, NULL, &rate, NULL, 0);
    if (ma_decoder_get_length_in_pcm_frames(&vc->dec, &len) != MA_SUCCESS) len = 0;
    if (len == 0 && ogg.ok && ogg.sample_rate == rate) len = ogg.length_frames;

    uint64_t ls = 0, le = len;
    if (d.loop) {
        int tag_has_s = 0, tag_has_e = 0;
        uint64_t tag_s = 0, tag_e = 0;
        int args_both = d.has_loop_start && d.has_loop_end;   /* the tags cannot matter then: no tag warnings */
        if (ogg.warning[0]) {
            /* a malformed tag voids all tag loop points, so a half-valid set never applies */
            if (!args_both) lcm_errf(warn, warnsz, "%s; looping whole file", ogg.warning);
        } else if (ogg.ok && (ogg.has_loop_start || ogg.has_loop_end)) {
            uint64_t s0 = ogg.has_loop_start ? ogg.loop_start : 0;
            uint64_t e0 = ogg.has_loop_end ? ogg.loop_end : len;
            if (valid_range(s0, e0, len)) {
                tag_has_s = ogg.has_loop_start; tag_s = s0;
                tag_has_e = ogg.has_loop_end;   tag_e = e0;
            } else if (!args_both) {
                lcm_errf(warn, warnsz, "ignored loop tags (start %llu, end %llu; length %llu frames); looping whole file",
                         (unsigned long long)s0, (unsigned long long)e0, (unsigned long long)len);
            }
        }
        ls = d.has_loop_start ? d.loop_start : (tag_has_s ? tag_s : 0);
        le = d.has_loop_end ? d.loop_end : (tag_has_e ? tag_e : len);
        if ((d.has_loop_start || d.has_loop_end) && !valid_range(ls, le, len)) {
            ma_decoder_uninit(&vc->dec);
            free(vc);
            lcm_errf(err, errsz, "invalid loop points: loop_start=%llu loop_end=%llu (file length %llu frames)",
                     (unsigned long long)ls, (unsigned long long)le, (unsigned long long)len);
            UNLOCK();
            return -1;
        }
        /* le == 0 only when the length is unknown: loop at the decoder's end of file. */
        ma_data_source_set_loop_point_in_pcm_frames(&vc->dec, ls, le == 0 ? ~(ma_uint64)0 : le);
    }

    r = ma_sound_init_from_data_source(&G.engine, &vc->dec, MA_SOUND_FLAG_NO_SPATIALIZATION, NULL, &vc->snd);
    if (r != MA_SUCCESS) {
        ma_decoder_uninit(&vc->dec);
        free(vc);
        lcm_errf(err, errsz, "cannot open '%s': %s", path, ma_result_description(r));
        UNLOCK();
        return -1;
    }
    if (d.loop) ma_sound_set_looping(&vc->snd, MA_TRUE);

    lcm_slot *sl = &G.slots[idx];
    sl->v = vc;
    sl->gen = next_gen();
    sl->owner = d.owner;
    atomic_store(&sl->finished, 0);
    sl->paused = 0;
    sl->looping = d.loop ? 1 : 0;
    sl->loop_start = d.loop ? ls : 0;
    sl->loop_end = d.loop ? le : 0;
    sl->file_rate = rate;
    sl->length = len;
    sl->volume = clampv(d.volume);
    ma_sound_set_volume(&vc->snd, sl->volume);
    ma_sound_set_end_callback(&vc->snd, on_end, sl);
    G.live++;
    if (ma_sound_start(&vc->snd) != MA_SUCCESS) {
        free_slot_locked(sl);
        lcm_errf(err, errsz, "cannot start '%s'", path);
        UNLOCK();
        return -1;
    }
    out->slot = idx;
    out->gen = sl->gen;
    UNLOCK();
    return 0;
}

void lcm_stop(lcm_handle h) {
    LOCK();
    lcm_slot *s = get_locked(h);
    if (s) { ma_sound_stop(&s->v->snd); atomic_store(&s->finished, 1); }
    reap_locked();
    UNLOCK();
}

void lcm_pause(lcm_handle h) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && !s->paused) {
        /* miniaudio sets at-end while processing but fires the end callback on the next step while
         * started; stopping now would swallow it and leave a paused sound that restarts from 0. */
        if (ma_sound_at_end(&s->v->snd)) { ma_sound_stop(&s->v->snd); atomic_store(&s->finished, 1); reap_locked(); }
        else { ma_sound_stop(&s->v->snd); s->paused = 1; }
    }
    UNLOCK();
}

void lcm_resume(lcm_handle h) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && s->paused) { ma_sound_start(&s->v->snd); s->paused = 0; }
    UNLOCK();
}

lcm_state lcm_get_state(lcm_handle h) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    lcm_state st = !s ? LCM_STOPPED : s->paused ? LCM_PAUSED : LCM_PLAYING;
    UNLOCK();
    return st;
}

int lcm_set_volume(lcm_handle h, float v) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s) { s->volume = clampv(v); ma_sound_set_volume(&s->v->snd, s->volume); }
    UNLOCK();
    return s != NULL;
}

int lcm_get_volume(lcm_handle h, float *v) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && v) *v = s->volume;
    UNLOCK();
    return s != NULL;
}

int lcm_get_position(lcm_handle h, double *seconds) {
    int ok = 0;
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    ma_uint64 cur = 0;
    if (s && s->file_rate && ma_sound_get_cursor_in_pcm_frames(&s->v->snd, &cur) == MA_SUCCESS) {
        if (seconds) *seconds = (double)cur / (double)s->file_rate;   /* cursor is in file frames */
        ok = 1;
    }
    UNLOCK();
    return ok;
}

int lcm_get_length(lcm_handle h, double *seconds) {
    int ok = 0;
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && s->length && s->file_rate) {
        if (seconds) *seconds = (double)s->length / (double)s->file_rate;
        ok = 1;
    }
    UNLOCK();
    return ok;
}

int lcm_get_loop_points(lcm_handle h, uint64_t *start, uint64_t *end) {
    int ok = 0;
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && s->looping) {
        if (start) *start = s->loop_start;
        if (end) *end = s->loop_end;
        ok = 1;
    }
    UNLOCK();
    return ok;
}

void lcm_stop_owner(const void *owner) {
    LOCK();
    for (uint32_t i = 0; G.slots && i < G.max_sounds; ++i) {
        lcm_slot *s = &G.slots[i];
        if (s->v && s->owner == owner) { ma_sound_stop(&s->v->snd); atomic_store(&s->finished, 1); }
    }
    reap_locked();
    UNLOCK();
}

void lcm_set_master_volume(float v) {
    LOCK();
    g_master = clampv(v);
    if (G.refcount) ma_engine_set_volume(&G.engine, g_master);
    UNLOCK();
}

float lcm_get_master_volume(void) { return g_master; }

uint32_t lcm_live_count(void) {
    LOCK();
    reap_locked();
    uint32_t n = G.live;
    UNLOCK();
    return n;
}

int lcm_engine_read(float *out, uint64_t frames, uint64_t *read) {
    if (G.refcount == 0 || G.backend != LCM_BACKEND_NODEVICE) return -1;
    ma_uint64 r = 0;
    ma_engine_read_pcm_frames(&G.engine, out, frames, &r);
    if (read) *read = r;
    return 0;
}

int64_t lcm_engine_pump(uint64_t frames, float *peak) {
    if (G.refcount == 0 || G.backend != LCM_BACKEND_NODEVICE) return -1;
    uint32_t ch = ma_engine_get_channels(&G.engine);
    if (ch == 0 || ch > 8) return -1;
    float tmp[480 * 8];
    uint64_t total = 0;
    float pk = 0.0f;
    while (total < frames) {
        uint64_t want = frames - total > 480 ? 480 : frames - total;
        ma_uint64 got = 0;
        ma_engine_read_pcm_frames(&G.engine, tmp, want, &got);
        for (uint64_t i = 0; i < got * ch; ++i) if (fabsf(tmp[i]) > pk) pk = fabsf(tmp[i]);
        total += got;
        if (got == 0) break;
        lcm_sleep_ms(1);
    }
    if (peak) *peak = pk;
    return (int64_t)total;
}

int lcm_engine_mark_at_end(lcm_handle h) {
    if (G.refcount == 0 || G.backend != LCM_BACKEND_NODEVICE) return -1;
    LOCK();
    lcm_slot *s = get_locked(h);
    if (s) s->v->snd.atEnd = MA_TRUE;
    UNLOCK();
    return s ? 0 : -1;
}
