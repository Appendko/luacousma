-- Luacousma host test: runs inside mGBA (frame callbacks) or BizHawk (emu.frameadvance loop).
-- Staged by run_mgba.sh / run_bizhawk.sh next to luacousma.dll and fixtures/.
local is_mgba = (callbacks ~= nil and console ~= nil)
local is_bizhawk = (client ~= nil and emu ~= nil and emu.frameadvance ~= nil)

local src = debug.getinfo(1, "S").source:gsub("^@", "")
local dir = src:match("^(.*)[/\\][^/\\]*$") or "."
-- BizHawk calls SetDllDirectory(<BizHawk>\dll), which drops the current directory from the DLL
-- search path: LoadLibrary("./luacousma.dll") then fails with ERROR_MOD_NOT_FOUND even though the
-- file exists. Its debug.getinfo source carries no directory, so the runner passes the absolute
-- stage directory in LCM_HOST_DIR; package.cpath must hold an absolute path there.
local envdir = os.getenv("LCM_HOST_DIR")
if envdir and envdir ~= "" then dir = envdir end
package.cpath = dir .. "/?.dll;" .. package.cpath

local out = io.open(dir .. "/host_result.txt", "w")
-- mGBA 0.10.x rejects calls into its own API (console:log etc.) from a coroutine
-- ("Function called from invalid context"), so in mGBA lines are queued here and
-- printed by flush_console() from the frame callback. Luacousma's own functions
-- are fine inside coroutines.
local pending = {}
local function log(s)
  if is_mgba then pending[#pending + 1] = s else print(s) end
  if out then out:write(s, "\n"); out:flush() end
end
local function flush_console()
  for i = 1, #pending do console:log(pending[i]) end
  pending = {}
end

local fails = 0
local function check(name, cond, extra)
  if cond then log("ok   " .. name)
  else fails = fails + 1; log("FAIL " .. name .. " " .. tostring(extra or "")) end
end
local function wait(frames) coroutine.yield(frames) end

-- require must run outside the coroutine: mGBA 0.10.x implements require itself
-- and rejects it from a coroutine like the rest of its API.
local okreq, lcm = pcall(require, "luacousma")

local function run()
  log("script dir: " .. dir)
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
    flush_console()
    if n then remaining = n else callbacks:remove(id) end
  end)
else
  log("FAIL unknown host")
  finish()
end
