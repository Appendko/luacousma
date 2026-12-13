#ifndef LCM_ENGINE_H
#define LCM_ENGINE_H
#include <stddef.h>
#include <stdint.h>

#define LCM_VERSION            "0.1.0"
#define LCM_MAX_SOUNDS_DEFAULT 256u
#define LCM_MAX_SOUNDS_LIMIT   65535u
#define LCM_VOLUME_MAX         4.0f
#define LCM_ERRSZ              256

typedef enum { LCM_BACKEND_DEFAULT = 0, LCM_BACKEND_NULL = 1, LCM_BACKEND_NODEVICE = 2 } lcm_backend;
typedef enum { LCM_STOPPED = 0, LCM_PLAYING = 1, LCM_PAUSED = 2 } lcm_state;

typedef struct {
    uint32_t sample_rate;   /* 0 = device native (nodevice: 48000) */
    lcm_backend backend;
    uint32_t max_sounds;    /* 0 = LCM_MAX_SOUNDS_DEFAULT; must be <= LCM_MAX_SOUNDS_LIMIT */
} lcm_open_opts;

typedef struct { uint32_t slot; uint32_t gen; } lcm_handle;   /* gen 0 is never valid */

typedef struct {
    int loop;
    int has_loop_start; uint64_t loop_start;   /* frames */
    int has_loop_end;   uint64_t loop_end;     /* frames, exclusive */
    float volume;
    const void *owner;                         /* opaque key for lcm_stop_owner() */
} lcm_play_opts;

/* Process-wide engine, reference counted. The first successful acquire opens the device with its
 * options; later acquires only add a reference. Returns 0 or -1 with a message in err. */
int      lcm_engine_acquire(const lcm_open_opts *opts, char *err, size_t errsz);
void     lcm_engine_release(void);
int      lcm_engine_refcount(void);
uint32_t lcm_engine_max_sounds(void);
uint32_t lcm_engine_sample_rate(void);

/* Starts a streamed sound. Returns 0 (out set; warn may hold a non-fatal message) or -1 (err set). */
int  lcm_play(const char *utf8path, const lcm_play_opts *o, lcm_handle *out,
              char *err, size_t errsz, char *warn, size_t warnsz);
void lcm_stop(lcm_handle h);
void lcm_pause(lcm_handle h);
void lcm_resume(lcm_handle h);
lcm_state lcm_get_state(lcm_handle h);
int  lcm_set_volume(lcm_handle h, float v);                       /* 1 if applied */
int  lcm_get_volume(lcm_handle h, float *v);                      /* 1 if valid */
int  lcm_get_position(lcm_handle h, double *seconds);             /* 1 if valid */
int  lcm_get_length(lcm_handle h, double *seconds);               /* 1 if valid and known */
int  lcm_get_loop_points(lcm_handle h, uint64_t *start, uint64_t *end);  /* 1 if looping */
void lcm_stop_owner(const void *owner);
void  lcm_set_master_volume(float v);
float lcm_get_master_volume(void);
uint32_t lcm_live_count(void);

/* Test hooks (nodevice backend only; return -1 otherwise). Never call while another thread uses the engine. */
int     lcm_engine_read(float *out, uint64_t frames, uint64_t *read);  /* interleaved, engine channels */
int64_t lcm_engine_pump(uint64_t frames, float *peak);                 /* reads+discards, 1 ms pauses */
uint32_t lcm_engine_channels(void);
int     lcm_engine_mark_at_end(lcm_handle h);   /* simulates miniaudio having just reached the end (callback pending) */

#endif
