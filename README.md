# Luacousma

Luacousma is a small native Lua 5.4 module for playing audio files from Lua scripts. It plays OGG Vorbis, WAV, FLAC and MP3, decoding them incrementally as they play, and it loops tracks at exact sample positions.

It was built so that **emulator Lua scripts** (mGBA, BizHawk) can silence a game's own music and play replacement music instead. It also works in plain Lua 5.4.

*Acousma* means hearing sounds that aren't there, which is what the player experiences when a script swaps in music the game isn't playing. Luacousma was inspired by [proteaAudio](http://viremo.eludi.net/proteaAudio/) by Gerald Franz, but shares no code with it.

## Install

| Host | Use | Put `luacousma.dll` |
|---|---|---|
| mGBA 0.10.5+ (Windows) | `mgba/luacousma.dll` | next to your script (mGBA's `require` searches the script's folder) |
| BizHawk 2.11.1 (Windows) | `bizhawk/luacousma.dll` | in any folder, and add that folder's **absolute** path to `package.cpath` (see Paths below); BizHawk can't load a module through a relative path |
| Plain Lua 5.4 (MSYS2) | `generic/luacousma.dll` | anywhere on `LUA_CPATH` |

Use the variant made for your host:
- The mGBA build contains its own copy of Lua 5.4.7, because mGBA doesn't expose its Lua to modules. The other two variants don't load in mGBA (there is no `lua54.dll`), and the mGBA build must not be used anywhere else.
- The BizHawk build uses BizHawk's `lua54.dll`. The generic build also works in BizHawk 2.11.1 (tested), because it binds to the `lua54.dll` BizHawk has already loaded, but it reports the wrong Lua version in `lcm.version()` and isn't checked against BizHawk's DLL; use the BizHawk build.

## Quick start

```lua
-- BizHawk: set this to the absolute folder containing luacousma.dll, e.g. [[D:\Scripts\rmz]]
local LCM_DIR = nil
local here = LCM_DIR or debug.getinfo(1, "S").source:gsub("^@", ""):match("^(.*)[/\\][^/\\]*$") or "."
package.cpath = here .. "/?.dll;" .. package.cpath
local lcm = require("luacousma")
local bgm, warning = lcm.play(here .. "/music/stage1.ogg", { loop = true })
if not bgm then print("cannot play: " .. warning) end
-- later
-- bgm:stop()

-- BizHawk: stop the music when the script is stopped, and keep the script running.
if client ~= nil and emu ~= nil and emu.frameadvance ~= nil then
  if event and event.onexit then event.onexit(function() lcm.stop_all() end) end
  while true do emu.frameadvance() end
end
```

In BizHawk, register `event.onexit(function() lcm.stop_all() end)` (BizHawk runs it when the script is stopped) and keep a frame loop running. BizHawk currently appears to run all scripts in the Lua console in one shared Lua state, so Luacousma (its device and sound list) is shared by every script that uses it there: `lcm.stop_all()` and `lcm.close()` may affect other scripts' sounds, and a script that ends may not stop its own music by itself. How BizHawk behaves when a script is stopped has not been verified by a manual run yet. In mGBA, music keeps playing until the script is reset or unloaded, or `lcm.close()` is called.

See `examples/play_music.lua` for a complete script.

**Paths:** relative paths resolve against the emulator's working folder, not the script's folder. Build paths from `here` as shown. Paths are UTF-8, so Japanese and other non-ASCII file names work. In BizHawk, `here` must be an absolute folder (set `LCM_DIR`) and the `package.cpath` line must come before the `require`: BizHawk sets the DLL search directory to its own `dll` folder, so a relative cpath entry such as `./?.dll` fails with "The specified module could not be found", and `debug.getinfo` gives no script folder there. mGBA is unaffected.

## API

```lua
lcm.open{ sample_rate = 48000, backend = "default", max_sounds = 256 }  -- -> true   or   nil, message
                                -- optional; play() opens with defaults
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
- **Errors:** wrong argument types raise a Lua error. Runtime problems (no device, missing file, too many sounds) return `nil, message`. For loop points, a wrong argument type (a non-boolean `loop`, a non-integer or negative `loop_start`/`loop_end`, a non-number `volume`) raises a Lua error, while a well-typed but invalid range (e.g. `loop_start >= loop_end`, or beyond the file's length) returns `nil, message`.
- **Volume:** a linear factor, clamped to 0-4.
- **`max_sounds`:** a hard cap on sounds playing **at the same time** (1-65535, default 256). Finished sounds free their slot. The first script to open the device decides the value.
- **Garbage collection:** a sound keeps playing if you drop its object (fire and forget). In mGBA, closing or reloading the script stops all of its sounds, and the music keeps playing until the script is reset or unloaded or `lcm.close()` is called. In BizHawk the sounds belong to the Lua state shared by the console's scripts, so stop them explicitly (see the BizHawk note under the quick start) rather than relying on the script ending.
- **mGBA 0.10.x and coroutines:** mGBA 0.10.x rejects calls to its own API, including its `require`, from inside a Lua coroutine ("Function called from invalid context"); mGBA 0.11 allows them. Call `require` and mGBA functions (`console:log`, memory reads, ...) at the top level or in callbacks. Luacousma's own functions work anywhere, including inside coroutines.
- **`backend = "null"`:** runs without a sound card (for tests). `"nodevice"` and the `_pump`/`_live` functions are internal test hooks.

**Notes:**
- `position()` reports the decoder cursor, which can run a few milliseconds (up to one audio period) ahead of what is heard.
- Files are decoded incrementally on the audio thread (this is what makes gapless, sample-exact loops possible). Play music from a local disk: a very slow or network drive can cause dropouts.
- Loop points are in the file's own sample frames at its native rate, for every format (OGG/WAV/FLAC/MP3), regardless of the output rate.

## Loop points

Looping only happens with `loop = true`. The loop range is chosen in this order:
1. the `loop_start` / `loop_end` arguments, each overriding only its own field;
2. Vorbis comment tags in OGG files (case-insensitive): `LOOPSTART` with `LOOPLENGTH`, or `LOOPSTART` with `LOOPEND`;
3. the whole file.

Values are in the **file's own sample frames**, and `loop_end` is exclusive. Playback starts at frame 0, so an intro plays once, then `loop_start`...`loop_end` repeats. Tags that are malformed or out of range are ignored with a warning (the whole file loops). Invalid arguments are an error.

To add tags without re-encoding, use `vorbiscomment -a -t LOOPSTART=123456 -t LOOPLENGTH=789012 track.ogg`.

## Tested versions

| Emulator | Version | Lua inside | Variant | Date | Result |
|---|---|---|---|---|---|
| mGBA | 0.11 dev build 9227 (55a55b1) | 5.4.7, static, no exports | mgba | 2026-12-13 | ALL PASSED, 13 checks (automated host test) |
| mGBA | 0.10.5 | 5.4.7, static, no exports | mgba | 2026-12-13 | ALL PASSED, 13 checks (manual host test) |
| BizHawk | 2.11.1 | 5.4.4, `dll/lua54.dll` | bizhawk | 2026-12-13 | ALL PASSED, 13 checks (automated host test) |
| BizHawk | 2.11.1 | 5.4.4, `dll/lua54.dll` | generic | 2026-12-13 | ALL PASSED, 13 checks (works, not recommended: see Install) |
| mGBA | 0.11 dev build 9227 (55a55b1) | 5.4.7, static, no exports | generic | 2026-12-13 | does not load (no `lua54.dll`), error is catchable |
| BizHawk | 2.9+ (Lua 5.4) | 5.4.x `lua54.dll` | bizhawk | – | expected to work, untested |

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

If an emulator moves to Lua 5.5, this build will need a rebuild against the new Lua: the bizhawk and generic variants will fail to load (there is no `lua54.dll` to bind to), and the mgba variant's embedded Lua 5.4.7 may crash on a 5.5 state before any check can run. The binding also needs a review of API changes before it can support 5.5. Follow the steps in this section to rebuild.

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
