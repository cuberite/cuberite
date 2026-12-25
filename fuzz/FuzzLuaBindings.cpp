// FuzzLuaBindings.cpp
// libFuzzer harness for Cuberite's Lua bindings & state layer:
//   - cLuaState (real src/Bindings/LuaState.cpp: stack helpers, refs, callbacks, param checks)
//   - cLuaJson (real src/Bindings/LuaJson.cpp: cJson:Parse / cJson:Serialize)
//   - luaexpat (lxp) & lsqlite3 (in-memory DB) integrated via cLuaState
//   - Sandboxed Lua 5.1 scripts invoking Cuberite Lua API bindings (with 16 MiB RAM + 5000 instr limits)

#include "Globals.h"
extern "C"
{
	#include "lua/src/lua.h"
	#include "lua/src/lauxlib.h"
	#include "lua/src/lualib.h"
	int luaopen_lsqlite3(lua_State * L);
}
#include "tolua++/include/tolua++.h"
#include "Bindings/LuaJson.h"
#include "Bindings/LuaState.h"
#include "Bindings/Bindings.h"
#include "Bindings/ManualBindings.h"
#include "Bindings/DeprecatedBindings.h"
#include "DeadlockDetect.h"
#include "Entities/Entity.h"

int luaopen_lxp(lua_State * L);

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <json/json.h>
#include <fuzzer/FuzzedDataProvider.h>


// Minimal stubs for symbols referenced by LuaState.cpp that are not bound in this standalone harness:
TOLUA_API int tolua_AllToLua_open(lua_State *) { return 0; }
void cManualBindings::Bind(lua_State *) {}
void DeprecatedBindings::Bind(lua_State *) {}
void cDeadlockDetect::TrackCriticalSection(cCriticalSection &, const AString &) {}
void cDeadlockDetect::UntrackCriticalSection(cCriticalSection &) {}
const char * cEntity::GetClass(void) const { return "cEntity"; }
bool cLuaState::GetStackValue(int, cUUID *&) { return false; }


namespace
{

struct AllocLimit
{
	size_t Used = 0;
	size_t Limit = 32 * 1024 * 1024;  // 32 MiB cap (allows testing >8 MiB JSON serialization limit)
};

void * LimitedAlloc(void * ud, void * ptr, size_t osize, size_t nsize)
{
	auto * Lim = static_cast<AllocLimit *>(ud);
	if (nsize == 0)
	{
		if (ptr != nullptr)
		{
			Lim->Used -= osize;
			std::free(ptr);
		}
		return nullptr;
	}

	size_t PrevSize = (ptr != nullptr) ? osize : 0;
	if (nsize > PrevSize)
	{
		size_t Diff = nsize - PrevSize;
		if ((Diff > Lim->Limit) || (Lim->Used > (Lim->Limit - Diff)))
		{
			return nullptr;
		}
	}

	void * NewPtr = std::realloc(ptr, nsize);
	if (NewPtr != nullptr)
	{
		Lim->Used = Lim->Used - PrevSize + nsize;
	}
	return NewPtr;
}

void InstructionLimitHook(lua_State * L, lua_Debug *)
{
	luaL_error(L, "instruction limit exceeded");
}

struct SandboxedLuaEnv
{
	AllocLimit Lim;
	lua_State * Raw = nullptr;
	cLuaState State;

	SandboxedLuaEnv() : State("fuzz")
	{
		Raw = lua_newstate(LimitedAlloc, &Lim);
		if (Raw == nullptr)
		{
			return;
		}

		// Open safe base/string/table/math libs (no os, io, package, debug):
		lua_pushcfunction(Raw, luaopen_base);
		lua_pushstring(Raw, "");
		lua_call(Raw, 1, 0);

		static const char * const kUnsafeGlobals[] = {
			"dofile", "loadfile", "load", "loadstring", "print", "module", "require", "collectgarbage"
		};
		for (const char * Name : kUnsafeGlobals)
		{
			lua_pushnil(Raw);
			lua_setglobal(Raw, Name);
		}

		lua_pushcfunction(Raw, luaopen_string);
		lua_pushstring(Raw, LUA_STRLIBNAME);
		lua_call(Raw, 1, 0);

		lua_pushcfunction(Raw, luaopen_table);
		lua_pushstring(Raw, LUA_TABLIBNAME);
		lua_call(Raw, 1, 0);

		lua_pushcfunction(Raw, luaopen_math);
		lua_pushstring(Raw, LUA_MATHLIBNAME);
		lua_call(Raw, 1, 0);

		// Initialize tolua++ and bind Cuberite's cJson, lxp, and in-memory sqlite3:
		tolua_open(Raw);
		State.Attach(Raw);
		cLuaJson::Bind(State);

		luaopen_lxp(Raw);
		if (lua_gettop(Raw) > 0)
		{
			lua_setglobal(Raw, "lxp");
		}

		luaopen_lsqlite3(Raw);
		// Remove filesystem open functions from sqlite3 (bypassing its read-only __newindex metatable):
		lua_getglobal(Raw, "sqlite3");
		if (lua_istable(Raw, -1))
		{
			lua_pushliteral(Raw, "open");
			lua_pushnil(Raw);
			lua_rawset(Raw, -3);
			lua_pushliteral(Raw, "open_ptr");
			lua_pushnil(Raw);
			lua_rawset(Raw, -3);
		}
		lua_settop(Raw, 0);
	}

	~SandboxedLuaEnv()
	{
		State.Detach();
		if (Raw != nullptr)
		{
			lua_close(Raw);
		}
	}
};

// Recursively build a bounded Lua table from fuzz input (including optional cycles or sparse keys):
void PushFuzzedLuaValue(lua_State * L, FuzzedDataProvider & FDP, int Depth, int RootTableIdx)
{
	if (!lua_checkstack(L, 6))
	{
		lua_pushnil(L);
		return;
	}
	if ((Depth <= 0) || (FDP.remaining_bytes() == 0))
	{
		switch (FDP.ConsumeIntegralInRange<uint8_t>(0, 4))
		{
			case 0: lua_pushnil(L); break;
			case 1: lua_pushboolean(L, FDP.ConsumeBool() ? 1 : 0); break;
			case 2: lua_pushnumber(L, FDP.ConsumeFloatingPoint<double>()); break;
			case 3:
			{
				auto S = FDP.ConsumeRandomLengthString(64);
				lua_pushlstring(L, S.data(), S.size());
				break;
			}
			case 4:
			{
				if ((RootTableIdx > 0) && FDP.ConsumeBool())
				{
					// Intentional table cycle to test serializer cycle handling:
					lua_pushvalue(L, RootTableIdx);
				}
				else
				{
					lua_pushinteger(L, FDP.ConsumeIntegralInRange<int>(-10, 100));
				}
				break;
			}
		}
		return;
	}

	uint8_t Kind = FDP.ConsumeIntegralInRange<uint8_t>(0, 5);
	if (Kind < 5)
	{
		PushFuzzedLuaValue(L, FDP, 0, RootTableIdx);
		return;
	}

	lua_newtable(L);
	int MyIdx = lua_gettop(L);
	int UseRoot = (RootTableIdx > 0) ? RootTableIdx : MyIdx;
	int NumEntries = FDP.ConsumeIntegralInRange<int>(0, 6);
	for (int i = 0; (i < NumEntries) && (FDP.remaining_bytes() > 0); ++i)
	{
		uint8_t KeyKind = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
		if (KeyKind == 0)
		{
			// 1-based small array index
			lua_pushinteger(L, FDP.ConsumeIntegralInRange<int>(1, 16));
		}
		else if (KeyKind == 1)
		{
			// Edge numeric index (0, negative, or larger int)
			lua_pushinteger(L, FDP.ConsumeIntegralInRange<int>(-5, 1024));
		}
		else if (KeyKind == 2)
		{
			auto K = FDP.ConsumeRandomLengthString(24);
			lua_pushlstring(L, K.data(), K.size());
		}
		else
		{
			lua_pushboolean(L, FDP.ConsumeBool() ? 1 : 0);
		}
		PushFuzzedLuaValue(L, FDP, Depth - 1, UseRoot);
		lua_rawset(L, MyIdx);
	}
}

// Semantic oracle for cJson:Serialize:
// Must return EITHER a string that parses cleanly back as valid JSON OR (nil, non-empty error string).
// Catches silent truncation (e.g. >8 MiB streambuf std::length_error swallowed by std::ostream).
void AssertValidJsonOrNilErr(lua_State * L, int Ret1Idx, int Ret2Idx)
{
	if (lua_isnil(L, Ret1Idx))
	{
		size_t ErrLen = 0;
		const char * Err = lua_tolstring(L, Ret2Idx, &ErrLen);
		if ((Err == nullptr) || (ErrLen == 0))
		{
			__builtin_trap();
		}
		return;
	}
	if (!lua_isstring(L, Ret1Idx))
	{
		__builtin_trap();
	}
	size_t Len = 0;
	const char * Data = lua_tolstring(L, Ret1Idx, &Len);
	if ((Data == nullptr) || (Len == 0))
	{
		__builtin_trap();
	}
	Json::CharReaderBuilder Builder;
	Builder["collectComments"] = false;
	std::unique_ptr<Json::CharReader> Reader(Builder.newCharReader());
	Json::Value Parsed;
	std::string Errs;
	if (!Reader->parse(Data, Data + Len, &Parsed, &Errs))
	{
		__builtin_trap();
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 2)
	{
		return 0;
	}

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 4);

	SandboxedLuaEnv Env;
	if (Env.Raw == nullptr)
	{
		return 0;
	}
	lua_State * L = Env.Raw;
	lua_sethook(L, InstructionLimitHook, LUA_MASKCOUNT, 5000);

	switch (Mode)
	{
		case 0:
		{
			// Direct cJson:Parse(fuzzed_json) -> cJson:Serialize(parsed) roundtrip:
			auto JsonStr = FDP.ConsumeRemainingBytesAsString();
			lua_getglobal(L, "cJson");
			lua_getfield(L, -1, "Parse");
			lua_pushvalue(L, -2);  // self = cJson
			lua_pushlstring(L, JsonStr.data(), JsonStr.size());
			if (lua_pcall(L, 2, 2, 0) == 0)
			{
				if (lua_istable(L, -2))
				{
					// Round-trip back through cJson:Serialize and assert valid JSON or (nil, err):
					lua_getglobal(L, "cJson");
					lua_getfield(L, -1, "Serialize");
					lua_pushvalue(L, -2);  // self = cJson
					lua_pushvalue(L, -5);  // parsed table
					if (lua_pcall(L, 2, 2, 0) == 0)
					{
						AssertValidJsonOrNilErr(L, -2, -1);
					}
				}
			}
			lua_settop(L, 0);
			break;
		}

		case 1:
		{
			// Sandboxed Lua 5.1 script with cJson, lxp, and sqlite3 (in-memory only):
			auto Script = FDP.ConsumeRemainingBytesAsString();
			// Reject binary Lua 5.1 bytecode (prefix 0x1b) and SQL filesystem keywords (ATTACH / VACUUM INTO):
			if (!Script.empty() && (static_cast<unsigned char>(Script[0]) == 0x1b))
			{
				return 0;
			}
			std::string Upper;
			Upper.reserve(Script.size());
			for (char Ch : Script)
			{
				Upper.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(Ch))));
			}
			if ((Upper.find("ATTACH") != std::string::npos) || (Upper.find("VACUUM") != std::string::npos))
			{
				return 0;
			}
			if (luaL_loadbuffer(L, Script.data(), Script.size(), "fuzz") == 0)
			{
				(void)lua_pcall(L, 0, 0, 0);
			}
			lua_settop(L, 0);
			break;
		}

		case 2:
		{
			// Direct cJson:Serialize(fuzzed_table, fuzzed_options):
			lua_getglobal(L, "cJson");
			lua_getfield(L, -1, "Serialize");
			lua_pushvalue(L, -2);  // self = cJson

			// Build root table (depth up to 8, optionally cyclic):
			lua_newtable(L);
			int RootIdx = lua_gettop(L);
			int Entries = FDP.ConsumeIntegralInRange<int>(0, 8);
			for (int i = 0; (i < Entries) && (FDP.remaining_bytes() > 0); ++i)
			{
				if (FDP.ConsumeBool())
				{
					auto Key = FDP.ConsumeRandomLengthString(16);
					lua_pushlstring(L, Key.data(), Key.size());
				}
				else
				{
					lua_pushinteger(L, FDP.ConsumeIntegralInRange<int>(-2, 64));
				}
				PushFuzzedLuaValue(L, FDP, 4, RootIdx);
				lua_rawset(L, RootIdx);
			}

			int NArgs = 2;
			if (FDP.ConsumeBool())
			{
				// Optional options table (exercises StreamWriterBuilder validation):
				lua_newtable(L);
				int OptIdx = lua_gettop(L);
				int OptCount = FDP.ConsumeIntegralInRange<int>(0, 4);
				for (int i = 0; (i < OptCount) && (FDP.remaining_bytes() > 0); ++i)
				{
					auto K = FDP.ConsumeRandomLengthString(24);
					auto V = FDP.ConsumeRandomLengthString(24);
					lua_pushlstring(L, K.data(), K.size());
					lua_pushlstring(L, V.data(), V.size());
					lua_rawset(L, OptIdx);
				}
				NArgs = 3;
			}

			if (lua_pcall(L, NArgs, 2, 0) == 0)
			{
				AssertValidJsonOrNilErr(L, -2, -1);
			}
			lua_settop(L, 0);
			break;
		}

		case 4:
		{
			// Directly test >8 MiB cJson:Serialize output cap: must return (nil, err), NEVER truncated JSON!
			const int ChunkSize = FDP.ConsumeIntegralInRange<int>(65536, 262144);
			const int NumChunks = FDP.ConsumeIntegralInRange<int>(34, 140);
			const char FillChar = FDP.ConsumeBool() ? 'A' : '"';
			std::string BigStr(static_cast<size_t>(ChunkSize), FillChar);

			lua_getglobal(L, "cJson");
			lua_getfield(L, -1, "Serialize");
			lua_pushvalue(L, -2);  // self = cJson
			lua_newtable(L);
			lua_pushlstring(L, BigStr.data(), BigStr.size());
			const int StrIdx = lua_gettop(L);
			for (int i = 1; i <= NumChunks; ++i)
			{
				lua_pushvalue(L, StrIdx);
				lua_rawseti(L, StrIdx - 1, i);
			}
			lua_pop(L, 1);  // pop shared string
			if (lua_pcall(L, 2, 2, 0) == 0)
			{
				AssertValidJsonOrNilErr(L, -2, -1);
			}
			lua_settop(L, 0);
			break;
		}

		case 3:
		{
			// Exercise cLuaState::GetStackValue / CheckParam* / cRef on fuzz-constructed stack values:
			int Count = FDP.ConsumeIntegralInRange<int>(1, 6);
			for (int i = 0; (i < Count) && (FDP.remaining_bytes() > 0); ++i)
			{
				PushFuzzedLuaValue(L, FDP, 2, 0);
			}
			for (int Idx = 1; Idx <= lua_gettop(L); ++Idx)
			{
				AString S;
				int I = 0;
				double D = 0.0;
				bool B = false;
				(void)Env.State.GetStackValue(Idx, S);
				(void)Env.State.GetStackValue(Idx, I);
				(void)Env.State.GetStackValue(Idx, D);
				(void)Env.State.GetStackValue(Idx, B);
				(void)Env.State.IsParamNumber(Idx);
				(void)Env.State.IsParamVector3(Idx);
				(void)Env.State.IsParamUserType(Idx, "cJson");
			}
			lua_settop(L, 0);
			break;
		}
	}

	return 0;
}
