-- test_dualvm.lua - runs in a stand-alone lua.exe or in mGBA (Tools > Scripting > File > Load script).
-- Loads dualvm.dll (which carries its own Lua 5.4.7 core) and stresses it.

local in_mgba = (console ~= nil and callbacks ~= nil)

-- find the directory of this script (results file + DLL live there)
local src = debug.getinfo(1, "S").source:gsub("^@", "")
local dir = src:match("^(.*)[/\\][^/\\]*$") or "."

-- every line also goes to dualvm_result.txt so runs can be checked unattended
local resf = io.open(dir .. "/dualvm_result.txt", "w")
local function log(...)
  local parts = {}
  for i = 1, select("#", ...) do parts[#parts + 1] = tostring((select(i, ...))) end
  local s = table.concat(parts, " ")
  if in_mgba then console:log(s) else print(s) end
  if resf then resf:write(s, "\n"); resf:flush() end
end

package.cpath = dir .. "/?.dll;" .. package.cpath

local okreq, dv = pcall(require, "dualvm")
if not okreq then log("FAIL require:", dv) return end

local fails = 0
local function check(name, cond, extra)
  if cond then log("ok   " .. name)
  else fails = fails + 1; log("FAIL " .. name, extra or "") end
end

log("host:", _VERSION, "| module core:", dv.info())

-- 1. allocation + GC step from the module's core
local sum, kept = dv.alloc_stress(20000)
check("alloc_stress sum", sum == 20000 * 20001 // 2 + 20000, sum)
check("alloc_stress kept", #kept == 2000, #kept)
check("kept content", kept[5].key50 == 50 and kept[5].f(1) == 51 and #kept[5][1] == 512 - 0, #kept[5][1])

-- 2. userdata with __gc, finalized by the HOST collector and by OURS
for i = 1, 1000 do local o = dv.new_obj(i); assert(o:get() == i) end
collectgarbage("collect")                      -- host collector
local after_host = dv.gc_count()
check("host GC ran module __gc", after_host >= 900, after_host)
for i = 1, 1000 do dv.new_obj(i) end
dv.full_gc()                                   -- module collector
check("module GC ran module __gc", dv.gc_count() >= after_host + 900, dv.gc_count())

-- 3. host Lua code called from module C frame
local a, b = dv.call(function(x, y) return x * 2, y .. "!" end, 21, "hi")
check("call", a == 42 and b == "hi!", tostring(a) .. " " .. tostring(b))

-- 4. errors across the boundary (setjmp in one core, longjmp in the other)
local ok, err = pcall(dv.throw, "boom")
check("module error -> host pcall", not ok and tostring(err):find("dualvm: boom", 1, true) ~= nil, err)
local ok2, err2 = dv.pcall_c(function() error("hosterr") end)
check("host error -> module pcall", ok2 == false and tostring(err2):find("hosterr", 1, true) ~= nil, err2)
local ok3, v3 = dv.pcall_c(function() return "fine" end)
check("module pcall success", ok3 == true and v3 == "fine", v3)

-- 5. luaL_Buffer growth (uses boxed userdata internally)
local s = dv.buffer(100000)
check("buffer", #s == 100000 and s:sub(1, 3) == "abc" and s:sub(27, 27) == "a", #s)

-- 6. coroutine created by host, resumed by module core
local co = coroutine.create(function() coroutine.yield("y1"); return "done" end)
local st1, r1 = dv.resume(co)
local st2, r2 = dv.resume(co)
check("resume", st1 == 1 and r1 == "y1" and st2 == 0 and r2 == "done", tostring(st1) .. tostring(r1) .. tostring(st2) .. tostring(r2))

-- 7. interleaved soak: host and module both allocate and collect, many rounds
local function soak_round(i)
  local s2, k = dv.alloc_stress(500)
  local t = {}
  for j = 1, 200 do t[j] = ("h%d_%d"):format(i, j) end   -- host allocs + interned strings
  dv.new_obj(i)
  if i % 7 == 0 then collectgarbage("step", 50) end
  if i % 11 == 0 then dv.full_gc() end
  local ok4 = pcall(dv.throw, "x")
  assert(not ok4)
  assert(s2 == 500 * 501 // 2 + 500 and #k == 50 and t[200] == ("h%d_200"):format(i))
end

local ROUNDS = 600
if in_mgba then
  -- also run inside mGBA's frame callback (needs a ROM loaded)
  local i, cbid = 0, nil
  log("pre-soak (no ROM needed)...")
  for r = 1, 200 do soak_round(r) end
  log("ok   pre-soak 200 rounds")
  if emu then
    log("frame soak: " .. ROUNDS .. " frames...")
    cbid = callbacks:add("frame", function()
      i = i + 1
      local okr, e = pcall(soak_round, i)
      if not okr then fails = fails + 1; log("FAIL frame soak at", i, e); callbacks:remove(cbid); return end
      if i >= ROUNDS then
        callbacks:remove(cbid)
        log(fails == 0 and "ALL PASSED (incl. frame soak)" or ("FAILURES: " .. fails))
      end
    end)
  else
    log(fails == 0 and "ALL PASSED (load a ROM and re-run for the frame soak)" or ("FAILURES: " .. fails))
  end
else
  for r = 1, ROUNDS do soak_round(r) end
  log("ok   soak " .. ROUNDS .. " rounds")
  log(fails == 0 and "ALL PASSED" or ("FAILURES: " .. fails))
end
