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
