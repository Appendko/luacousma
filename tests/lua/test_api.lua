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
check("loop = 1 raises", not pcall(lcm.play, f("ramp_48k.wav"), { loop = 1 }))
check("loop = 'false' raises", not pcall(lcm.play, f("ramp_48k.wav"), { loop = "false" }))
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
check("position", math.abs(s1:position() - 4800 / 48000) < 0.01, s1:position())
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
