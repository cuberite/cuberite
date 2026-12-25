
-- TestBindingsHook.lua

-- Thin wrapper around Cuberite's real src/Bindings/BindingsProcessor.lua so the
-- test bindings generator executes the exact same parser/preprocess/enum hooks
-- without writing LuaState_*.inc or docs/ into src/Bindings/.

assert(CUBERITE_SOURCE_DIR, "CUBERITE_SOURCE_DIR global must be set by GenerateTestBindings.lua")

dofile(CUBERITE_SOURCE_DIR .. "/src/Bindings/BindingsProcessor.lua")

function pre_output_hook(a_Package)
	-- Intentionally no-op: do not write LuaState_*.inc or docs/ during unit tests.
end

function post_output_hook(a_Package)
	-- Intentionally quiet.
end
