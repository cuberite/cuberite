
-- GenerateTestBindings.lua

-- Generates standalone ToLua++ test bindings using Cuberite's exact tolua++
-- Lua generator (lib/tolua++/src/bin/lua/all.lua) and BindingsProcessor.lua hooks.
--
-- Usage:
--   lua GenerateTestBindings.lua <source_dir> <pkg_file> <out_cpp> <out_h> <hook_lua>

local sourceDir = assert(arg[1], "Missing source_dir argument")
local pkgFile   = assert(arg[2], "Missing pkg_file argument")
local outCpp    = assert(arg[3], "Missing out_cpp argument")
local outH      = assert(arg[4], "Missing out_h argument")
local hookLua   = assert(arg[5], "Missing hook_lua argument")

CUBERITE_SOURCE_DIR = sourceDir

flags =
{
	L = hookLua,
	o = outCpp,
	H = outH,
	f = pkgFile,
	n = "TestBindings",
}
_extra_parameters = {}
TOLUA_VERSION = "tolua++-1.0.92"
TOLUA_LUA_VERSION = "Lua 5.1"

path = sourceDir .. "/lib/tolua++/src/bin/lua/"
dofile(path .. "all.lua")

-- Verify outputs were actually produced (tolua++'s tolua_error can exit with status 0):
local fCpp = io.open(outCpp, "rb")
local fH   = io.open(outH, "rb")
if (not fCpp) or (not fH) then
	if fCpp then fCpp:close() end
	if fH then fH:close() end
	io.stderr:write("GenerateTestBindings.lua: tolua++ did not produce expected output files\n")
	os.exit(1)
end
fCpp:close()
fH:close()
