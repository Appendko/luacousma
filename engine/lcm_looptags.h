#ifndef LCM_LOOPTAGS_H
#define LCM_LOOPTAGS_H

typedef struct lcm_ogg_info {
    int ok;                             /* 1 if the file opened as Ogg Vorbis */
    unsigned sample_rate;
    unsigned long long length_frames;   /* 0 if unknown */
    int has_loop_start;
    unsigned long long loop_start;
    int has_loop_end;                   /* from LOOPEND, else LOOPSTART(or 0)+LOOPLENGTH */
    unsigned long long loop_end;        /* exclusive */
    char warning[160];                  /* non-empty if a LOOP* tag was present but malformed */
} lcm_ogg_info;

/* Reads stream info and LOOPSTART / LOOPLENGTH / LOOPEND Vorbis comments (keys case-insensitive).
 * Never fails hard: on any problem `ok` is 0 or a warning is set. */
void lcm_ogg_probe(const char *utf8path, lcm_ogg_info *out);

/* Parses a non-negative decimal integer (surrounding blanks allowed). Returns 1 on success. */
int lcm_parse_u64(const char *s, unsigned long long *out);

#endif
