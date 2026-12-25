// FuzzDepLua.cpp
// libFuzzer harness for vendored lib/lua (Lua 5.1.4 Cuberite fork) + lib/luaexpat + lib/expat (2.11.0):
// Mode 0: Sandboxed Lua source parsing & execution (with memory cap & instruction count hook).
// Mode 1: luaexpat (lxp.new) XML parsing with full Lua callbacks, chunked feeds, and error handling.

extern "C"
{
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include "lxplib.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace
{

struct AllocLimit
{
	size_t Used = 0;
	size_t Limit = 4 * 1024 * 1024;  // 4 MiB hard cap per fuzz input
};

void * LimitedAlloc(void * ud, void * ptr, size_t osize, size_t nsize)
{
	auto * lim = static_cast<AllocLimit *>(ud);
	if (nsize == 0)
	{
		if (ptr != nullptr)
		{
			lim->Used -= osize;
			std::free(ptr);
		}
		return nullptr;
	}

	size_t prevSize = (ptr != nullptr) ? osize : 0;
	if (nsize > prevSize)
	{
		size_t diff = nsize - prevSize;
		if ((diff > lim->Limit) || (lim->Used > (lim->Limit - diff)))
		{
			return nullptr;
		}
	}

	void * newPtr = std::realloc(ptr, nsize);
	if (newPtr != nullptr)
	{
		lim->Used = lim->Used - prevSize + nsize;
	}
	return newPtr;
}

void InstructionLimitHook(lua_State * L, lua_Debug *)
{
	luaL_error(L, "instruction limit exceeded");
}

void OpenSandboxedLibs(lua_State * L)
{
	// Load safe standard libraries only (no os, io, package, debug):
	lua_pushcfunction(L, luaopen_base);
	lua_pushstring(L, "");
	lua_call(L, 1, 0);

	// Remove file-loading / unsafe globals from base:
	static const char * const kUnsafeGlobals[] = {
		"dofile", "loadfile", "load", "loadstring", "print", "module", "require", "collectgarbage"
	};
	for (const char * name : kUnsafeGlobals)
	{
		lua_pushnil(L);
		lua_setglobal(L, name);
	}

	lua_pushcfunction(L, luaopen_string);
	lua_pushstring(L, LUA_STRLIBNAME);
	lua_call(L, 1, 0);

	lua_pushcfunction(L, luaopen_table);
	lua_pushstring(L, LUA_TABLIBNAME);
	lua_call(L, 1, 0);

	lua_pushcfunction(L, luaopen_math);
	lua_pushstring(L, LUA_MATHLIBNAME);
	lua_call(L, 1, 0);

	// Open luaexpat:
	lua_pushcfunction(L, luaopen_lxp);
	lua_pushstring(L, "lxp");
	lua_call(L, 1, 1);
	lua_setglobal(L, "lxp");
}

void FuzzLuaSource(const uint8_t * Data, size_t Size)
{
	// Reject binary Lua 5.1 bytecode (prefix 0x1b 'L' 'u' 'a') because Lua 5.1's bytecode
	// loader intentionally trusts bytecode and is not a security boundary; fuzz text source instead.
	if ((Size > 0) && (Data[0] == 0x1b))
	{
		return;
	}

	AllocLimit lim;
	lua_State * L = lua_newstate(LimitedAlloc, &lim);
	if (L == nullptr)
	{
		return;
	}

	OpenSandboxedLibs(L);
	lua_sethook(L, InstructionLimitHook, LUA_MASKCOUNT, 5000);

	if (luaL_loadbuffer(L, reinterpret_cast<const char *>(Data), Size, "fuzz") == 0)
	{
		(void)lua_pcall(L, 0, 0, 0);
	}

	lua_close(L);
}

void FuzzLuaExpat(const uint8_t * Data, size_t Size, uint8_t flags)
{
	AllocLimit lim;
	lua_State * L = lua_newstate(LimitedAlloc, &lim);
	if (L == nullptr)
	{
		return;
	}

	OpenSandboxedLibs(L);
	lua_sethook(L, InstructionLimitHook, LUA_MASKCOUNT, 10000);

	static const char kDriverScript[] = R"lua(
		return function(xml, chunkSize, sep, throwOnNth)
			local count = 0
			local function cb(p)
				count = count + 1
				if throwOnNth > 0 and count == throwOnNth then
					error("callback error")
				end
				if count % 16 == 0 then
					p:pos()
				end
			end
			local callbacks = {
				StartElement = function(p, name, attrs) cb(p) end,
				EndElement = function(p, name) cb(p) end,
				CharacterData = function(p, str) cb(p) end,
				Comment = function(p, str) cb(p) end,
				ProcessingInstruction = function(p, target, data) cb(p) end,
				StartCdataSection = function(p) cb(p) end,
				EndCdataSection = function(p) cb(p) end,
				Default = function(p, str) cb(p) end,
				StartDoctypeDecl = function(p, name, sysid, pubid, has_int) cb(p) end,
				XmlDecl = function(p, ver, enc, standalone) cb(p) end,
				StartNamespaceDecl = function(p, prefix, uri) cb(p) end,
				EndNamespaceDecl = function(p, prefix) cb(p) end,
			}
			local p = lxp.new(callbacks, sep)
			p:getcallbacks()
			local i = 1
			local n = #xml
			while i <= n do
				local ok, err = p:parse(string.sub(xml, i, i + chunkSize - 1))
				if not ok then
					break
				end
				i = i + chunkSize
			end
			p:parse()
			p:pos()
			p:close()
		end
	)lua";

	if ((luaL_loadbuffer(L, kDriverScript, sizeof(kDriverScript) - 1, "lxp_driver") == 0) && (lua_pcall(L, 0, 1, 0) == 0))
	{
		lua_pushlstring(L, reinterpret_cast<const char *>(Data), Size);
		static const int kChunks[] = { 1, 5, 19, 128, 65536 };
		lua_pushinteger(L, kChunks[flags & 0x03]);
		if ((flags & 0x04) != 0)
		{
			lua_pushliteral(L, ":");
		}
		else
		{
			lua_pushnil(L);
		}
		lua_pushinteger(L, ((flags & 0x08) != 0) ? 7 : 0);
		(void)lua_pcall(L, 4, 0, 0);
	}

	lua_close(L);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 32768)
	{
		return 0;
	}

	const uint8_t mode = Data[0];
	if ((mode & 0x01) == 0)
	{
		FuzzLuaSource(Data + 1, Size - 1);
	}
	else
	{
		FuzzLuaExpat(Data + 1, Size - 1, mode >> 1);
	}
	return 0;
}
