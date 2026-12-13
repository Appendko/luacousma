# Luacousma Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build `luacousma`, a native Lua 5.4 module that streams audio files with sample-accurate loop points. It has three build variants: mGBA (embedded Lua 5.4.7), BizHawk (linked against its `lua54.dll`, Lua 5.4.4) and generic (system Lua 5.4).

**Architecture:** A plain-C engine (`engine/`) wraps miniaudio's high-level `ma_engine`/`ma_sound` API: streaming, loop points, volume, a fixed slot table with id+generation handles, and per-owner bookkeeping. It also includes an OGG probe built on stb_vorbis that reads `LOOPSTART`/`LOOPLENGTH`/`LOOPEND` tags and the stream length. A thin Lua binding (`lua/lcm_lua.c`) exposes the object API and registers a per-state guard finalizer that stops audio before the DLL can unload. CMake builds the binding three times against different Lua linkages.

**Tech Stack:** C11, MSYS2 MINGW64 GCC (msvcrt), CMake ≥ 3.20 + Ninja, miniaudio 0.11.26 (commit 877ea4a), stb_vorbis (from miniaudio `extras/`), Lua 5.4.7 and 5.4.4 sources, CTest.

**Spec:** `docs/superpowers/specs/2026-12-13-luacousma-design.md`

## Global Constraints

> Paths such as `$LCM_REPO`, `$SPIKE_DIR`, `$BIZHAWK_DIR`, `$MGBA_DEV_EXE`, `$MGBA_0105_DIR`, `$TEST_ROM` and `$RMZ_PACKAGE_DIR` are placeholders for machine-specific locations. Define your own in `docs/local-paths.md`, which is git-ignored.

- Module name `luacousma`; C entry point `luaopen_luacousma`; the only exported DLL symbol is `luaopen_luacousma`.
- Display name "Luacousma" (never "LUA"); engine prefix `lcm_`.
- Version string format: `luacousma 0.1.0 (Lua 5.4.x embedded|linked)`.
- Toolchain: MSYS2 **MINGW64** GCC (C runtime `msvcrt.dll`). Every build/test command is run from Git Bash after `export PATH=/c/msys64/mingw64/bin:$PATH`.
- Allowed DLL imports: `KERNEL32.dll`, `msvcrt.dll`, plus `lua54.dll` for the bizhawk and generic variants. Link with `-static-libgcc`.
- The mGBA variant embeds **exactly Lua 5.4.7** with an unmodified `luaconf.h`.
- Volume is linear and clamped to `[0, 4]`. `max_sounds` defaults to 256; the valid range is 1–65535 (a hard cap); an out-of-range value raises.
- Loop points are in the file's own sample frames, and `loop_end` is exclusive. Priority: arguments, then tags, then the whole file. Loop points apply only when `loop = true`.
- Runtime failures return `nil, msg`; misuse raises a Lua error; `play` returns `sound[, warning]`.
- Licensing: Luacousma is zlib. Each distributed binary folder must include `THIRD_PARTY_NOTICES.md` (Lua MIT notice). Never commit third-party binaries.
- Never touch `$RMZ_PACKAGE_DIR\...` (read-only user data). ROMs live in `$TEST_ROM_DIR\` and are never committed.
- Host test runners terminate **only the PID they started**, never by image name.
- Commit messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.

## Prerequisites (user, once)

In an **MSYS2 MINGW64** terminal:

```bash
pacman -S --needed mingw-w64-x86_64-libvorbis mingw-w64-x86_64-lua54
```

`libvorbis` (it pulls in `libogg`) is used by the fixture encoder `tests/fixtures/make_ogg.c` in Task 2. MSYS2 has no `vorbis-tools`/`oggenc` for MINGW64. `lua54` provides Lua 5.4.9 for the generic variant in Task 4. **Do not use `mingw-w64-x86_64-lua`: it is Lua 5.5.** GCC 16.2, CMake 4.5.1 and Ninja are already installed in `C:\msys64\mingw64\bin`.

## Implementation decisions that refine the spec

These are binding for this plan:

1. Build outputs go to `build/dist/<variant>/luacousma.dll`. The spec's `dist/` is relative to the build directory.
2. The BizHawk variant links against an import library that `dlltool` generates at build time from `third_party/bizhawk-lua-5.4.4/lua54.def` (the 153 export names of BizHawk's `lua54.dll`). **No third-party binary is committed.**
7. Every `build/dist/<variant>/` folder (and `mgba/selftest/`) gets a copy of `THIRD_PARTY_NOTICES.md`, which carries the Lua MIT notice required for redistributing binaries that contain or are built against Lua.
3. Finished or stopped sounds are reaped as soon as possible, whether or not a Lua object still refers to them. Stale objects are safe because of the generation check.
4. Test-only additions:
   - a `"nodevice"` backend: no device, audio advances only when pumped;
   - the hidden Lua functions `lcm._pump(frames) -> frames, peak` and `lcm._live() -> count`;
   - the C hooks `lcm_engine_read`, `lcm_engine_pump` and `lcm_live_count`.
5. Known miniaudio behavior measured in the spike: one silent frame at stream start, and a one-shot may drop its final frame. Tests allow up to 2 leading silent frames and accept 19999 or 20000 frames for a 20000-frame one-shot.
6. Every BizHawk release from 2.9 to 2.11.1 ships the identical `lua54.dll` (Lua 5.4.4, md5 prefix `513c687a`). mGBA 0.10.5 and 0.11-dev (build 9227) both embed static Lua 5.4.7 with no exports.

## File Structure

```
luacousma/
  CMakeLists.txt                  build: lua547 core/libs, lua_static host, lcm_engine, 3 module variants, tests
  .gitattributes                  binary fixtures/dlls, LF for .sh
  third_party/
    VERSIONS.md                   provenance + hashes
    miniaudio/miniaudio.h, LICENSE
    stb_vorbis/stb_vorbis.c
    lua-5.4.7/src/*, LICENSE
    bizhawk-lua-5.4.4/include/{lua.h,luaconf.h,lauxlib.h,lualib.h,lua.hpp}, lua54.def, LICENSE
  engine/
    lcm_util.h/.c                 UTF-8 paths, fopen, ext check, errf, sleep
    lcm_looptags.h/.c             OGG probe: rate, length, LOOP* tags
    lcm_audio_impl.c              the ONE translation unit with miniaudio + stb_vorbis implementations
    lcm_engine.h/.c               engine: acquire/release, slots, play/stop/pause/resume, volumes, queries, owners, test hooks
  lua/
    lcm_lua.c                     Lua binding + luaopen_luacousma
  tests/
    engine/tinytest.h             CHECK macro
    engine/test_looptags.c
    engine/test_engine.c
    fixtures/gen_wav.c, make_fixtures.sh, *.wav, *.ogg   (generated, committed)
    lua/test_api.lua              API suite (nodevice backend)
    lua/test_unload.lua           state close with live audio thread
    selftest/dualvm.c, test_dualvm.lua   dual-VM suite (from the spike)
    check_dll.cmake               import/export verification
    hosts/host_test.lua           runs inside mGBA / BizHawk
    hosts/run_mgba.sh, run_bizhawk.sh
  examples/play_music.lua
  README.md
  LICENSE                         zlib
  THIRD_PARTY_NOTICES.md          notices copied next to every built DLL
```

---

### Task 1: Vendor third-party code and build the Lua 5.4.7 static test host

**Files:**
- Create: `third_party/**` (copied sources, headers, `lua54.def`; no binaries), `third_party/VERSIONS.md`, `.gitattributes`, `CMakeLists.txt`

**Interfaces:**
- Produces CMake targets `lua547_core` (static: Lua 5.4.7 core + lauxlib, PUBLIC include dir `third_party/lua-5.4.7/src`), `lua547_libs` (static: standard libraries) and `lua_static` (executable: an mGBA-like host with no exports). Also produces the variables `LCM_DIST_DIR` (`${CMAKE_BINARY_DIR}/dist`), `LUA547_DIR` and the options `LCM_BUILD_TESTS`, `LCM_BUILD_BIZHAWK`, `LCM_BUILD_GENERIC`.

- [ ] **Step 1: Copy vendored sources**

```bash
cd $LCM_REPO && export PATH=/c/msys64/mingw64/bin:$PATH
V=$SPIKE_DIR/vendor
mkdir -p third_party/miniaudio third_party/stb_vorbis third_party/lua-5.4.7 third_party/bizhawk-lua-5.4.4/include
cp "$V/miniaudio/miniaudio.h" "$V/miniaudio/LICENSE" third_party/miniaudio/
cp "$V/miniaudio/extras/stb_vorbis.c" third_party/stb_vorbis/
cp -r "$V/lua-5.4.7/src" third_party/lua-5.4.7/
rm -f third_party/lua-5.4.7/src/Makefile third_party/lua-5.4.7/src/luac.c
sed -n '/Copyright (C) 1994/,/\*\*\*\*\*\*/p' third_party/lua-5.4.7/src/lua.h > third_party/lua-5.4.7/LICENSE
mkdir -p /tmp/lua544 && tar xzf "$V/lua-5.4.4.tar.gz" -C /tmp/lua544
cp /tmp/lua544/lua-5.4.4/src/{lua.h,luaconf.h,lauxlib.h,lualib.h,lua.hpp} third_party/bizhawk-lua-5.4.4/include/
sed -n '/Copyright (C) 1994/,/\*\*\*\*\*\*/p' /tmp/lua544/lua-5.4.4/src/lua.h > third_party/bizhawk-lua-5.4.4/LICENSE
# export names only (no binary): BizHawk's lua54.dll -> lua54.def
BZ=$BIZHAWK_DIR/dll/lua54.dll
{ echo "LIBRARY lua54.dll"; echo "EXPORTS"; objdump -p "$BZ" | grep -oE '\+base\[ *[0-9]+\] +[0-9a-f]+ [A-Za-z_][A-Za-z0-9_]*$' | awk '{print $NF}'; } > third_party/bizhawk-lua-5.4.4/lua54.def
wc -l < third_party/bizhawk-lua-5.4.4/lua54.def
sha256sum "$V/lua-5.4.7.tar.gz" "$V/lua-5.4.4.tar.gz"; md5sum "$BZ"
```

Expected: the hashes start with `9fbf5e28ef86c698…` (5.4.7) and `164c7849653b80ae…` (5.4.4), and the lua54.dll md5 starts with `513c687a`. `lua54.def` has 155 lines (2 header lines + 153 exports). Both LICENSE files are non-empty and contain "Permission is hereby granted".

- [ ] **Step 2: Write `third_party/VERSIONS.md`**

Fill the md5 from Step 1's output (the full 32-hex value):

```markdown
# Third-party code

| Component | Version | Source | Integrity |
|---|---|---|---|
| miniaudio | 0.11.26, commit 877ea4a | https://github.com/mackron/miniaudio | `miniaudio.h` only; license: public domain or MIT-0 (`miniaudio/LICENSE`) |
| stb_vorbis | as shipped in miniaudio commit 877ea4a (`extras/stb_vorbis.c`) | https://github.com/nothings/stb | public domain or MIT |
| Lua | 5.4.7 (`src/`, minus Makefile and luac.c) | https://www.lua.org/ftp/lua-5.4.7.tar.gz | sha256 `9fbf5e28ef86c69858f6d3d34eccc32e911c1a28b4120ff3e84aaa70cfbf1e30`; MIT |
| Lua headers | 5.4.4 (lua.h, luaconf.h, lauxlib.h, lualib.h, lua.hpp) | https://www.lua.org/ftp/lua-5.4.4.tar.gz | sha256 `164c7849653b80ae67bec4b7473b884bf5cc8d2dca05653475ec2ed27b9ebf61`; MIT |
| lua54.def | export names of BizHawk's `lua54.dll` (Lua 5.4.4; identical in BizHawk 2.9–2.11.1); the import library is generated by `dlltool` at build time | `BizHawk-2.11.1-win-x64/dll/lua54.dll` (not committed) | source DLL md5 `<paste from Step 1>` |

The mGBA variant must embed the *same* Lua release as the target mGBA build (0.10.5 and 0.11-dev: 5.4.7).
```

- [ ] **Step 3: Write `.gitattributes`**

```
* text=auto
*.sh text eol=lf
*.dll binary
*.wav binary
*.ogg binary
```

- [ ] **Step 4: Write `CMakeLists.txt` (initial)**

```cmake
cmake_minimum_required(VERSION 3.20)
project(luacousma VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(LCM_DIST_DIR ${CMAKE_BINARY_DIR}/dist)

option(LCM_BUILD_TESTS   "Build tests" ON)
option(LCM_BUILD_BIZHAWK "Build the BizHawk variant (imports from BizHawk's lua54.dll)" ON)
option(LCM_BUILD_GENERIC "Build the generic variant (links system Lua 5.4)" ON)

if(LCM_BUILD_TESTS)
  enable_testing()
endif()

# ---- Lua 5.4.7: embedded in the mGBA variant; also the mGBA-like test host ----
set(LUA547_DIR ${PROJECT_SOURCE_DIR}/third_party/lua-5.4.7/src)
set(LUA547_CORE_NAMES lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject
    lopcodes lparser lstate lstring ltable ltm lundump lvm lzio lauxlib)
set(LUA547_LIB_NAMES lbaselib lcorolib ldblib liolib lmathlib loadlib loslib lstrlib
    ltablib lutf8lib linit)
list(TRANSFORM LUA547_CORE_NAMES PREPEND ${LUA547_DIR}/ OUTPUT_VARIABLE LUA547_CORE_SRC)
list(TRANSFORM LUA547_CORE_SRC APPEND .c)
list(TRANSFORM LUA547_LIB_NAMES PREPEND ${LUA547_DIR}/ OUTPUT_VARIABLE LUA547_LIB_SRC)
list(TRANSFORM LUA547_LIB_SRC APPEND .c)

add_library(lua547_core STATIC ${LUA547_CORE_SRC})
target_include_directories(lua547_core PUBLIC ${LUA547_DIR})
add_library(lua547_libs STATIC ${LUA547_LIB_SRC})
target_link_libraries(lua547_libs PUBLIC lua547_core)

# Stand-in for mGBA: Lua 5.4.7 linked statically into an exe that exports nothing.
add_executable(lua_static ${LUA547_DIR}/lua.c)
target_link_libraries(lua_static PRIVATE lua547_libs)
target_link_options(lua_static PRIVATE -static-libgcc)
```

- [ ] **Step 5: Configure, build and run the host**

```bash
cd $LCM_REPO && export PATH=/c/msys64/mingw64/bin:$PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target lua_static
./build/lua_static.exe -v
objdump -p build/lua_static.exe | grep -c "luaL_\|lua_" || true
```

Expected: `Lua 5.4.7  Copyright (C) 1994-2024 Lua.org, PUC-Rio`, and an export count of `0`.

- [ ] **Step 6: Commit**

```bash
git add .gitattributes CMakeLists.txt third_party
git commit -m "build: vendor miniaudio, stb_vorbis, Lua 5.4.7/5.4.4; static Lua test host

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 2: Utilities, OGG loop-tag probe and test fixtures

**Files:**
- Create: `engine/lcm_util.h`, `engine/lcm_util.c`, `engine/lcm_looptags.h`, `engine/lcm_looptags.c`, `engine/lcm_audio_impl.c`, `tests/engine/tinytest.h`, `tests/engine/test_looptags.c`, `tests/fixtures/gen_wav.c`, `tests/fixtures/make_ogg.c`, `tests/fixtures/make_fixtures.sh`, fixtures
- Modify: `CMakeLists.txt` (append)

**Interfaces:**
- Consumes: Task 1 CMake targets.
- Produces:
  - `FILE *lcm_fopen_utf8(const char *path, const char *mode)`
  - `wchar_t *lcm_utf8_to_wide(const char *s)` (Windows; caller frees)
  - `int lcm_has_ext_ci(const char *path, const char *ext)`
  - `void lcm_errf(char *buf, size_t sz, const char *fmt, ...)`
  - `void lcm_sleep_ms(unsigned ms)`
  - `typedef struct lcm_ogg_info {...}` and `void lcm_ogg_probe(const char *utf8path, lcm_ogg_info *out)`
  - `int lcm_parse_u64(const char *s, unsigned long long *out)`
  - CMake static library target `lcm_engine` (PUBLIC includes `engine/`, `third_party/miniaudio`, `third_party/stb_vorbis`)
  - the variable `LCM_FIXTURES`
  - fixture files: `ramp_48k.wav` (48 kHz mono, 20000 frames, sample i = i+1), plus `untagged.ogg`, `tagged_start_len.ogg` (22050 + 44100), `tagged_start_end.ogg` (1000–50000), `tagged_lowercase.ogg` (500 + 1000), `tagged_bad.ogg` (LOOPSTART=abc) and `tagged_out_of_range.ogg` (10–999999999). All OGGs are 44.1 kHz mono with 88200 frames.

- [ ] **Step 1: Write the fixture generator `tests/fixtures/gen_wav.c`**

```c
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
```

- [ ] **Step 2: Write the fixture encoder `tests/fixtures/make_ogg.c`**

```c
/* make_ogg: encodes a mono 16-bit WAV written by gen_wav (canonical 44-byte header) to Ogg Vorbis,
 * adding Vorbis comments given as KEY=VALUE arguments. Test-fixture tool only; never shipped.
 *   make_ogg in.wav out.ogg [KEY=VALUE ...] */
#include <stdio.h>
#include <stdlib.h>
#include <vorbis/vorbisenc.h>

static unsigned le32(const unsigned char *b) { return b[0] | b[1] << 8 | b[2] << 16 | (unsigned)b[3] << 24; }

static void write_page(FILE *out, const ogg_page *og) {
    fwrite(og->header, 1, (size_t)og->header_len, out);
    fwrite(og->body, 1, (size_t)og->body_len, out);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: make_ogg in.wav out.ogg [KEY=VALUE ...]\n"); return 2; }
    FILE *in = fopen(argv[1], "rb");
    if (!in) { perror(argv[1]); return 1; }
    unsigned char hdr[44];
    if (fread(hdr, 1, 44, in) != 44) { fprintf(stderr, "short header\n"); return 1; }
    unsigned rate = le32(hdr + 24), frames = le32(hdr + 40) / 2;
    FILE *out = fopen(argv[2], "wb");
    if (!out) { perror(argv[2]); return 1; }

    vorbis_info vi;
    vorbis_info_init(&vi);
    if (vorbis_encode_init_vbr(&vi, 1, (long)rate, 0.2f) != 0) { fprintf(stderr, "encoder init failed\n"); return 1; }
    vorbis_comment vc;
    vorbis_comment_init(&vc);
    for (int i = 3; i < argc; ++i) vorbis_comment_add(&vc, argv[i]);

    vorbis_dsp_state vd;
    vorbis_block vb;
    ogg_stream_state os;
    ogg_page og;
    ogg_packet h, hc, hcode, op;
    vorbis_analysis_init(&vd, &vi);
    vorbis_block_init(&vd, &vb);
    ogg_stream_init(&os, 20261213);
    vorbis_analysis_headerout(&vd, &vc, &h, &hc, &hcode);
    ogg_stream_packetin(&os, &h);
    ogg_stream_packetin(&os, &hc);
    ogg_stream_packetin(&os, &hcode);
    while (ogg_stream_flush(&os, &og)) write_page(out, &og);

    unsigned done = 0;
    int eos = 0;
    while (!eos) {
        unsigned n = frames - done > 1024 ? 1024 : frames - done;
        if (n == 0) {
            vorbis_analysis_wrote(&vd, 0);
        } else {
            float **buf = vorbis_analysis_buffer(&vd, (int)n);
            for (unsigned i = 0; i < n; ++i) {
                unsigned char b[2];
                if (fread(b, 1, 2, in) != 2) b[0] = b[1] = 0;
                buf[0][i] = (float)(short)(b[0] | b[1] << 8) / 32768.0f;
            }
            vorbis_analysis_wrote(&vd, (int)n);
            done += n;
        }
        while (vorbis_analysis_blockout(&vd, &vb) == 1) {
            vorbis_analysis(&vb, NULL);
            vorbis_bitrate_addblock(&vb);
            while (vorbis_bitrate_flushpacket(&vd, &op)) {
                ogg_stream_packetin(&os, &op);
                while (!eos && ogg_stream_pageout(&os, &og)) {
                    write_page(out, &og);
                    if (ogg_page_eos(&og)) eos = 1;
                }
            }
        }
    }
    ogg_stream_clear(&os);
    vorbis_block_clear(&vb);
    vorbis_dsp_clear(&vd);
    vorbis_comment_clear(&vc);
    vorbis_info_clear(&vi);
    fclose(out);
    fclose(in);
    return 0;
}
```

- [ ] **Step 2b: Write `tests/fixtures/make_fixtures.sh`**

```sh
#!/bin/sh
# Regenerates tests/fixtures/*.wav|*.ogg. Needs MSYS2 MINGW64 gcc + mingw-w64-x86_64-libvorbis.
set -e
export PATH="/c/msys64/mingw64/bin:$PATH"
cd "$(dirname "$0")"
gcc -O2 -o gen_wav.exe gen_wav.c -lm
gcc -O2 -o make_ogg.exe make_ogg.c -lvorbisenc -lvorbis -logg -lm
./gen_wav.exe ramp ramp_48k.wav 48000 20000
./gen_wav.exe tone tone_44k.wav 44100 88200 440
./make_ogg.exe tone_44k.wav untagged.ogg
./make_ogg.exe tone_44k.wav tagged_start_len.ogg LOOPSTART=22050 LOOPLENGTH=44100
./make_ogg.exe tone_44k.wav tagged_start_end.ogg LOOPSTART=1000 LOOPEND=50000
./make_ogg.exe tone_44k.wav tagged_lowercase.ogg loopstart=500 looplength=1000
./make_ogg.exe tone_44k.wav tagged_bad.ogg LOOPSTART=abc
./make_ogg.exe tone_44k.wav tagged_out_of_range.ogg LOOPSTART=10 LOOPEND=999999999
rm -f gen_wav.exe make_ogg.exe tone_44k.wav
ls -la *.wav *.ogg
```

- [ ] **Step 3: Generate the fixtures**

Run: `sh tests/fixtures/make_fixtures.sh`
Expected: 7 files are listed, each under 200 KB. If `vorbis/vorbisenc.h` is not found, stop and ask the user to install the prerequisites.

- [ ] **Step 4: Write `tests/engine/tinytest.h`**

```c
#ifndef TINYTEST_H
#define TINYTEST_H
#include <stdio.h>
static int tt_fail = 0, tt_count = 0;
#define CHECK(cond) do { ++tt_count; if (!(cond)) { ++tt_fail; \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define TT_DONE() (printf("%d checks, %d failed\n", tt_count, tt_fail), tt_fail ? 1 : 0)
#endif
```

- [ ] **Step 5: Write the failing test `tests/engine/test_looptags.c`**

```c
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
```

- [ ] **Step 6: Add the engine library and test to `CMakeLists.txt` (append)**

```cmake
# ---- engine (no Lua) ----
add_library(lcm_engine STATIC
  engine/lcm_util.c
  engine/lcm_looptags.c
  engine/lcm_audio_impl.c)
target_include_directories(lcm_engine PUBLIC
  ${PROJECT_SOURCE_DIR}/engine
  ${PROJECT_SOURCE_DIR}/third_party/miniaudio
  ${PROJECT_SOURCE_DIR}/third_party/stb_vorbis)
set_source_files_properties(engine/lcm_audio_impl.c PROPERTIES COMPILE_OPTIONS "-w")
if(NOT WIN32)
  target_link_libraries(lcm_engine PUBLIC m dl pthread)
endif()

if(LCM_BUILD_TESTS)
  set(LCM_FIXTURES ${PROJECT_SOURCE_DIR}/tests/fixtures)
  add_executable(test_looptags tests/engine/test_looptags.c)
  target_include_directories(test_looptags PRIVATE tests/engine)
  target_link_libraries(test_looptags PRIVATE lcm_engine)
  add_test(NAME engine.looptags COMMAND test_looptags ${LCM_FIXTURES})
endif()
```

- [ ] **Step 7: Run the build to verify it fails**

Run: `cmake -S . -B build -G Ninja && cmake --build build --target test_looptags`
Expected: FAIL. CMake reports missing sources `engine/lcm_util.c` and the others.

- [ ] **Step 8: Write `engine/lcm_util.h`**

```c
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
```

- [ ] **Step 9: Write `engine/lcm_util.c`**

```c
#include "lcm_util.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

wchar_t *lcm_utf8_to_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)n * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, w, n) <= 0) { free(w); return NULL; }
    return w;
}
#else
#include <time.h>
#endif

FILE *lcm_fopen_utf8(const char *path, const char *mode) {
#ifdef _WIN32
    wchar_t *wp = lcm_utf8_to_wide(path), *wm = lcm_utf8_to_wide(mode);
    FILE *f = (wp && wm) ? _wfopen(wp, wm) : NULL;
    free(wp);
    free(wm);
    return f;
#else
    return fopen(path, mode);
#endif
}

int lcm_has_ext_ci(const char *path, const char *ext) {
    size_t lp = strlen(path), le = strlen(ext);
    if (lp < le) return 0;
    for (size_t i = 0; i < le; ++i)
        if (tolower((unsigned char)path[lp - le + i]) != tolower((unsigned char)ext[i])) return 0;
    return 1;
}

void lcm_errf(char *buf, size_t sz, const char *fmt, ...) {
    if (!buf || !sz) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sz, fmt, ap);
    va_end(ap);
}

void lcm_sleep_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
#endif
}
```

- [ ] **Step 10: Write `engine/lcm_looptags.h`**

```c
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
```

- [ ] **Step 11: Write `engine/lcm_looptags.c`**

```c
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
```

- [ ] **Step 12: Write `engine/lcm_audio_impl.c`**

```c
/* The single translation unit holding the miniaudio and stb_vorbis implementations.
 * stb_vorbis's header part must come before miniaudio so miniaudio enables its Vorbis decoder. */
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
```

- [ ] **Step 13: Build and run the test**

Run: `cmake --build build --target test_looptags && ctest --test-dir build -R engine.looptags --output-on-failure`
Expected: PASS with `16 checks, 0 failed`. If a length check fails because the encoder wrote a different frame count, print `i.length_frames` and investigate before changing any expectation. The fixtures must be exactly 88200 frames.

- [ ] **Step 14: Commit**

```bash
git add CMakeLists.txt engine tests
git commit -m "engine: UTF-8 file helpers, OGG loop-tag probe, test fixtures

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 3: Engine core (device, slots, play/loop/pause/volume, owners)

**Files:**
- Create: `engine/lcm_engine.h`, `engine/lcm_engine.c`, `tests/engine/test_engine.c`
- Modify: `CMakeLists.txt` (add `engine/lcm_engine.c` to `lcm_engine`; add the test)

**Interfaces:**
- Consumes: `lcm_ogg_probe`, `lcm_ogg_info`, `lcm_utf8_to_wide`, `lcm_has_ext_ci`, `lcm_errf`, `lcm_sleep_ms` (Task 2).
- Produces (exact; used by Task 4): everything declared in `lcm_engine.h` below.

- [ ] **Step 1: Write `engine/lcm_engine.h`**

```c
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

#endif
```

- [ ] **Step 2: Write the failing test `tests/engine/test_engine.c`**

```c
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
```

- [ ] **Step 3: Register the test and source in `CMakeLists.txt`**

Change the `add_library(lcm_engine ...)` block to:

```cmake
add_library(lcm_engine STATIC
  engine/lcm_util.c
  engine/lcm_looptags.c
  engine/lcm_engine.c
  engine/lcm_audio_impl.c)
```

Append inside the existing `if(LCM_BUILD_TESTS)` block, after `engine.looptags`:

```cmake
  add_executable(test_engine tests/engine/test_engine.c)
  target_include_directories(test_engine PRIVATE tests/engine)
  target_link_libraries(test_engine PRIVATE lcm_engine)
  add_test(NAME engine.core COMMAND test_engine ${LCM_FIXTURES} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
```

- [ ] **Step 4: Run the build to verify it fails**

Run: `cmake -S . -B build -G Ninja && cmake --build build --target test_engine`
Expected: FAIL. `engine/lcm_engine.c` is missing.

- [ ] **Step 5: Write `engine/lcm_engine.c`**

```c
/* lcm_engine.c - process-wide audio engine for Luacousma (no Lua dependency).
 * Locking: one spinlock guards G (slots, refcount). The audio thread never takes it;
 * it only sets lcm_slot.finished through the end callback. */
#include "lcm_engine.h"
#include "lcm_looptags.h"
#include "lcm_util.h"
#include "miniaudio.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ma_sound *snd;            /* NULL = free slot */
    uint32_t gen;             /* equals lcm_handle.gen while this slot holds that sound */
    const void *owner;
    atomic_int finished;      /* set by the end callback (audio thread) or by stop */
    int paused;
    int looping;
    uint64_t loop_start, loop_end;
    uint32_t file_rate;
    uint64_t length;          /* frames; 0 = unknown */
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
    ma_sound_uninit(s->snd);
    free(s->snd);
    s->snd = NULL;
    s->gen = 0;
    s->owner = NULL;
    G.live--;
}

static void reap_locked(void) {
    if (!G.slots) return;
    for (uint32_t i = 0; i < G.max_sounds; ++i)
        if (G.slots[i].snd && atomic_load(&G.slots[i].finished)) free_slot_locked(&G.slots[i]);
}

static lcm_slot *get_locked(lcm_handle h) {
    if (!G.slots || h.gen == 0 || h.slot >= G.max_sounds) return NULL;
    lcm_slot *s = &G.slots[h.slot];
    if (!s->snd || s->gen != h.gen || atomic_load(&s->finished)) return NULL;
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
            if (G.slots[i].snd) free_slot_locked(&G.slots[i]);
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
        if (!G.slots[i].snd) { idx = i; break; }
    if (idx == UINT32_MAX) {
        lcm_errf(err, errsz, "too many sounds (max_sounds = %u)", G.max_sounds);
        UNLOCK();
        return -1;
    }

    lcm_ogg_info ogg;
    memset(&ogg, 0, sizeof ogg);
    if (lcm_has_ext_ci(path, ".ogg")) lcm_ogg_probe(path, &ogg);

    ma_sound *snd = (ma_sound *)calloc(1, sizeof *snd);
    if (!snd) { lcm_errf(err, errsz, "out of memory"); UNLOCK(); return -1; }
    ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION;
#ifdef _WIN32
    wchar_t *wp = lcm_utf8_to_wide(path);
    ma_result r = wp ? ma_sound_init_from_file_w(&G.engine, wp, flags, NULL, NULL, snd) : MA_INVALID_ARGS;
    free(wp);
#else
    ma_result r = ma_sound_init_from_file(&G.engine, path, flags, NULL, NULL, snd);
#endif
    if (r != MA_SUCCESS) {
        free(snd);
        lcm_errf(err, errsz, "cannot open '%s': %s", path, ma_result_description(r));
        UNLOCK();
        return -1;
    }

    ma_uint32 rate = 0;
    ma_uint64 len = 0;
    ma_sound_get_data_format(snd, NULL, NULL, &rate, NULL, 0);
    ma_sound_get_length_in_pcm_frames(snd, &len);
    if (len == 0 && ogg.ok) len = ogg.length_frames;     /* miniaudio reports 0 for Vorbis */
    if (rate == 0 && ogg.ok) rate = ogg.sample_rate;

    uint64_t ls = 0, le = len;
    if (d.loop) {
        int tag_has_s = 0, tag_has_e = 0;
        uint64_t tag_s = 0, tag_e = 0;
        if (ogg.ok && (ogg.has_loop_start || ogg.has_loop_end)) {
            uint64_t s0 = ogg.has_loop_start ? ogg.loop_start : 0;
            uint64_t e0 = ogg.has_loop_end ? ogg.loop_end : len;
            if (valid_range(s0, e0, len)) {
                tag_has_s = ogg.has_loop_start; tag_s = s0;
                tag_has_e = ogg.has_loop_end;   tag_e = e0;
            } else {
                lcm_errf(warn, warnsz, "ignored loop tags (start %llu, end %llu; length %llu frames); looping whole file",
                         (unsigned long long)s0, (unsigned long long)e0, (unsigned long long)len);
            }
        }
        if (ogg.warning[0] && warn && warnsz && !warn[0]) lcm_errf(warn, warnsz, "%s; looping whole file", ogg.warning);
        ls = d.has_loop_start ? d.loop_start : (tag_has_s ? tag_s : 0);
        le = d.has_loop_end ? d.loop_end : (tag_has_e ? tag_e : len);
        if ((d.has_loop_start || d.has_loop_end) && !valid_range(ls, le, len)) {
            ma_sound_uninit(snd);
            free(snd);
            lcm_errf(err, errsz, "invalid loop points: loop_start=%llu loop_end=%llu (file length %llu frames)",
                     (unsigned long long)ls, (unsigned long long)le, (unsigned long long)len);
            UNLOCK();
            return -1;
        }
        ma_data_source_set_loop_point_in_pcm_frames(ma_sound_get_data_source(snd), ls,
                                                    le == 0 ? ~(ma_uint64)0 : le);
        ma_sound_set_looping(snd, MA_TRUE);
    }

    lcm_slot *sl = &G.slots[idx];
    sl->snd = snd;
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
    ma_sound_set_volume(snd, sl->volume);
    ma_sound_set_end_callback(snd, on_end, sl);
    G.live++;
    if (ma_sound_start(snd) != MA_SUCCESS) {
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
    if (s) { ma_sound_stop(s->snd); atomic_store(&s->finished, 1); }
    reap_locked();
    UNLOCK();
}

void lcm_pause(lcm_handle h) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && !s->paused) { ma_sound_stop(s->snd); s->paused = 1; }
    UNLOCK();
}

void lcm_resume(lcm_handle h) {
    LOCK();
    reap_locked();
    lcm_slot *s = get_locked(h);
    if (s && s->paused) { ma_sound_start(s->snd); s->paused = 0; }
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
    if (s) { s->volume = clampv(v); ma_sound_set_volume(s->snd, s->volume); }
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
    if (s && s->file_rate && ma_sound_get_cursor_in_pcm_frames(s->snd, &cur) == MA_SUCCESS) {
        if (seconds) *seconds = (double)cur / (double)s->file_rate;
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
        if (s->snd && s->owner == owner) { ma_sound_stop(s->snd); atomic_store(&s->finished, 1); }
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
```

- [ ] **Step 6: Build and run the engine tests**

Run: `cmake --build build && ctest --test-dir build -R engine --output-on-failure`
Expected: `engine.looptags` and `engine.core` PASS, the latter ending in `N checks, 0 failed`. If a frame-sequence check fails, read the printed `frame/got/expected` line. Do not loosen tolerances beyond the ones in the Global Constraints and the decisions section without asking.

- [ ] **Step 7: Commit**

```bash
git add CMakeLists.txt engine tests/engine
git commit -m "engine: streaming playback, loop points, pause/volume, owners, hard sound cap

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 4: Lua binding and the three module variants

**Files:**
- Create: `lua/lcm_lua.c`, `tests/lua/test_api.lua`, `tests/lua/test_unload.lua`, `tests/check_dll.cmake`, `THIRD_PARTY_NOTICES.md`
- Modify: `CMakeLists.txt` (append)

**Interfaces:**
- Consumes: all of `lcm_engine.h` (Task 3); CMake targets `lua547_core`, `lua_static`, `lcm_engine`.
- Produces: `build/dist/mgba/luacousma.dll`, `build/dist/bizhawk/luacousma.dll`, `build/dist/generic/luacousma.dll`. Lua API: `luacousma.open/close/play/set_volume/get_volume/stop_all/version/_pump/_live`; sound methods `stop/pause/resume/state/is_playing/set_volume/get_volume/position/length/loop_points`.

- [ ] **Step 1: Write the failing Lua API test `tests/lua/test_api.lua`**

```lua
-- Luacousma API test. Run: <lua> tests/lua/test_api.lua <fixtures_dir>   (LUA_CPATH_5_4 points at the DLL)
local fixtures = assert(arg and arg[1], "usage: test_api.lua <fixtures_dir>")
local lcm = require("luacousma")
local fails, count = 0, 0
local function check(name, cond, extra)
  count = count + 1
  if not cond then fails = fails + 1; print("FAIL " .. name .. " " .. tostring(extra or "")) end
end
local function f(name) return fixtures .. "/" .. name end

check("version", lcm.version():match("^luacousma 0%.1%.0 %(Lua 5%.4%.%d+ %a+%)$") ~= nil, lcm.version())

-- misuse raises
check("max_sounds 0 raises", not pcall(lcm.open, { max_sounds = 0 }))
check("max_sounds 70000 raises", not pcall(lcm.open, { max_sounds = 70000 }))
check("max_sounds 2.5 raises", not pcall(lcm.open, { max_sounds = 2.5 }))
check("bad backend raises", not pcall(lcm.open, { backend = "bogus" }))
check("sample_rate 100 raises", not pcall(lcm.open, { sample_rate = 100 }))
check("open needs a table", not pcall(lcm.open, 5))
check("play needs a path", not pcall(lcm.play))
check("negative loop_start raises", not pcall(lcm.play, f("ramp_48k.wav"), { loop = true, loop_start = -1 }))
check("non-number volume raises", not pcall(lcm.play, f("ramp_48k.wav"), { volume = "loud" }))
check("_pump before open raises", not pcall(lcm._pump, 10))

check("open nodevice", lcm.open { backend = "nodevice", sample_rate = 48000, max_sounds = 4 } == true)
check("open again is ok", lcm.open() == true)

local s, err = lcm.play(f("does_not_exist.ogg"))
check("missing file -> nil, msg", s == nil and type(err) == "string" and err:find("cannot open", 1, true) ~= nil, err)

-- one-shot lifecycle
local s1 = assert(lcm.play(f("ramp_48k.wav")))
check("playing", s1:state() == "playing" and s1:is_playing())
check("length", math.abs(s1:length() - 20000 / 48000) < 1e-9, s1:length())
check("no loop points", s1:loop_points() == nil)
local n, peak = lcm._pump(4800)
check("pump", n == 4800 and peak > 0, tostring(n) .. " " .. tostring(peak))
check("position", math.abs(s1:position() - 4800 / 48000) < 0.002, s1:position())
lcm._pump(20000)
check("one-shot ends", s1:state() == "stopped" and not s1:is_playing())
check("stale getters nil", s1:position() == nil and s1:length() == nil and s1:get_volume() == nil)
check("tostring", tostring(s1):find("stopped", 1, true) ~= nil, tostring(s1))

-- pause / resume
local s2 = assert(lcm.play(f("ramp_48k.wav"), { loop = true }))
lcm._pump(2400)
s2:pause()
local p = s2:position()
check("paused", s2:state() == "paused" and not s2:is_playing())
lcm._pump(2400)
check("paused position frozen", s2:position() == p)
s2:resume()
lcm._pump(2400)
check("resumed", s2:state() == "playing" and s2:position() > p)
local a, b = s2:loop_points()
check("whole-file loop points", a == 0 and b == 20000, tostring(a) .. "," .. tostring(b))

-- volume
s2:set_volume(9); check("volume clamp high", s2:get_volume() == 4)
s2:set_volume(0.25); check("volume set", s2:get_volume() == 0.25)
lcm.set_volume(0.5); check("master volume", lcm.get_volume() == 0.5)
lcm.set_volume(1)

-- loop points: tags, argument override
local s3, w3 = lcm.play(f("tagged_start_len.ogg"), { loop = true })
a, b = s3:loop_points()
check("tags", w3 == nil and a == 22050 and b == 66150, tostring(a) .. "," .. tostring(b))
local s4 = assert(lcm.play(f("tagged_start_len.ogg"), { loop = true, loop_end = 40000 }))
a, b = s4:loop_points()
check("arg overrides end", a == 22050 and b == 40000, tostring(a) .. "," .. tostring(b))

-- warnings and the hard cap (live: s2, s3, s4)
local s5, w5 = lcm.play(f("tagged_out_of_range.ogg"), { loop = true })
check("bad tags warn", s5 ~= nil and type(w5) == "string" and w5:find("ignored loop tags", 1, true) ~= nil, w5)
local s6, e6 = lcm.play(f("ramp_48k.wav"))
check("cap enforced", s6 == nil and tostring(e6):find("too many sounds (max_sounds = 4)", 1, true) ~= nil, e6)
s5:stop()
check("stop", s5:state() == "stopped")
local s7, e7 = lcm.play(f("ramp_48k.wav"), { loop = true, loop_start = 5000, loop_end = 1000 })
check("invalid loop args", s7 == nil and tostring(e7):find("invalid loop points", 1, true) ~= nil, e7)

-- fire-and-forget survives garbage collection
do local tmp = assert(lcm.play(f("ramp_48k.wav"), { loop = true })) end
collectgarbage("collect")
check("fire-and-forget alive", lcm._live() == 4, lcm._live())

lcm.stop_all()
check("stop_all", lcm._live() == 0 and s2:state() == "stopped" and s3:state() == "stopped")
lcm.close()
check("stale after close", s4:state() == "stopped")
check("_pump after close raises", not pcall(lcm._pump, 10))

print(("%d checks, %d failed"):format(count, fails))
if fails > 0 then os.exit(1) end
print("ALL PASSED")
```

- [ ] **Step 2: Write `tests/lua/test_unload.lua`**

```lua
-- Exits with a live audio thread and WITHOUT close(): lua_close() must run luacousma's guard finalizer
-- (stop audio, join thread) before Lua unloads the DLL. A crash or hang here is a failure.
local fixtures = assert(arg and arg[1], "usage: test_unload.lua <fixtures_dir>")
local lcm = require("luacousma")
assert(lcm.open { backend = "null" })
local s = assert(lcm.play(fixtures .. "/tagged_start_len.ogg", { loop = true }))
local t = os.clock()
while os.clock() - t < 0.3 do end
assert(s:is_playing())
print("UNLOAD-TEST: exiting with audio running")
```

- [ ] **Step 3: Write `tests/check_dll.cmake`**

```cmake
# Verifies a built module: imports only from ALLOWED (comma-separated) and exports exactly luaopen_luacousma.
# Usage: cmake -DOBJDUMP=<objdump> -DDLL=<file> -DALLOWED=KERNEL32.dll,msvcrt.dll -P check_dll.cmake
string(REPLACE "," ";" allowed "${ALLOWED}")
execute_process(COMMAND ${OBJDUMP} -p ${DLL} OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "objdump failed on ${DLL}")
endif()
string(REGEX MATCHALL "DLL Name: [^\r\n]+" names "${out}")
foreach(n IN LISTS names)
  string(REPLACE "DLL Name: " "" n "${n}")
  string(STRIP "${n}" n)
  list(FIND allowed "${n}" i)
  if(i EQUAL -1)
    message(FATAL_ERROR "${DLL} imports a non-allowed DLL: ${n}")
  endif()
endforeach()
string(REGEX MATCHALL "\\[ *[0-9]+\\] \\+base\\[ *[0-9]+\\] +[0-9a-f]+ [A-Za-z_0-9]+" exports "${out}")
list(LENGTH exports n_exp)
if(NOT n_exp EQUAL 1 OR NOT exports MATCHES "luaopen_luacousma")
  message(FATAL_ERROR "${DLL} must export only luaopen_luacousma, found ${n_exp}: ${exports}")
endif()
message(STATUS "${DLL}: imports OK, exports only luaopen_luacousma")
```

- [ ] **Step 4: Append the module variants and tests to `CMakeLists.txt`**

```cmake
# ---- Lua module variants (all named luacousma.dll) ----
function(lcm_add_module target variant)
  add_library(${target} SHARED lua/lcm_lua.c)
  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME luacousma PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/${variant}
    LIBRARY_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/${variant}
    C_VISIBILITY_PRESET hidden)
  target_compile_definitions(${target} PRIVATE LCM_VARIANT="${variant}")
  target_link_libraries(${target} PRIVATE lcm_engine)
  target_link_options(${target} PRIVATE -static-libgcc)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${LCM_DIST_DIR}/${variant}/THIRD_PARTY_NOTICES.md)
endfunction()

lcm_add_module(luacousma-mgba mgba)
target_link_libraries(luacousma-mgba PRIVATE lua547_core)
target_compile_definitions(luacousma-mgba PRIVATE LCM_LUA_EMBEDDED)

if(LCM_BUILD_BIZHAWK)
  set(LCM_BIZHAWK_DIR ${PROJECT_SOURCE_DIR}/third_party/bizhawk-lua-5.4.4)
  lcm_add_module(luacousma-bizhawk bizhawk)
  target_include_directories(luacousma-bizhawk PRIVATE ${LCM_BIZHAWK_DIR}/include)
  # Import library generated from the export list; BizHawk's lua54.dll itself is not part of the repo.
  find_program(LCM_DLLTOOL dlltool REQUIRED)
  set(LCM_BIZHAWK_IMPLIB ${CMAKE_BINARY_DIR}/liblua54_bizhawk.dll.a)
  add_custom_command(OUTPUT ${LCM_BIZHAWK_IMPLIB}
    COMMAND ${LCM_DLLTOOL} -d ${LCM_BIZHAWK_DIR}/lua54.def -D lua54.dll -l ${LCM_BIZHAWK_IMPLIB}
    DEPENDS ${LCM_BIZHAWK_DIR}/lua54.def
    COMMENT "Generating BizHawk lua54 import library")
  add_custom_target(lua54_bizhawk_implib DEPENDS ${LCM_BIZHAWK_IMPLIB})
  add_dependencies(luacousma-bizhawk lua54_bizhawk_implib)
  target_link_libraries(luacousma-bizhawk PRIVATE ${LCM_BIZHAWK_IMPLIB})
endif()

if(LCM_BUILD_GENERIC)
  # Prefer a versioned lua5.4/ header dir: MSYS2 can have Lua 5.5 (package "lua") in include/ at the same time.
  find_path(LCM_SYSLUA_ROOT NAMES lua5.4/lua.h)
  if(LCM_SYSLUA_ROOT)
    set(LCM_SYSLUA_INCLUDE ${LCM_SYSLUA_ROOT}/lua5.4)
  else()
    find_path(LCM_SYSLUA_INCLUDE lua.h)
  endif()
  find_library(LCM_SYSLUA_LIB NAMES lua5.4 lua54 NAMES_PER_DIR)
  find_program(LCM_SYSLUA_EXE NAMES lua5.4 lua54 NAMES_PER_DIR)
  set(LCM_SYSLUA_OK FALSE)
  if(LCM_SYSLUA_INCLUDE AND LCM_SYSLUA_LIB)
    file(STRINGS ${LCM_SYSLUA_INCLUDE}/lua.h _ver REGEX "#define LUA_VERSION_NUM[ \t]+504")
    if(_ver)
      set(LCM_SYSLUA_OK TRUE)
    endif()
  endif()
  if(LCM_SYSLUA_OK)
    lcm_add_module(luacousma-generic generic)
    target_include_directories(luacousma-generic PRIVATE ${LCM_SYSLUA_INCLUDE})
    target_link_libraries(luacousma-generic PRIVATE ${LCM_SYSLUA_LIB})
  else()
    message(WARNING "System Lua 5.4 not found; luacousma-generic is skipped")
  endif()
endif()

if(LCM_BUILD_TESTS)
  find_program(LCM_OBJDUMP objdump REQUIRED)
  add_test(NAME lua.api.mgba COMMAND lua_static ${PROJECT_SOURCE_DIR}/tests/lua/test_api.lua ${LCM_FIXTURES})
  set_tests_properties(lua.api.mgba PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/mgba/?.dll")
  add_test(NAME lua.unload.mgba COMMAND lua_static ${PROJECT_SOURCE_DIR}/tests/lua/test_unload.lua ${LCM_FIXTURES})
  set_tests_properties(lua.unload.mgba PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/mgba/?.dll" TIMEOUT 30)
  add_test(NAME dll.mgba COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
    -DDLL=${LCM_DIST_DIR}/mgba/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll
    -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  if(TARGET luacousma-bizhawk)
    add_test(NAME dll.bizhawk COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
      -DDLL=${LCM_DIST_DIR}/bizhawk/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll,lua54.dll
      -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  endif()
  if(TARGET luacousma-generic AND LCM_SYSLUA_EXE)
    add_test(NAME lua.api.generic COMMAND ${LCM_SYSLUA_EXE} ${PROJECT_SOURCE_DIR}/tests/lua/test_api.lua ${LCM_FIXTURES})
    set_tests_properties(lua.api.generic PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/generic/?.dll")
    add_test(NAME lua.unload.generic COMMAND ${LCM_SYSLUA_EXE} ${PROJECT_SOURCE_DIR}/tests/lua/test_unload.lua ${LCM_FIXTURES})
    set_tests_properties(lua.unload.generic PROPERTIES ENVIRONMENT "LUA_CPATH_5_4=${LCM_DIST_DIR}/generic/?.dll" TIMEOUT 30)
    add_test(NAME dll.generic COMMAND ${CMAKE_COMMAND} -DOBJDUMP=${LCM_OBJDUMP}
      -DDLL=${LCM_DIST_DIR}/generic/luacousma.dll -DALLOWED=KERNEL32.dll,msvcrt.dll,lua54.dll
      -P ${PROJECT_SOURCE_DIR}/tests/check_dll.cmake)
  endif()
endif()
```

- [ ] **Step 4b: Write `THIRD_PARTY_NOTICES.md`**

Paste the Lua notice verbatim from `third_party/lua-5.4.7/LICENSE`, where the block below says so.

````markdown
# Third-party notices

Luacousma itself is distributed under the zlib license (see `LICENSE` in the source repository).
These binaries contain or are built against the following third-party software.

## Lua 5.4 (MIT license)
The mGBA variant (and `selftest/dualvm.dll`) contains Lua 5.4.7. The BizHawk and generic variants are
compiled against the Lua 5.4 headers.

<paste the full text of third_party/lua-5.4.7/LICENSE here: "Copyright (C) 1994-2024 Lua.org, PUC-Rio." and the MIT permission notice>

## miniaudio
Used under its public-domain dedication (Unlicense); MIT No Attribution is the alternative.
https://github.com/mackron/miniaudio. No notice is required; it's credited here as a courtesy.

## stb_vorbis
Used under its public-domain dedication (Unlicense); MIT is the alternative.
https://github.com/nothings/stb. No notice is required; it's credited here as a courtesy.

## GCC runtime support (libgcc, statically linked)
Covered by the GCC Runtime Library Exception, which allows use in software under any license.
````

- [ ] **Step 5: Run the build to verify it fails**

Run: `cmake -S . -B build -G Ninja`
Expected: FAIL, because CMake cannot find `lua/lcm_lua.c`. Also check the configure output: it must **not** print "System Lua 5.4 not found". On this machine, MSYS2 provides `/mingw64/include/lua5.4/lua.h`, `/mingw64/lib/liblua5.4.dll.a` (imports `lua54.dll`) and `/mingw64/bin/lua5.4.exe`. Lua 5.5 is also installed, with its headers in `/mingw64/include`, and must not be picked. If generic is skipped, print `LCM_SYSLUA_INCLUDE`, `LCM_SYSLUA_LIB` and `LCM_SYSLUA_EXE` from the CMake cache (`grep LCM_SYSLUA build/CMakeCache.txt`). The headers must be 5.4: the CMake check rejects 5.5's `LUA_VERSION_NUM 505`.

- [ ] **Step 6: Write `lua/lcm_lua.c`**

```c
/* lcm_lua.c - Lua 5.4 binding for Luacousma (require "luacousma"). */
#include "lauxlib.h"
#include "lcm_engine.h"
#include "lua.h"
#include <string.h>

#ifndef LCM_VARIANT
#define LCM_VARIANT "generic"
#endif
#ifdef LCM_LUA_EMBEDDED
#define LCM_LUA_KIND "embedded"
#else
#define LCM_LUA_KIND "linked"
#endif
#ifdef _WIN32
#define LCM_EXPORT __declspec(dllexport)
#else
#define LCM_EXPORT __attribute__((visibility("default")))
#endif

#define SOUND_MT  "luacousma.sound"
#define GUARD_KEY "luacousma.guard"

typedef struct { int acquired; } lcm_guard;      /* one per Lua state; its address is the owner key */
typedef struct { lcm_handle h; } lcm_sound_ud;

static lcm_guard *guard(lua_State *L) {
    lua_getfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    lcm_guard *g = (lcm_guard *)lua_touserdata(L, -1);
    lua_pop(L, 1);
    return g;
}

/* Runs when the Lua state closes (script stop/reload). Finalizers run in reverse creation order and
 * the guard is created after package's CLIBS table, so audio is fully stopped before the DLL unloads. */
static int guard_gc(lua_State *L) {
    lcm_guard *g = (lcm_guard *)lua_touserdata(L, 1);
    if (g && g->acquired) {
        g->acquired = 0;
        lcm_stop_owner(g);
        lcm_engine_release();
    }
    return 0;
}

static int ensure_open(lua_State *L, const lcm_open_opts *o, char *err, size_t errsz) {
    lcm_guard *g = guard(L);
    if (g->acquired) return 0;
    if (lcm_engine_acquire(o, err, errsz) != 0) return -1;
    g->acquired = 1;
    return 0;
}

/* Optional integer field of the table at index t; raises unless an integer in [lo, hi]. */
static int opt_int(lua_State *L, int t, const char *name, lua_Integer lo, lua_Integer hi, lua_Integer *out) {
    lua_getfield(L, t, name);
    int present = !lua_isnil(L, -1);
    if (present) {
        int isint = 0;
        lua_Integer v = lua_tointegerx(L, -1, &isint);
        if (!isint || v < lo || v > hi)
            return luaL_error(L, "luacousma: '%s' must be an integer in %I..%I", name, lo, hi);
        *out = v;
    }
    lua_pop(L, 1);
    return present;
}

static int push_fail(lua_State *L, const char *msg) {
    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

/* ---- module functions ---- */

static int l_open(lua_State *L) {
    lcm_open_opts o;
    memset(&o, 0, sizeof o);
    if (!lua_isnoneornil(L, 1)) {
        lua_Integer v;
        luaL_checktype(L, 1, LUA_TTABLE);
        if (opt_int(L, 1, "sample_rate", 8000, 384000, &v)) o.sample_rate = (uint32_t)v;
        if (opt_int(L, 1, "max_sounds", 1, LCM_MAX_SOUNDS_LIMIT, &v)) o.max_sounds = (uint32_t)v;
        lua_getfield(L, 1, "backend");
        if (!lua_isnil(L, -1)) {
            const char *b = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            if (strcmp(b, "default") == 0) o.backend = LCM_BACKEND_DEFAULT;
            else if (strcmp(b, "null") == 0) o.backend = LCM_BACKEND_NULL;
            else if (strcmp(b, "nodevice") == 0) o.backend = LCM_BACKEND_NODEVICE;
            else return luaL_error(L, "luacousma: 'backend' must be \"default\", \"null\" or \"nodevice\"");
        }
        lua_pop(L, 1);
    }
    char err[LCM_ERRSZ];
    if (ensure_open(L, &o, err, sizeof err) != 0) return push_fail(L, err);
    lua_pushboolean(L, 1);
    return 1;
}

static int l_close(lua_State *L) {
    lcm_guard *g = guard(L);
    if (g->acquired) {
        g->acquired = 0;
        lcm_stop_owner(g);
        lcm_engine_release();
    }
    return 0;
}

static int l_play(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    lcm_play_opts o;
    memset(&o, 0, sizeof o);
    o.volume = 1.0f;
    if (!lua_isnoneornil(L, 2)) {
        lua_Integer v;
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "loop");
        o.loop = lua_toboolean(L, -1);
        lua_pop(L, 1);
        if (opt_int(L, 2, "loop_start", 0, LUA_MAXINTEGER, &v)) { o.has_loop_start = 1; o.loop_start = (uint64_t)v; }
        if (opt_int(L, 2, "loop_end", 0, LUA_MAXINTEGER, &v)) { o.has_loop_end = 1; o.loop_end = (uint64_t)v; }
        lua_getfield(L, 2, "volume");
        if (!lua_isnil(L, -1)) {
            if (lua_type(L, -1) != LUA_TNUMBER) return luaL_error(L, "luacousma: 'volume' must be a number");
            o.volume = (float)lua_tonumber(L, -1);
        }
        lua_pop(L, 1);
    }
    char err[LCM_ERRSZ], warn[LCM_ERRSZ];
    if (ensure_open(L, NULL, err, sizeof err) != 0) return push_fail(L, err);
    o.owner = guard(L);
    lcm_handle h;
    if (lcm_play(path, &o, &h, err, sizeof err, warn, sizeof warn) != 0) return push_fail(L, err);
    lcm_sound_ud *u = (lcm_sound_ud *)lua_newuserdatauv(L, sizeof *u, 0);
    u->h = h;
    luaL_setmetatable(L, SOUND_MT);
    if (warn[0]) { lua_pushstring(L, warn); return 2; }
    return 1;
}

static int l_stop_all(lua_State *L) { lcm_stop_owner(guard(L)); return 0; }
static int l_set_volume(lua_State *L) { lcm_set_master_volume((float)luaL_checknumber(L, 1)); return 0; }
static int l_get_volume(lua_State *L) { lua_pushnumber(L, lcm_get_master_volume()); return 1; }

static int l_version(lua_State *L) {
    lua_pushstring(L, "luacousma " LCM_VERSION " (" LUA_RELEASE " " LCM_LUA_KIND ")");
    return 1;
}

/* test hooks (nodevice backend) */
static int l_pump(lua_State *L) {
    lua_Integer n = luaL_checkinteger(L, 1);
    float peak = 0.0f;
    int64_t got = n > 0 ? lcm_engine_pump((uint64_t)n, &peak) : -1;
    if (got < 0) return luaL_error(L, "luacousma: _pump needs an open 'nodevice' engine and a positive frame count");
    lua_pushinteger(L, (lua_Integer)got);
    lua_pushnumber(L, peak);
    return 2;
}
static int l_live(lua_State *L) { lua_pushinteger(L, (lua_Integer)lcm_live_count()); return 1; }

/* ---- sound methods ---- */

static lcm_handle checkh(lua_State *L) { return ((lcm_sound_ud *)luaL_checkudata(L, 1, SOUND_MT))->h; }
static const char *const STATE_NAMES[] = { "stopped", "playing", "paused" };

static int s_stop(lua_State *L) { lcm_stop(checkh(L)); return 0; }
static int s_pause(lua_State *L) { lcm_pause(checkh(L)); return 0; }
static int s_resume(lua_State *L) { lcm_resume(checkh(L)); return 0; }
static int s_state(lua_State *L) { lua_pushstring(L, STATE_NAMES[lcm_get_state(checkh(L))]); return 1; }
static int s_is_playing(lua_State *L) { lua_pushboolean(L, lcm_get_state(checkh(L)) == LCM_PLAYING); return 1; }

static int s_set_volume(lua_State *L) {
    lcm_handle h = checkh(L);
    lcm_set_volume(h, (float)luaL_checknumber(L, 2));
    return 0;
}

static int s_get_volume(lua_State *L) {
    float v;
    if (lcm_get_volume(checkh(L), &v)) lua_pushnumber(L, v); else lua_pushnil(L);
    return 1;
}

static int s_position(lua_State *L) {
    double s;
    if (lcm_get_position(checkh(L), &s)) lua_pushnumber(L, s); else lua_pushnil(L);
    return 1;
}

static int s_length(lua_State *L) {
    double s;
    if (lcm_get_length(checkh(L), &s)) lua_pushnumber(L, s); else lua_pushnil(L);
    return 1;
}

static int s_loop_points(lua_State *L) {
    uint64_t a, b;
    if (lcm_get_loop_points(checkh(L), &a, &b)) {
        lua_pushinteger(L, (lua_Integer)a);
        lua_pushinteger(L, (lua_Integer)b);
    } else {
        lua_pushnil(L);
        lua_pushnil(L);
    }
    return 2;
}

static int s_tostring(lua_State *L) {
    lua_pushfstring(L, "luacousma.sound (%s)", STATE_NAMES[lcm_get_state(checkh(L))]);
    return 1;
}

static const luaL_Reg module_funcs[] = {
    { "open", l_open }, { "close", l_close }, { "play", l_play }, { "stop_all", l_stop_all },
    { "set_volume", l_set_volume }, { "get_volume", l_get_volume }, { "version", l_version },
    { "_pump", l_pump }, { "_live", l_live }, { NULL, NULL }
};

static const luaL_Reg sound_methods[] = {
    { "stop", s_stop }, { "pause", s_pause }, { "resume", s_resume }, { "state", s_state },
    { "is_playing", s_is_playing }, { "set_volume", s_set_volume }, { "get_volume", s_get_volume },
    { "position", s_position }, { "length", s_length }, { "loop_points", s_loop_points }, { NULL, NULL }
};

LCM_EXPORT int luaopen_luacousma(lua_State *L) {
    lua_getglobal(L, "_VERSION");
    const char *v = lua_tostring(L, -1);
    if (!v || strcmp(v, "Lua 5.4") != 0)
        return luaL_error(L, "luacousma (%s build) requires Lua 5.4, found %s; see README \"Rebuilding\"",
                          LCM_VARIANT, v ? v : "unknown");
    lua_pop(L, 1);

    lua_getfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lcm_guard *g = (lcm_guard *)lua_newuserdatauv(L, sizeof *g, 0);
        g->acquired = 0;
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, guard_gc);
        lua_setfield(L, -2, "__gc");
        lua_setmetatable(L, -2);
        lua_setfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    } else {
        lua_pop(L, 1);
    }

    if (luaL_newmetatable(L, SOUND_MT)) {
        luaL_newlib(L, sound_methods);
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, s_tostring);
        lua_setfield(L, -2, "__tostring");
    }
    lua_pop(L, 1);

    luaL_newlib(L, module_funcs);
    return 1;
}
```

- [ ] **Step 7: Build all variants and run every test**

Run: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`
Also check `ls build/dist/*/THIRD_PARTY_NOTICES.md`: one file per variant.
Expected: all tests pass. These are `engine.looptags`, `engine.core`, `lua.api.mgba`, `lua.unload.mgba`, `dll.mgba`, `dll.bizhawk`, `lua.api.generic`, `lua.unload.generic` and `dll.generic`. The api tests print `ALL PASSED`. If `dll.generic` fails because the MSYS2 Lua DLL has another name (check with `objdump -p build/dist/generic/luacousma.dll | grep "DLL Name"`), put that exact name into `-DALLOWED` for `dll.generic` only.

- [ ] **Step 8: Commit**

```bash
git add CMakeLists.txt lua tests/lua tests/check_dll.cmake THIRD_PARTY_NOTICES.md
git commit -m "lua: luacousma binding with guard finalizer; mgba/bizhawk/generic variants

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 5: Shipped dual-VM self-test

**Files:**
- Create: `tests/selftest/dualvm.c`, `tests/selftest/test_dualvm.lua` (copied from the spike)
- Modify: `CMakeLists.txt` (append)

**Interfaces:**
- Consumes: `lua547_core`, `lua_static`.
- Produces: `build/dist/mgba/selftest/dualvm.dll` and `build/dist/mgba/selftest/test_dualvm.lua`, runnable by users inside mGBA. Test `selftest.dualvm`.

- [ ] **Step 1: Copy the test suite from the spike**

```bash
mkdir -p tests/selftest
cp $SPIKE_DIR/dualvm/dualvm.c $SPIKE_DIR/dualvm/test_dualvm.lua tests/selftest/
```

- [ ] **Step 2: Append to `CMakeLists.txt`**

```cmake
# ---- shipped self-test: verifies an embedded Lua 5.4.7 core works on the host's Lua state ----
add_library(lcm_selftest_dualvm SHARED tests/selftest/dualvm.c)
set_target_properties(lcm_selftest_dualvm PROPERTIES
  OUTPUT_NAME dualvm PREFIX ""
  RUNTIME_OUTPUT_DIRECTORY ${LCM_DIST_DIR}/mgba/selftest)
target_link_libraries(lcm_selftest_dualvm PRIVATE lua547_core)
target_link_options(lcm_selftest_dualvm PRIVATE -static-libgcc)
configure_file(tests/selftest/test_dualvm.lua ${LCM_DIST_DIR}/mgba/selftest/test_dualvm.lua COPYONLY)
configure_file(THIRD_PARTY_NOTICES.md ${LCM_DIST_DIR}/mgba/selftest/THIRD_PARTY_NOTICES.md COPYONLY)
if(LCM_BUILD_TESTS)
  add_test(NAME selftest.dualvm COMMAND lua_static ${LCM_DIST_DIR}/mgba/selftest/test_dualvm.lua)
  set_tests_properties(selftest.dualvm PROPERTIES PASS_REGULAR_EXPRESSION "ALL PASSED" FAIL_REGULAR_EXPRESSION "FAIL")
endif()
```

- [ ] **Step 3: Build and run**

Run: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build -R selftest --output-on-failure`
Expected: PASS. The output contains 12 `ok` lines and `ALL PASSED`.

- [ ] **Step 4: Commit**

```bash
git add CMakeLists.txt tests/selftest
git commit -m "test: ship the dual-VM self-test with the mGBA variant

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 6: Emulator host tests (mGBA automated, BizHawk automated)

**Files:**
- Create: `tests/hosts/host_test.lua`, `tests/hosts/run_mgba.sh`, `tests/hosts/run_bizhawk.sh`

**Interfaces:**
- Consumes: `build/dist/mgba/luacousma.dll`, `build/dist/bizhawk/luacousma.dll`, `tests/fixtures/*`.
- Produces: `build/hosttest/<host>/host_result.txt`, ending with `RESULT: ALL PASSED` or `RESULT: FAILURES n`.

- [ ] **Step 1: Write `tests/hosts/host_test.lua`**

```lua
-- Luacousma host test: runs inside mGBA (frame callbacks) or BizHawk (emu.frameadvance loop).
-- Staged by run_mgba.sh / run_bizhawk.sh next to luacousma.dll and fixtures/.
local is_mgba = (callbacks ~= nil and console ~= nil)
local is_bizhawk = (client ~= nil and emu ~= nil and emu.frameadvance ~= nil)

local src = debug.getinfo(1, "S").source:gsub("^@", "")
local dir = src:match("^(.*)[/\\][^/\\]*$") or "."
package.cpath = dir .. "/?.dll;" .. package.cpath

local out = io.open(dir .. "/host_result.txt", "w")
local function log(s)
  if is_mgba then console:log(s) else print(s) end
  if out then out:write(s, "\n"); out:flush() end
end

local fails = 0
local function check(name, cond, extra)
  if cond then log("ok   " .. name)
  else fails = fails + 1; log("FAIL " .. name .. " " .. tostring(extra or "")) end
end
local function wait(frames) coroutine.yield(frames) end

local function run()
  log("script dir: " .. dir)
  local okreq, lcm = pcall(require, "luacousma")
  if not okreq then fails = fails + 1; log("FAIL require: " .. tostring(lcm)); return end
  log("host: " .. (is_mgba and "mGBA" or "BizHawk") .. " | " .. lcm.version())

  local okbad, errbad = pcall(lcm.open, { max_sounds = 0 })
  check("module error is catchable by host pcall", not okbad and tostring(errbad):find("max_sounds", 1, true) ~= nil, errbad)

  local opened, oerr = lcm.open()
  check("open default device", opened == true, oerr)
  if not opened then return end

  local s, w = lcm.play(dir .. "/fixtures/tagged_start_len.ogg", { loop = true, volume = 0.3 })
  check("play tagged ogg", s ~= nil and w == nil, w)
  if not s then return end
  local ls, le = s:loop_points()
  check("loop points from tags", ls == 22050 and le == 66150, tostring(ls) .. "," .. tostring(le))

  wait(30)
  check("playing after 30 frames", s:is_playing())
  local p1 = s:position()
  check("position advances", p1 ~= nil and p1 > 0.1, p1)

  s:pause()
  local pp = s:position()
  wait(20)
  check("paused holds position", s:state() == "paused" and math.abs(s:position() - pp) < 0.05)
  s:resume()
  wait(20)
  check("resume advances", s:is_playing() and s:position() > pp)

  wait(150)   -- ~2.5 s: crosses the loop end (66150 frames = 1.5 s) at least once
  check("still playing across the loop", s:is_playing())

  local m, merr = lcm.play(dir .. "/fixtures/missing.ogg")
  check("missing file -> nil, msg", m == nil and type(merr) == "string", merr)

  local one = lcm.play(dir .. "/fixtures/ramp_48k.wav", { volume = 0.0 })
  check("one-shot started", one ~= nil and one:is_playing())
  wait(60)    -- 1 s > 0.42 s
  check("one-shot finished", one ~= nil and one:state() == "stopped")

  s:stop()
  check("stop", s:state() == "stopped")
  lcm.close()
end

local co = coroutine.create(run)
local function finish()
  log(fails == 0 and "RESULT: ALL PASSED" or ("RESULT: FAILURES " .. fails))
  if out then out:close(); out = nil end
end
local function step()
  local ok, n = coroutine.resume(co)
  if not ok then fails = fails + 1; log("FAIL error: " .. tostring(n)) end
  if coroutine.status(co) == "dead" then finish(); return nil end
  return n or 0
end

if is_bizhawk then
  local n = step()
  while n do
    for _ = 1, n do emu.frameadvance() end
    n = step()
  end
  client.exit()
elseif is_mgba then
  local remaining, id = 0, nil
  id = callbacks:add("frame", function()
    if remaining > 0 then remaining = remaining - 1; return end
    local n = step()
    if n then remaining = n else callbacks:remove(id) end
  end)
else
  log("FAIL unknown host")
  finish()
end
```

- [ ] **Step 2: Write `tests/hosts/run_mgba.sh`**

```sh
#!/bin/sh
# Usage: tests/hosts/run_mgba.sh <path/to/mGBA.exe (0.11+, supports --script)> <path/to/rom.gba>
# Stages the mGBA variant + test, starts mGBA, waits for the result, then stops ONLY that mGBA process.
set -e
EMU="$1"; ROM="$2"
[ -x "$EMU" ] && [ -f "$ROM" ] || { echo "usage: $0 <mGBA.exe> <rom>"; exit 2; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$ROOT/build/hosttest/mgba"
rm -rf "$STAGE"; mkdir -p "$STAGE/fixtures"
cp "$ROOT/build/dist/mgba/luacousma.dll" "$ROOT/tests/hosts/host_test.lua" "$STAGE/"
cp "$ROOT"/tests/fixtures/*.wav "$ROOT"/tests/fixtures/*.ogg "$STAGE/fixtures/"
"$EMU" --script "$(cygpath -w "$STAGE/host_test.lua")" "$(cygpath -w "$ROM")" >/dev/null 2>&1 &
PID=$!
for i in $(seq 1 60); do
  if [ -f "$STAGE/host_result.txt" ] && grep -q "^RESULT" "$STAGE/host_result.txt"; then break; fi
  sleep 1
done
kill "$PID" 2>/dev/null || true
cat "$STAGE/host_result.txt" 2>/dev/null || echo "RESULT: no result file (timeout)"
grep -q "^RESULT: ALL PASSED" "$STAGE/host_result.txt"
```

- [ ] **Step 3: Write `tests/hosts/run_bizhawk.sh`**

```sh
#!/bin/sh
# Usage: tests/hosts/run_bizhawk.sh <path/to/EmuHawk.exe> <path/to/rom>
# Stages the BizHawk variant + test, starts EmuHawk with --lua; the script calls client.exit() itself.
# If EmuHawk is still running after the result appears (or on timeout), stops ONLY that process.
set -e
EMU="$1"; ROM="$2"
[ -x "$EMU" ] && [ -f "$ROM" ] || { echo "usage: $0 <EmuHawk.exe> <rom>"; exit 2; }
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$ROOT/build/hosttest/bizhawk"
rm -rf "$STAGE"; mkdir -p "$STAGE/fixtures"
cp "$ROOT/build/dist/bizhawk/luacousma.dll" "$ROOT/tests/hosts/host_test.lua" "$STAGE/"
cp "$ROOT"/tests/fixtures/*.wav "$ROOT"/tests/fixtures/*.ogg "$STAGE/fixtures/"
"$EMU" "--lua=$(cygpath -w "$STAGE/host_test.lua")" "$(cygpath -w "$ROM")" >/dev/null 2>&1 &
PID=$!
for i in $(seq 1 90); do
  if [ -f "$STAGE/host_result.txt" ] && grep -q "^RESULT" "$STAGE/host_result.txt"; then break; fi
  sleep 1
done
sleep 2
kill "$PID" 2>/dev/null || true
cat "$STAGE/host_result.txt" 2>/dev/null || echo "RESULT: no result file (timeout)"
grep -q "^RESULT: ALL PASSED" "$STAGE/host_result.txt"
```

- [ ] **Step 4: Run in mGBA 0.11 dev (automated)**

```bash
sh tests/hosts/run_mgba.sh \
  "$MGBA_DEV_EXE" \
  "$TEST_ROM"
```

Expected: about 15 `ok` lines, then `RESULT: ALL PASSED`; exit code 0. On failure, keep the `host_result.txt` content for the report.

- [ ] **Step 5: Run in BizHawk 2.11.1 (automated attempt)**

```bash
sh tests/hosts/run_bizhawk.sh "$BIZHAWK_DIR/EmuHawk.exe" "$TEST_ROM"
```

Expected: `RESULT: ALL PASSED`. If there's no result file because EmuHawk showed a first-run dialog, or `--lua=` wasn't accepted (check `EmuHawk.exe --help` output for the exact form), **stop and ask the user**. They can run `build/hosttest/bizhawk/host_test.lua` from BizHawk's Lua Console (Tools → Lua Console → Script → Open), then read `build/hosttest/bizhawk/host_result.txt`.

- [ ] **Step 6: Ask the user to run mGBA 0.10.5 manually**

Ask the user to:
1. Open `$MGBA_0105_DIR\mGBA.exe` and load the ROM.
2. Choose Tools → Scripting → File → Load script → `$LCM_REPO\build\hosttest\mgba\host_test.lua`.
3. Report the last line of the console, or of `host_result.txt`.

Ask them to also listen during the test: a quiet 440 Hz tone should loop smoothly. Record each outcome (pass, fail, or not run) for Task 7's tested-versions table.

- [ ] **Step 7: Commit**

```bash
git add tests/hosts
git commit -m "test: mGBA and BizHawk host tests with PID-scoped runners

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

### Task 7: README, LICENSE, example and final verification

**Files:**
- Create: `README.md`, `LICENSE`, `examples/play_music.lua`

**Interfaces:**
- Consumes: Task 6 outcomes for the tested-versions table.

- [ ] **Step 1: Write `LICENSE` (zlib)**

```
Copyright (c) 2026 Append (https://github.com/Appendko)

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

- [ ] **Step 2: Write `examples/play_music.lua`**

```lua
-- examples/play_music.lua - play a looping track with Luacousma.
--   Plain Lua 5.4:  lua examples/play_music.lua path/to/music.ogg   (luacousma.dll on LUA_CPATH)
--   Emulator:       put luacousma.dll and music.ogg next to this script and load it.
local lcm = require("luacousma")

-- Emulators run scripts with their own folder as the working directory, so build paths
-- from this script's folder instead of relying on relative paths.
local here = debug.getinfo(1, "S").source:gsub("^@", ""):match("^(.*)[/\\][^/\\]*$") or "."
local track = (arg and arg[1]) or (here .. "/music.ogg")

local music, msg = lcm.play(track, { loop = true, volume = 0.8 })
if not music then error(msg) end
if msg then print("warning: " .. msg) end
print(lcm.version(), "playing", track, "loop points:", music:loop_points())

-- In plain Lua the script would end (and the music stop) immediately; wait for Enter.
if not (emu or callbacks) then
  print("press Enter to stop")
  io.read()
end
```

- [ ] **Step 3: Write `README.md`**

Fill the tested-versions rows from Task 6's actual outcomes: `pass`, `FAIL (reason)` or `not run`, plus today's date.

````markdown
# Luacousma

Luacousma is a small native Lua 5.4 module for playing audio files from Lua scripts. It streams OGG Vorbis, WAV, FLAC and MP3, and it loops tracks at exact sample positions.

It was built so that **emulator Lua scripts** (mGBA, BizHawk) can silence a game's own music and play replacement music instead. It also works in plain Lua 5.4.

*Acousma* means hearing sounds that aren't there, which is what the player experiences when a script swaps in music the game isn't playing. Luacousma was inspired by [proteaAudio](http://viremo.eludi.net/proteaAudio/) by Gerald Franz, but shares no code with it.

## Install

| Host | Use | Put `luacousma.dll` |
|---|---|---|
| mGBA 0.10.5+ (Windows) | `mgba/luacousma.dll` | next to your script (mGBA's `require` searches the script's folder) |
| BizHawk 2.9–2.11.1 (Windows) | `bizhawk/luacousma.dll` | next to your script, and add the script's folder to `package.cpath` (see the path idiom below) |
| Plain Lua 5.4 (MSYS2) | `generic/luacousma.dll` | anywhere on `LUA_CPATH` |

The variants are **not interchangeable**:
- The mGBA build contains its own copy of Lua 5.4.7, because mGBA doesn't expose its Lua to modules.
- The BizHawk build uses BizHawk's `lua54.dll`.

## Quick start

```lua
local lcm = require("luacousma")
local here = debug.getinfo(1, "S").source:gsub("^@", ""):match("^(.*)[/\\][^/\\]*$") or "."
local bgm, warning = lcm.play(here .. "/music/stage1.ogg", { loop = true })
if not bgm then print("cannot play: " .. warning) end
-- later
bgm:stop()
```

**Paths:** relative paths resolve against the emulator's working folder, not the script's folder. Build paths from `here` as shown. Paths are UTF-8, so Japanese and other non-ASCII file names work. For BizHawk, also add `package.cpath = here .. "/?.dll;" .. package.cpath` before the `require`.

## API

```lua
lcm.open{ sample_rate = 48000, backend = "default", max_sounds = 256 }  -- optional; play() opens with defaults
lcm.close()                     -- stop this script's sounds, release the device
lcm.play(path, { loop = false, loop_start = nil, loop_end = nil, volume = 1.0 })
                                -- -> sound[, warning]   or   nil, message
lcm.set_volume(v); lcm.get_volume()   -- master volume (shared by all scripts in the process)
lcm.stop_all()                  -- stop this script's sounds
lcm.version()                   -- "luacousma 0.1.0 (Lua 5.4.7 embedded)"

sound:stop()  sound:pause()  sound:resume()
sound:state()          -- "playing" | "paused" | "stopped"
sound:is_playing()
sound:set_volume(v)  sound:get_volume()
sound:position()       -- seconds
sound:length()         -- seconds (nil if unknown)
sound:loop_points()    -- loop_start, loop_end in frames (nil, nil if not looping)
```

**Rules:**
- **Errors:** wrong argument types raise a Lua error. Runtime problems (no device, missing file, too many sounds, invalid loop points) return `nil, message`.
- **Volume:** a linear factor, clamped to 0–4.
- **`max_sounds`:** a hard cap on sounds playing **at the same time** (1–65535, default 256). Finished sounds free their slot. The first script to open the device decides the value.
- **Garbage collection:** a sound keeps playing if you drop its object (fire and forget). Closing or reloading the script stops all of its sounds.
- **`backend = "null"`:** runs without a sound card (for tests). `"nodevice"` and the `_pump`/`_live` functions are internal test hooks.

## Loop points

Looping only happens with `loop = true`. The loop range is chosen in this order:
1. the `loop_start` / `loop_end` arguments, each overriding only its own field;
2. Vorbis comment tags in OGG files (case-insensitive): `LOOPSTART` with `LOOPLENGTH`, or `LOOPSTART` with `LOOPEND`;
3. the whole file.

Values are in the **file's own sample frames**, and `loop_end` is exclusive. Playback starts at frame 0, so an intro plays once, then `loop_start`…`loop_end` repeats. Tags that are malformed or out of range are ignored with a warning (the whole file loops). Invalid arguments are an error.

To add tags without re-encoding, use `vorbiscomment -a -t LOOPSTART=123456 -t LOOPLENGTH=789012 track.ogg`.

## Tested versions

| Emulator | Version | Lua inside | Variant | Date | Result |
|---|---|---|---|---|---|
| mGBA | 0.11.0-dev build 9227 (2026-12-13) | 5.4.7, static, no exports | mgba | <date> | <result> (automated host test) |
| mGBA | 0.10.5 | 5.4.7, static, no exports | mgba | <date> | <result> (manual) |
| BizHawk | 2.11.1 | 5.4.4, `dll/lua54.dll` | bizhawk | <date> | <result> |
| BizHawk | 2.9 – 2.11 | 5.4.4, identical `lua54.dll` | bizhawk | – | expected to work, not tested |

After an emulator update, run `mgba/selftest/test_dualvm.lua` (mGBA) or the quick-start script, and check that `lcm.version()` matches the emulator's Lua.

## Rebuilding for a new emulator Lua

Prerequisites: MSYS2 with `mingw-w64-x86_64-gcc`, `-cmake`, `-ninja`, `-lua54` and `-libvorbis`.

1. **Find the emulator's Lua.** Run `grep -aoE "Lua 5\.[0-9]\.[0-9]+" <emulator exe or lua dll>`.
   - **Static Lua with no exports** (like mGBA): `objdump -p mGBA.exe | grep -c lua_` prints 0.
   - **Separate Lua DLL** (like BizHawk): look for `lua54.dll` next to the emulator.
2. **Check the C runtime.** Run `objdump -p <exe> | grep "DLL Name"`. The mGBA variant must be built with MSYS2 **MINGW64**, which uses `msvcrt.dll`, when the emulator uses `msvcrt.dll` too.
3. **Static case:** download the matching `lua-5.4.x.tar.gz` from lua.org and replace `third_party/lua-5.4.7/src` with its `src/` (keep an unmodified `luaconf.h`). Rename the folder, update `LUA547_DIR` in `CMakeLists.txt`, rebuild, then run the self-test inside the emulator.
4. **DLL case:** put the matching release's headers and a `lua54.def` generated from the emulator's DLL into a new `third_party/<name>-lua-5.4.x/` (commit no binaries), then point `LCM_BIZHAWK_DIR` at it. To generate the `.def`: `{ echo "LIBRARY lua54.dll"; echo EXPORTS; objdump -p lua54.dll | grep -oE '\+base\[ *[0-9]+\] +[0-9a-f]+ [A-Za-z_][A-Za-z0-9_]*$' | awk '{print $NF}'; } > lua54.def`
5. **Build and test:**

   ```bash
   export PATH=/c/msys64/mingw64/bin:$PATH
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ctest --test-dir build --output-on-failure
   sh tests/hosts/run_mgba.sh <mGBA.exe> <rom>        # mGBA 0.11+
   sh tests/hosts/run_bizhawk.sh <EmuHawk.exe> <rom>
   ```

6. Add a row to **Tested versions**.

If an emulator moves to Lua 5.5, the module refuses to load with a clear message. The binding needs a review of API changes before it can support 5.5.

## Building

```bash
export PATH=/c/msys64/mingw64/bin:$PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build              # -> build/dist/{mgba,bizhawk,generic}/luacousma.dll
ctest --test-dir build --output-on-failure
```

The outputs depend only on Windows system DLLs (plus the emulator's or system's own `lua54.dll` for the bizhawk and generic variants), so there's nothing else to redistribute. When you share a build, include the `THIRD_PARTY_NOTICES.md` that sits next to each `luacousma.dll`; the Lua license requires it.

## Credits and license

- Inspired by proteaAudio (Gerald Franz, zlib license).
- Uses [miniaudio](https://miniaud.io) (public domain or MIT-0), [stb_vorbis](https://github.com/nothings/stb) (public domain or MIT) and [Lua](https://www.lua.org) (MIT).

Luacousma is released under the zlib license; see `LICENSE`. Third-party notices are in `THIRD_PARTY_NOTICES.md`.
````

- [ ] **Step 4: Final verification from a clean build**

```bash
export PATH=/c/msys64/mingw64/bin:$PATH
rm -rf build && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
ctest --test-dir build --output-on-failure
ls -la build/dist/*/luacousma.dll build/dist/*/THIRD_PARTY_NOTICES.md build/dist/mgba/selftest
git ls-files | grep -iE '\.(dll|exe|a)$' || echo "no binaries committed"
```

Expected: every CTest test passes; the three DLLs, their notices and the self-test files exist; the output ends with `no binaries committed`.

- [ ] **Step 5: Commit**

```bash
git add README.md LICENSE examples
git commit -m "docs: README with API, loop tags, tested versions, rebuild guide; zlib LICENSE; example

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

## Spec coverage map

| Spec section | Task |
|---|---|
| §3 architecture / layout | 1, 2, 3, 4 |
| §4 API + semantics (open/close/play/methods, loop resolution, validation, units, volume clamp, lifetime, stale handles, max_sounds hard cap, UTF-8 paths) | 3 (engine), 4 (binding + test_api) |
| §5 play path, tag reader, threading/reaping, ownership + guard ordering, version check | 2, 3, 4 (test_unload) |
| §6 build variants, static-libgcc, export/import limits | 1, 4 (check_dll) |
| §7 testing tiers 1–6 | 2, 3, 4, 5, 6 |
| §8 README contents | 7 |
| §9 acceptance criteria | 4 (ctest), 6 (hosts), 7 (clean build + docs) |
