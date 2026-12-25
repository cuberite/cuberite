-- GenerateFuzzToLuaBindings.lua
--
-- Generates standalone tolua++ C++ bindings for FuzzToLuaBindings into the
-- CMake binary directory using the EXACT same tolua++ generator
-- (lib/tolua++/src/bin/lua/all.lua) and parser/extractor hooks
-- (src/Bindings/BindingsProcessor.lua) that produce src/Bindings/Bindings.cpp,
-- without writing anything into src/Bindings/.

if not(TOLUA_VERSION) then
	local sourceDir = assert(arg[1], "Missing arg[1]: PROJECT_SOURCE_DIR")
	local pkgFile   = assert(arg[2], "Missing arg[2]: input .pkg file")
	local outCpp    = assert(arg[3], "Missing arg[3]: output .cpp file")
	local outH      = assert(arg[4], "Missing arg[4]: output .h file")

	FUZZ_TOLUA_SOURCE_DIR = sourceDir

	flags =
	{
		L = arg[0],
		o = outCpp,
		H = outH,
		f = pkgFile,
		n = "FuzzToLua",
	}
	_extra_parameters = {}
	TOLUA_VERSION = "tolua++-1.0.92"
	TOLUA_LUA_VERSION = "Lua 5.1"

	path = sourceDir .. "/lib/tolua++/src/bin/lua/"

	dofile(path .. "all.lua")
	return
else
	-- Invoked inside tolua++ via flags.L: reuse Cuberite's exact BindingsProcessor.lua
	-- hooks (parser_hook, preprocess_hook, extract_code, Enumerate/ScopedEnum),
	-- but suppress writing LuaState_*.inc / docs/ into the working directory.
	dofile(FUZZ_TOLUA_SOURCE_DIR .. "/src/Bindings/BindingsProcessor.lua")
	pre_output_hook = function() end
	post_output_hook = function() end
end
