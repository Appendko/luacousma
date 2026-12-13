# Luacousma — Design Spec

Date: 2026-12-13
Status: approved in brainstorming, pending written-spec review

## 1. Purpose

Luacousma is a small native Lua 5.4 module that plays audio files (music and sounds) from a Lua script, with streaming and sample-accurate loop points. It is built so that it can be loaded by the Lua scripting engines of emulators (mGBA, BizHawk) as well as plain Lua 5.4.

The name comes from *acousma*, hearing sounds that aren't there. The typical use is a script that silences a game's own music and lets the player hear replacement music the game isn't producing.

Luacousma is inspired by proteaAudio (Gerald Franz, 2009, zlib), which only supports Lua 5.1 and is no longer usable with modern emulators. Luacousma shares no code with it.

**First consumer:** the renewal of "Rockman Zero High Quality Audio" (originally VBA-rr + proteaAudio + Lua 5.1) for mGBA and BizHawk. That port is a **separate, later sub-project** and is not part of this spec.

### Non-goals (v1)
- Pitch shift, panning, stereo disparity, fades or crossfades, effects.
- Loop-tag reading for formats other than OGG Vorbis.
- Bindings for Lua 5.1, 5.2, 5.3 or LuaJIT.
- Officially tested support for Linux and macOS. The code and CMake must stay portable, but v1 is verified on Windows x64 only.

## 2. Background findings that constrain the design

| Host | Lua | How Lua is linked | Consequence |
|---|---|---|---|
| BizHawk 2.11.1 (win-x64) | 5.4.4 | `dll/lua54.dll`, exports the full C API | The module links against that DLL. |
| mGBA 0.10.5 (win64) | 5.4.7 | statically inside `mGBA.exe`, **0 exports**, MinGW GCC 13, `msvcrt.dll` | The module cannot link to the host's Lua and must embed its own Lua 5.4.7 core. |
| mGBA 0.11 dev build 9227 (2026-12-13) | 5.4.7 | same as 0.10.5 | Same module build as 0.10.5. |

- mGBA's `require` temporarily prepends the script's own directory to `package.path` and `package.cpath` (`?.dll`). A DLL next to the script loads with `require("luacousma")`. This works in both 0.10.5 and 0.11.
- mGBA 0.11 (Qt frontend) supports `--script FILE` (repeatable). The script runs once a game has started, so a ROM must also be given. 0.10.5 has no such option. Neither version has a script API that quits the emulator.
- **Dual-VM test (passed):** a DLL embedding its own static Lua 5.4.7, operating on the lua_State of a host with a separate static Lua 5.4.7, passed all checks. It ran both in a local static-Lua host and **inside mGBA 0.11 dev with a ROM running**. Checks covered allocation and GC driven by either core, `__gc` finalizers, host functions called from module C code, errors thrown and caught across cores in both directions, `luaL_Buffer`, coroutine resume, and a 600-frame mixed test inside mGBA's frame callback. Precondition: same Lua release and same C runtime (`msvcrt.dll`) on both sides. Source: `$SPIKE_DIR/dualvm/`.

## 3. Architecture

Three units, each with one purpose:

| Unit | Responsibility | Depends on |
|---|---|---|
| `engine/` (`lcm_engine.c/.h`, `lcm_looptags.c/.h`) | Plain C, no Lua. Process-wide, reference-counted audio engine: device open/close, sound table (id + generation), play/stop/pause/resume, volumes, position/length, loop points, OGG loop-tag reading, reaping of finished sounds. | miniaudio, stb_vorbis |
| `lua/` (`lcm_lua.c`) | Lua 5.4 binding: argument checking, sound userdata, per-state ownership, guard finalizer, version check, `luaopen_luacousma`. | engine, Lua 5.4 C API |
| Build variants (CMake) | Produce the same module name `luacousma` against three Lua linkages. | CMake, MSYS2 MINGW64 GCC |

Audio is handled by **miniaudio's high-level engine** (`ma_engine`, `ma_sound`), so Luacousma contains no hand-written mixer. OGG Vorbis decoding uses `stb_vorbis` through miniaudio. WAV, FLAC and MP3 decoders are built into miniaudio.

### Repository layout
```
luacousma/
  engine/            lcm_engine.c/.h, lcm_looptags.c/.h
  lua/               lcm_lua.c
  third_party/       miniaudio/ (pinned 0.11.x), stb_vorbis/, lua-5.4.7/, bizhawk-lua-5.4.4/ (headers + generated import lib)
  tests/
    engine/          C tests (null backend)
    lua/             API tests (*.lua)
    selftest/        dual-VM suite (from the test), shipped for users
    fixtures/        generated test audio (+ generator script)
    hosts/           mgba_run.lua, bizhawk_run.lua, run scripts
  examples/          play_music.lua
  docs/              specs, plans
  CMakeLists.txt
  README.md
  LICENSE            zlib
  .gitignore         build/, dist/, *.gba, *.gb, *.gbc, ROMs, local paths
```

## 4. Lua API

```lua
local lcm = require("luacousma")

lcm.open{ sample_rate = 48000, backend = "default", max_sounds = 256 }   -- all fields optional
lcm.close()
lcm.set_volume(v)      -- master volume
lcm.get_volume()
lcm.stop_all()         -- stops all sounds owned by this Lua state
lcm.version()          -- e.g. "luacousma 0.1.0 (Lua 5.4.7 embedded)"

local s, msg = lcm.play(path, {
  loop       = false,  -- default false
  loop_start = nil,    -- frames, optional
  loop_end   = nil,    -- frames, optional, exclusive
  volume     = 1.0,
})

s:stop()        s:pause()        s:resume()
s:state()       -- "playing" | "paused" | "stopped"
s:is_playing()  -- s:state() == "playing"
s:set_volume(v) s:get_volume()
s:position()    -- seconds (number)
s:length()      -- seconds, or nil if unknown
s:loop_points() -- loop_start, loop_end in frames as applied (nil, nil if not looping)
```

### Semantics
- **`open`:** optional. `play()` before `open()` opens the device with defaults. Calling `open()` again while already open succeeds and has no effect; the first opener's settings win. `backend = "null"` uses miniaudio's null backend, with no sound card and deterministic timing, for tests. `sample_rate` defaults to the device's native rate.
- **`close`:** stops this state's sounds and drops this state's engine reference. The device is released when the last reference goes.
- **Return convention:**
  - Wrong argument types or misuse raise a Lua error.
  - Runtime failures (no device, missing or undecodable file, too many sounds) return `nil, message`.
  - On success, `play` returns `sound, warning`, where `warning` is a string when a loop tag was ignored and otherwise `nil`.
- **Loop resolution:** loop points apply only when `loop = true`. Their source, in priority order:
  1. the `loop_start` / `loop_end` arguments;
  2. OGG Vorbis comment tags, case-insensitive: `LOOPSTART` with `LOOPEND`, or `LOOPSTART` with `LOOPLENGTH` (end = start + length);
  3. the whole file.

  Playback always starts at frame 0. The intro plays once and then the section from `loop_start` up to `loop_end` repeats. A missing `loop_end` means the end of the file. A missing `loop_start` means 0.
- **Loop-point validation:** require `0 ≤ loop_start < loop_end ≤ length_in_frames`.
  - Invalid **arguments** → `nil, message`.
  - Invalid **tags** → the tags are ignored, the whole file loops, and the warning is returned.
- **Units:** loop points are counted in the **file's own sample frames**, the same unit as the tags, regardless of the output sample rate.
- **Volume:** a linear factor, clamped to `[0, 4]`. The master volume is process-wide, because the engine is shared by all states.
- **Sound lifetime:** a sound keeps playing when its Lua object is garbage-collected (fire-and-forget works). It ends on `stop`, `stop_all`, `close`, natural end (when not looping), or closing of its owning state.
- **Stale objects:** a userdata stores `(id, generation)`. Once the sound has ended and its slot is reused, the old object reports `state() == "stopped"`. Its `position` and `length` return `nil`, and its setters are no-ops.
- **Limit:** a **hard**, configurable safety cap on **simultaneously live** sounds per process, to catch runaway scripts (e.g. `play()` every frame without `stop()`). Default 256, set with `open{ max_sounds = N }` (1 ≤ N ≤ 65535, chosen by the first opener like the other `open` settings). Finished or stopped sounds free their slot, so the cap limits concurrency, not the number of files played over time. A `max_sounds` outside 1–65535, or not an integer, raises a Lua error from `open`. `play` beyond the cap returns `nil, "too many sounds (max_sounds = N)"`. The slot table is allocated at engine open with N entries, so it never reallocates while the audio thread runs.
- **Paths:** UTF-8, converted to UTF-16 on Windows (`ma_sound_init_from_file_w`, `_wfopen`). Relative paths resolve against the process working directory (the emulator's folder), not the script's. The README documents the idiom for building paths from the script's own folder.

## 5. Internals

### Play path
1. Convert the UTF-8 path to UTF-16.
2. If the extension is `.ogg`, read the loop tags (§5.2).
3. Allocate a slot. Call `ma_sound_init_from_file_w` with `MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION`.
4. Resolve and validate the loop points. Apply them with `ma_data_source_set_loop_point_in_pcm_frames` on the sound's data source, then call `ma_sound_set_looping`.
5. Set the volume, register the end callback, and call `ma_sound_start`.

Streaming decodes in small pages, so memory per sound is in the kilobytes. Opening reads only the headers, so the target cost is **under 20 ms per `play()`** for a typical OGG.

### Loop-tag reader
`_wfopen` → `stb_vorbis_open_file` → `stb_vorbis_get_comment` → parse `KEY=VALUE` for `LOOPSTART`, `LOOPLENGTH` and `LOOPEND` as non-negative decimal integers → close. It returns the found values plus a warning for malformed values. It never fails the play.

### Threading
- All Lua calls run on the host's script thread, and mixing runs on miniaudio's audio thread. miniaudio's start, stop, volume, cursor and looping calls are thread-safe.
- One mutex guards Luacousma's sound table. The audio thread never takes it.
- The `ma_sound` end callback, which runs on the audio thread, only sets an atomic `finished` flag on the slot.
- **Reaping:** at the start of every `lcm.*` and sound-method call, on the script thread, `ma_sound_uninit` is called on every slot that is finished, or stopped and no longer referenced. The slot's generation is bumped and the slot freed.

### Ownership and lifetime
- **Engine:** a process-wide singleton with a reference count of Lua states that opened it. It is released when the count reaches 0.
- **Per state:** the module stores a **guard userdata** in the registry at `luaopen` time. Its `__gc` stops all sounds owned by the state, reaps them, and drops the state's engine reference. When the last reference goes, `ma_engine_uninit` runs and the audio thread is joined.
- **Ordering guarantee:** Lua runs finalizers in reverse order of creation. The guard is created after `package.loadlib`'s CLIBS table, whose `__gc` would unload the DLL, so the engine is fully stopped before the DLL can be unloaded. This prevents crashes when the host reloads or stops a script.
- Each slot records its owning state's key, so `stop_all` and state closing affect only that state's sounds.

### Version safety
- **BizHawk and generic builds:** `luaopen_luacousma` checks that the global `_VERSION` is `"Lua 5.4"`. Otherwise it raises: `luacousma (<variant> build) requires Lua 5.4, found <_VERSION>; see README "Rebuilding"`.
- **mGBA build:** a different Lua 5.4.x patch release can't be detected at runtime. Mitigations: `lcm.version()` reports the embedded Lua release, the README carries a tested-versions table, and `tests/selftest/` is shipped so users can verify after an emulator update.

## 6. Build

- Toolchain: MSYS2 **MINGW64** (GCC, `msvcrt.dll`), CMake, Ninja or mingw32-make.
- All targets: `-static-libgcc`, with miniaudio and stb_vorbis compiled in. The only runtime DLL dependencies allowed are Windows system DLLs (`msvcrt.dll`, `KERNEL32.dll`, and the audio and COM system DLLs miniaudio loads). This is verified with `objdump -p` in the test suite.
- The DLL exports only `luaopen_luacousma`.
- **Licensing:** Luacousma is zlib. Every distributed binary folder carries `THIRD_PARTY_NOTICES.md` with the Lua MIT notice (miniaudio and stb_vorbis are used under their public-domain option). No third-party binaries are committed; BizHawk's import library is generated from a committed `lua54.def` (export names only).

| Target | Lua linkage | Output |
|---|---|---|
| `luacousma-mgba` | Lua 5.4.7 core + lauxlib compiled in (`third_party/lua-5.4.7`), no Lua symbols exported | `dist/mgba/luacousma.dll` |
| `luacousma-bizhawk` | Import library generated by `dlltool` from the committed `lua54.def` (export names of BizHawk 2.11.1 `lua54.dll`), headers from Lua 5.4.4 | `dist/bizhawk/luacousma.dll` |
| `luacousma-generic` | System Lua 5.4 (MSYS2 `mingw-w64-x86_64-lua54`, 5.4.9 — not `-lua`, which is 5.5; `liblua5.4` on Linux) | `dist/generic/luacousma.dll` / `.so` |

Lua for the mGBA variant must match the emulator's Lua release exactly (currently 5.4.7) and be compiled with an unmodified `luaconf.h`.

## 7. Testing

1. **Engine C tests (null backend, CTest).** Fixtures are WAVs with a known sample ramp. The engine output is read and checked for:
   - frame-exact loop jumps (intro, then loop_start to loop_end);
   - tag parsing, including invalid tags;
   - stale-handle safety;
   - pause and resume keeping the position;
   - stop, play and stop_all stress while the audio thread runs;
   - the `max_sounds` limit (default and custom values).
2. **Lua API tests:** run with `lua_static.exe` (an mGBA-like host, static Lua 5.4.7, no exports) loading the mgba variant, and with the generic variant. They cover every function and error path from §4.
3. **Self-test (dual-VM suite):** shipped in `tests/selftest/`, run against the mgba variant.
4. **mGBA automated:** `mGBA.exe --script tests/hosts/mgba_run.lua <ROM>` (0.11 dev build). The ROM comes from the local `ref/` folder and is never committed. The script writes a result file. The runner waits for the result, then terminates **only the mGBA process it started**. mGBA 0.10.5 is verified manually by the user through Tools → Scripting.
5. **BizHawk:** if EmuHawk supports starting a Lua script from the command line and `client.exit()`, the test is automated like mGBA, terminating only the process it started. Otherwise the user runs `bizhawk_run.lua` from the Lua console.
6. **Listening check (user):** loop seam inaudibility on real music, plus behavior across device changes.

Fixtures are generated by `tests/fixtures/make_fixtures.sh` (a small C generator `tests/fixtures/gen_wav.c` for ramp/tone WAVs; `tests/fixtures/make_ogg.c`, a small libvorbis encoder, for tagged OGGs (MSYS2 has no vorbis-tools)), committed, and each smaller than 200 KB.

## 8. Documentation (README.md)

- What Luacousma is, and the meaning of the name.
- Install per host (which `dist/` variant, where to put the DLL).
- API reference and the loop-tag conventions.
- The script-relative path idiom.
- **Tested versions table:** emulator, emulator version, embedded Lua version, variant, date, result.
- **Rebuilding for a new emulator Lua:** how to identify the host's Lua version and linkage, swap the `third_party` Lua source or import library, rebuild, and run the self-test.
- Credits: proteaAudio (inspiration), miniaudio, stb_vorbis, Lua. License: zlib.

## 9. Acceptance criteria

- All three variants build with one CMake configuration on MSYS2 MINGW64, and each exports only `luaopen_luacousma` with no non-system DLL dependencies.
- Engine and Lua test suites pass.
- In mGBA 0.11 dev with a ROM, the automated host test passes. In mGBA 0.10.5, the user's manual run passes.
- In BizHawk 2.11.1, the host test passes (automated or manual).
- A tagged OGG loops at the tagged points with no audible seam (user listening check).
- `play()` of a typical OGG returns in under 20 ms, and no track is preloaded into memory.
- The README contains the tested-versions table and the rebuild guide.
