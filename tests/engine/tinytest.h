#ifndef TINYTEST_H
#define TINYTEST_H
#include <stdio.h>
static int tt_fail = 0, tt_count = 0;
#define CHECK(cond) do { ++tt_count; if (!(cond)) { ++tt_fail; \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define TT_DONE() (printf("%d checks, %d failed\n", tt_count, tt_fail), tt_fail ? 1 : 0)
#endif
