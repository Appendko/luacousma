-- examples/play_music.lua - play a looping track with Luacousma.
--   Plain Lua 5.4:  lua examples/play_music.lua path/to/music.ogg   (luacousma.dll on LUA_CPATH)
--   mGBA:           put luacousma.dll and music.ogg next to this script and load it.
--   BizHawk:        set LCM_DIR below to the ABSOLUTE folder holding luacousma.dll and music.ogg.

local LCM_DIR = nil  -- BizHawk: set to the absolute folder containing luacousma.dll, e.g. [[D:\Scripts\rmz]]

-- Emulators run scripts with their own folder as the working directory, so build paths
-- from this script's folder instead of relying on relative paths.
local here = LCM_DIR
  or debug.getinfo(1, "S").source:gsub("^@", ""):match("^(.*)[/\\][^/\\]*$")
  or "."

-- BizHawk cannot load modules through a relative cpath entry, so this must be absolute there.
package.cpath = here .. "/?.dll;" .. package.cpath
local lcm = require("luacousma")

local track = (arg and arg[1]) or (here .. "/music.ogg")

local music, msg = lcm.play(track, { loop = true, volume = 0.8 })
if not music then error(msg) end
if msg then print("warning: " .. msg) end
print(lcm.version(), "playing", track, "loop points:", music:loop_points())

if client ~= nil and emu ~= nil and emu.frameadvance ~= nil then
  -- Stop the music when the script is stopped, and keep the script alive with a frame loop.
  -- (BizHawk scripts share one Lua state, so stop_all() may also silence other scripts using Luacousma.)
  if event and event.onexit then event.onexit(function() lcm.stop_all() end) end
  while true do emu.frameadvance() end
elseif not (emu or callbacks) then
  -- In plain Lua the script would end (and the music stop) immediately; wait for Enter.
  print("press Enter to stop")
  io.read()
end
-- mGBA: the script state persists, so the music keeps playing after this point.
