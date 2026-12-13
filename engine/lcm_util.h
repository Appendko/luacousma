#ifndef LCM_UTIL_H
#define LCM_UTIL_H
#include <stddef.h>
#include <stdio.h>
#ifdef _WIN32
#include <wchar.h>
/* UTF-8 -> UTF-16; returns malloc'd string or NULL on invalid UTF-8 / OOM. */
wchar_t *lcm_utf8_to_wide(const char *s);
#endif
/* fopen() taking a UTF-8 path on every platform. */
FILE *lcm_fopen_utf8(const char *path, const char *mode);
/* 1 if `path` ends with `ext` (e.g. ".ogg"), ASCII case-insensitive. */
int lcm_has_ext_ci(const char *path, const char *ext);
/* snprintf into an error buffer; no-op when buf is NULL or sz is 0. */
void lcm_errf(char *buf, size_t sz, const char *fmt, ...);
void lcm_sleep_ms(unsigned ms);
#endif
