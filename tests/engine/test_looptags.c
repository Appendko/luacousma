#include "lcm_looptags.h"
#include "tinytest.h"
#include <stdio.h>
#include <string.h>

static char P[1024];
static const char *fx(const char *dir, const char *name) { snprintf(P, sizeof P, "%s/%s", dir, name); return P; }

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures";
    unsigned long long v = 0;
    lcm_ogg_info i;

    CHECK(lcm_parse_u64("0", &v) && v == 0);
    CHECK(lcm_parse_u64(" 22050 ", &v) && v == 22050);
    CHECK(lcm_parse_u64("18446744073709551615", &v) && v == 18446744073709551615ULL);
    CHECK(!lcm_parse_u64("18446744073709551616", &v));
    CHECK(!lcm_parse_u64("-1", &v));
    CHECK(!lcm_parse_u64("12a", &v));
    CHECK(!lcm_parse_u64("", &v));

    lcm_ogg_probe(fx(dir, "untagged.ogg"), &i);
    CHECK(i.ok && i.sample_rate == 44100 && i.length_frames == 88200);
    CHECK(!i.has_loop_start && !i.has_loop_end && i.warning[0] == 0);

    lcm_ogg_probe(fx(dir, "tagged_start_len.ogg"), &i);
    CHECK(i.ok && i.has_loop_start && i.loop_start == 22050 && i.has_loop_end && i.loop_end == 66150);

    lcm_ogg_probe(fx(dir, "tagged_start_end.ogg"), &i);
    CHECK(i.has_loop_start && i.loop_start == 1000 && i.has_loop_end && i.loop_end == 50000);

    lcm_ogg_probe(fx(dir, "tagged_lowercase.ogg"), &i);
    CHECK(i.has_loop_start && i.loop_start == 500 && i.has_loop_end && i.loop_end == 1500);

    lcm_ogg_probe(fx(dir, "tagged_bad_start_valid_end.ogg"), &i);
    CHECK(i.ok && !i.has_loop_start && i.has_loop_end && i.loop_end == 50000 && strstr(i.warning, "LOOPSTART") != NULL);

    lcm_ogg_probe(fx(dir, "tagged_bad.ogg"), &i);
    CHECK(i.ok && !i.has_loop_start && strstr(i.warning, "LOOPSTART") != NULL);

    /* the probe reports values; range validation is the engine's job */
    lcm_ogg_probe(fx(dir, "tagged_out_of_range.ogg"), &i);
    CHECK(i.has_loop_start && i.loop_start == 10 && i.has_loop_end && i.loop_end == 999999999ULL);

    lcm_ogg_probe(fx(dir, "does_not_exist.ogg"), &i);
    CHECK(!i.ok);
    lcm_ogg_probe(fx(dir, "ramp_48k.wav"), &i);
    CHECK(!i.ok);
    return TT_DONE();
}
