#include "lcm_looptags.h"
#include "lcm_util.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

int lcm_parse_u64(const char *s, unsigned long long *out) {
    unsigned long long v = 0;
    while (*s == ' ' || *s == '\t') ++s;
    if (!isdigit((unsigned char)*s)) return 0;
    for (; isdigit((unsigned char)*s); ++s) {
        unsigned d = (unsigned)(*s - '0');
        if (v > (~0ULL - d) / 10) return 0;
        v = v * 10 + d;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    if (*s) return 0;
    *out = v;
    return 1;
}

/* "KEY=value" with case-insensitive KEY -> offset of value, else 0 */
static size_t value_offset(const char *c, const char *key) {
    size_t n = strlen(key);
    for (size_t i = 0; i < n; ++i)
        if (c[i] == '\0' || toupper((unsigned char)c[i]) != key[i]) return 0;
    return c[n] == '=' ? n + 1 : 0;
}

static void bad(lcm_ogg_info *o, const char *key, const char *val) {
    if (o->warning[0]) return;
    snprintf(o->warning, sizeof o->warning, "ignored malformed %s tag value '%.40s'", key, val);
}

void lcm_ogg_probe(const char *path, lcm_ogg_info *o) {
    memset(o, 0, sizeof *o);
    FILE *f = lcm_fopen_utf8(path, "rb");
    if (!f) return;
    int err = 0;
    stb_vorbis *v = stb_vorbis_open_file(f, 0, &err, NULL);
    if (!v) { fclose(f); return; }
    stb_vorbis_info info = stb_vorbis_get_info(v);
    o->ok = 1;
    o->sample_rate = info.sample_rate;
    o->length_frames = stb_vorbis_stream_length_in_samples(v);

    stb_vorbis_comment c = stb_vorbis_get_comment(v);
    int hs = 0, he = 0, hl = 0;
    unsigned long long s = 0, e = 0, l = 0;
    for (int k = 0; k < c.comment_list_length; ++k) {
        const char *cm = c.comment_list[k];
        size_t off;
        if ((off = value_offset(cm, "LOOPSTART")) != 0) {
            if (lcm_parse_u64(cm + off, &s)) hs = 1; else bad(o, "LOOPSTART", cm + off);
        } else if ((off = value_offset(cm, "LOOPEND")) != 0) {
            if (lcm_parse_u64(cm + off, &e)) he = 1; else bad(o, "LOOPEND", cm + off);
        } else if ((off = value_offset(cm, "LOOPLENGTH")) != 0) {
            if (lcm_parse_u64(cm + off, &l)) hl = 1; else bad(o, "LOOPLENGTH", cm + off);
        }
    }
    o->has_loop_start = hs;
    o->loop_start = s;
    if (he) {
        o->has_loop_end = 1;
        o->loop_end = e;
    } else if (hl) {
        if (s > ~0ULL - l) bad(o, "LOOPLENGTH", "overflow");
        else { o->has_loop_end = 1; o->loop_end = s + l; }
    }
    stb_vorbis_close(v);
    fclose(f);
}
