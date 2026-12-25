// FuzzDepToLua.cpp
// libFuzzer harness for vendored lib/tolua++ (tolua++-1.0.92 Cuberite fork) on Lua 5.1.4:
//   Mode 0: Direct ToLua++ C API fuzzing driven by FuzzedDataProvider
//           (tolua_is*, tolua_to*, tolua_tofield*, tolua_push*, tolua_fast_isa,
//            tolua_typename, tolua_error, tolua_copy, tolua_register_gc, etc.).
//   Mode 1: Adversarial Lua script execution interacting with a realistic bound C++
//           class hierarchy (base, derived, grandchild, unrelated, module, properties,
//           arrays, operators, GC collectors) and tolua.* runtime utilities.
//   Mode 2: Structured ToLua++ Lua-side scenario fuzzer driven by FuzzedDataProvider
//           exercising metamethods, ubox/peer caching, inheritance, ownership, and GC.
//
// Compile with -DFUZZ_TOLUA_UNSAFE_PROBES=1 to also trigger known unpatched bugs in
// vendored lib/tolua++ (documented below) for reproducer verification.

extern "C"
{
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "tolua++.h"
}

#include <fuzzer/FuzzedDataProvider.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

// ---------------------------------------------------------------------------
// Sandboxed Lua 5.1 allocator & instruction hook (mirrors FuzzDepLua.cpp)
// ---------------------------------------------------------------------------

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
	lua_pushcfunction(L, luaopen_base);
	lua_pushstring(L, "");
	lua_call(L, 1, 0);

	// Keep collectgarbage, getmetatable, setmetatable, pcall, xpcall, rawget, rawset, etc.
	// Remove file-loading / dynamic code loading / I/O globals:
	static const char * const kUnsafeGlobals[] = {
		"dofile", "loadfile", "load", "loadstring", "print", "module", "require"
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
}

// ---------------------------------------------------------------------------
// Realistic C++ dummy class hierarchy & object lifetime tracker
// ---------------------------------------------------------------------------

enum class ObjKind
{
	Base,
	Derived,
	GrandChild,
	Other,
};

struct FuzzBase
{
	int Value = 0;
	int Arr[4] = { 10, 20, 30, 40 };
	int ConstArr[4] = { 100, 200, 300, 400 };
	virtual ~FuzzBase() = default;
};

struct FuzzDerived : public FuzzBase
{
	std::string Tag = "derived";
};

struct FuzzGrandChild : public FuzzDerived
{
	int Extra = 99;
};

struct FuzzOther
{
	double Weight = 1.5;
};

struct FuzzPod
{
	int X = 7;
	int Y = 11;
};

static char kFuzzEnvKey = 0;
static constexpr size_t kMaxLiveObjects = 64;

struct FuzzEnv
{
	std::unordered_map<void *, ObjKind> LiveObjects;
	int ModCounter = 0;
	int ModItems[4] = { 1, 2, 3, 4 };
	int DummyLightTarget = 12345;

	FuzzBase * AllocBase(int v)
	{
		if (LiveObjects.size() >= kMaxLiveObjects)
		{
			return nullptr;
		}
		auto * p = new FuzzBase();
		p->Value = v;
		LiveObjects[p] = ObjKind::Base;
		return p;
	}

	FuzzDerived * AllocDerived(int v, const char * tag)
	{
		if (LiveObjects.size() >= kMaxLiveObjects)
		{
			return nullptr;
		}
		auto * p = new FuzzDerived();
		p->Value = v;
		if (tag != nullptr)
		{
			p->Tag.assign(tag, std::min<size_t>(std::strlen(tag), 64));
		}
		LiveObjects[p] = ObjKind::Derived;
		return p;
	}

	FuzzGrandChild * AllocGrandChild(int v, int extra)
	{
		if (LiveObjects.size() >= kMaxLiveObjects)
		{
			return nullptr;
		}
		auto * p = new FuzzGrandChild();
		p->Value = v;
		p->Extra = extra;
		LiveObjects[p] = ObjKind::GrandChild;
		return p;
	}

	FuzzOther * AllocOther(double w)
	{
		if (LiveObjects.size() >= kMaxLiveObjects)
		{
			return nullptr;
		}
		auto * p = new FuzzOther();
		p->Weight = w;
		LiveObjects[p] = ObjKind::Other;
		return p;
	}

	bool IsBaseFamily(void * p) const
	{
		auto it = LiveObjects.find(p);
		if (it == LiveObjects.end())
		{
			return false;
		}
		return (it->second == ObjKind::Base) || (it->second == ObjKind::Derived) || (it->second == ObjKind::GrandChild);
	}

	bool IsDerivedFamily(void * p) const
	{
		auto it = LiveObjects.find(p);
		if (it == LiveObjects.end())
		{
			return false;
		}
		return (it->second == ObjKind::Derived) || (it->second == ObjKind::GrandChild);
	}

	bool IsGrandChild(void * p) const
	{
		auto it = LiveObjects.find(p);
		return (it != LiveObjects.end()) && (it->second == ObjKind::GrandChild);
	}

	bool IsOther(void * p) const
	{
		auto it = LiveObjects.find(p);
		return (it != LiveObjects.end()) && (it->second == ObjKind::Other);
	}

	void FreeObject(void * p)
	{
		auto it = LiveObjects.find(p);
		if (it == LiveObjects.end())
		{
			return;
		}
		ObjKind kind = it->second;
		LiveObjects.erase(it);
		switch (kind)
		{
			case ObjKind::Base:       delete static_cast<FuzzBase *>(p); break;
			case ObjKind::Derived:    delete static_cast<FuzzDerived *>(p); break;
			case ObjKind::GrandChild: delete static_cast<FuzzGrandChild *>(p); break;
			case ObjKind::Other:      delete static_cast<FuzzOther *>(p); break;
		}
	}

	~FuzzEnv()
	{
		while (!LiveObjects.empty())
		{
			FreeObject(LiveObjects.begin()->first);
		}
	}
};

FuzzEnv * GetEnv(lua_State * L)
{
	lua_pushlightuserdata(L, &kFuzzEnvKey);
	lua_rawget(L, LUA_REGISTRYINDEX);
	auto * env = static_cast<FuzzEnv *>(lua_touserdata(L, -1));
	lua_pop(L, 1);
	return env;
}

// ---------------------------------------------------------------------------
// ToLua++ C binding callbacks (generated-style bindings)
// ---------------------------------------------------------------------------

int CollectBase(lua_State * L)
{
	auto * env = GetEnv(L);
	void * self = tolua_tousertype(L, 1, nullptr);
	if ((env != nullptr) && (self != nullptr))
	{
		env->FreeObject(self);
	}
	return 0;
}

int CollectDerived(lua_State * L)
{
	return CollectBase(L);
}

int CollectGrandChild(lua_State * L)
{
	return CollectBase(L);
}

int CollectOther(lua_State * L)
{
	return CollectBase(L);
}

int FuzzBase_Create(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertable(L, 1, "FuzzBase", 0, &err) ||
		!tolua_isnumber(L, 2, 1, &err) ||
		!tolua_isnoobj(L, 3, &err))
	{
		tolua_error(L, "#ferror in function 'Create'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number n = tolua_tonumber(L, 2, 0);
	int v = std::isfinite(n) ? static_cast<int>(std::clamp(n, -1e6, 1e6)) : 0;
	FuzzBase * obj = env->AllocBase(v);
	if (obj == nullptr)
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushusertype_and_takeownership(L, obj, "FuzzBase");
	return 1;
}

int FuzzBase_GetValue(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertype(L, 1, "const FuzzBase", 0, &err))
	{
		tolua_error(L, "#ferror in function 'GetValue'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushnumber(L, static_cast<FuzzBase *>(p)->Value);
	return 1;
}

int FuzzBase_SetValue(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertype(L, 1, "FuzzBase", 0, &err) || !tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#ferror in function 'SetValue'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p != nullptr) && env->IsBaseFamily(p))
	{
		lua_Number n = tolua_tonumber(L, 2, 0);
		static_cast<FuzzBase *>(p)->Value = std::isfinite(n) ? static_cast<int>(std::clamp(n, -1e6, 1e6)) : 0;
	}
	return 0;
}

int FuzzBase_AcceptBase(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertype(L, 1, "FuzzBase", 0, &err) || !tolua_isusertype(L, 2, "FuzzBase", 1, &err))
	{
		tolua_error(L, "#ferror in function 'AcceptBase'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * a = tolua_tousertype(L, 1, nullptr);
	void * b = tolua_tousertype(L, 2, nullptr);
	int sum = 0;
	if ((a != nullptr) && env->IsBaseFamily(a))
	{
		sum += static_cast<FuzzBase *>(a)->Value;
	}
	if ((b != nullptr) && env->IsBaseFamily(b))
	{
		sum += static_cast<FuzzBase *>(b)->Value;
	}
	tolua_pushnumber(L, sum);
	return 1;
}

int FuzzBase_VarGet_Value(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		tolua_error(L, "invalid 'self' in accessing variable 'Value'", nullptr);
		return 0;
	}
	tolua_pushnumber(L, static_cast<FuzzBase *>(p)->Value);
	return 1;
}

int FuzzBase_VarSet_Value(lua_State * L)
{
	tolua_Error err;
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		tolua_error(L, "invalid 'self' in accessing variable 'Value'", nullptr);
		return 0;
	}
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in variable assignment.", &err);
		return 0;
	}
	lua_Number n = tolua_tonumber(L, 2, 0);
	static_cast<FuzzBase *>(p)->Value = std::isfinite(n) ? static_cast<int>(std::clamp(n, -1e6, 1e6)) : 0;
	return 0;
}

int FuzzBase_VarGet_ReadOnly(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushnumber(L, static_cast<FuzzBase *>(p)->Value * 2);
	return 1;
}

// Array getters/setters: tolua++ passes (arrayTable, index) where arrayTable[".self"] is lightuserdata
static void * GetArraySelf(lua_State * L)
{
	if (!lua_istable(L, 1))
	{
		return nullptr;
	}
	lua_pushstring(L, ".self");
	lua_rawget(L, 1);
	void * self = lua_touserdata(L, -1);
	lua_pop(L, 1);
	return self;
}

int FuzzBase_ArrGet(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in array indexing.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = GetArraySelf(L);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		lua_pushnil(L);
		return 1;
	}
	lua_Number n = tolua_tonumber(L, 2, 0);
	if (!std::isfinite(n) || (n < 0) || (n >= 4))
	{
		tolua_error(L, "array indexing out of range.", nullptr);
		return 0;
	}
	tolua_pushnumber(L, static_cast<FuzzBase *>(p)->Arr[static_cast<int>(n)]);
	return 1;
}

int FuzzBase_ArrSet(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err) || !tolua_isnumber(L, 3, 0, &err))
	{
		tolua_error(L, "#vinvalid type in array assignment.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = GetArraySelf(L);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		return 0;
	}
	lua_Number idx = tolua_tonumber(L, 2, 0);
	if (!std::isfinite(idx) || (idx < 0) || (idx >= 4))
	{
		tolua_error(L, "array indexing out of range.", nullptr);
		return 0;
	}
	lua_Number val = tolua_tonumber(L, 3, 0);
	static_cast<FuzzBase *>(p)->Arr[static_cast<int>(idx)] =
		std::isfinite(val) ? static_cast<int>(std::clamp(val, -1e6, 1e6)) : 0;
	return 0;
}

int FuzzBase_ConstArrGet(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in array indexing.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = GetArraySelf(L);
	if ((p == nullptr) || !env->IsBaseFamily(p))
	{
		lua_pushnil(L);
		return 1;
	}
	lua_Number n = tolua_tonumber(L, 2, 0);
	if (!std::isfinite(n) || (n < 0) || (n >= 4))
	{
		tolua_error(L, "array indexing out of range.", nullptr);
		return 0;
	}
	tolua_pushnumber(L, static_cast<FuzzBase *>(p)->ConstArr[static_cast<int>(n)]);
	return 1;
}

// Operator callbacks to cover class_*_event in tolua_event.c
int FuzzBase_OpBinary(lua_State * L)
{
	auto * env = GetEnv(L);
	void * a = tolua_tousertype(L, 1, nullptr);
	void * b = tolua_tousertype(L, 2, nullptr);
	int va = ((a != nullptr) && env->IsBaseFamily(a)) ? static_cast<FuzzBase *>(a)->Value : 0;
	int vb = ((b != nullptr) && env->IsBaseFamily(b)) ? static_cast<FuzzBase *>(b)->Value : 1;
	tolua_pushnumber(L, static_cast<lua_Number>(va) + static_cast<lua_Number>(vb));
	return 1;
}

int FuzzBase_OpCompare(lua_State * L)
{
	auto * env = GetEnv(L);
	void * a = tolua_tousertype(L, 1, nullptr);
	void * b = tolua_tousertype(L, 2, nullptr);
	int va = ((a != nullptr) && env->IsBaseFamily(a)) ? static_cast<FuzzBase *>(a)->Value : 0;
	int vb = ((b != nullptr) && env->IsBaseFamily(b)) ? static_cast<FuzzBase *>(b)->Value : 0;
	tolua_pushboolean(L, va <= vb);
	return 1;
}

int FuzzBase_OpGetI(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	lua_Number idx = tolua_tonumber(L, 2, 0);
	if ((p != nullptr) && env->IsBaseFamily(p) && std::isfinite(idx) && (idx >= 0) && (idx < 4))
	{
		tolua_pushnumber(L, static_cast<FuzzBase *>(p)->Arr[static_cast<int>(idx)]);
		return 1;
	}
	lua_pushnil(L);
	return 1;
}

int FuzzBase_OpSetI(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	lua_Number idx = tolua_tonumber(L, 2, 0);
	lua_Number val = tolua_tonumber(L, 3, 0);
	if ((p != nullptr) && env->IsBaseFamily(p) && std::isfinite(idx) && (idx >= 0) && (idx < 4))
	{
		static_cast<FuzzBase *>(p)->Arr[static_cast<int>(idx)] =
			std::isfinite(val) ? static_cast<int>(std::clamp(val, -1e6, 1e6)) : 0;
	}
	return 0;
}

int FuzzBase_Call(lua_State * L)
{
	return FuzzBase_Create(L);
}

// FuzzDerived bindings
int FuzzDerived_Create(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertable(L, 1, "FuzzDerived", 0, &err) ||
		!tolua_isnumber(L, 2, 1, &err) ||
		!tolua_isstring(L, 3, 1, &err) ||
		!tolua_isnoobj(L, 4, &err))
	{
		tolua_error(L, "#ferror in function 'Create'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number n = tolua_tonumber(L, 2, 0);
	int v = std::isfinite(n) ? static_cast<int>(std::clamp(n, -1e6, 1e6)) : 0;
	const char * tag = tolua_tostring(L, 3, "derived");
	FuzzDerived * obj = env->AllocDerived(v, tag);
	if (obj == nullptr)
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushusertype_and_takeownership(L, obj, "FuzzDerived");
	return 1;
}

int FuzzDerived_VarGet_Tag(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsDerivedFamily(p))
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushstring(L, static_cast<FuzzDerived *>(p)->Tag.c_str());
	return 1;
}

int FuzzDerived_VarSet_Tag(lua_State * L)
{
	tolua_Error err;
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsDerivedFamily(p))
	{
		return 0;
	}
	if (!tolua_isstring(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in variable assignment.", &err);
		return 0;
	}
	const char * s = tolua_tostring(L, 2, "");
	if (s != nullptr)
	{
		static_cast<FuzzDerived *>(p)->Tag.assign(s, std::min<size_t>(std::strlen(s), 64));
	}
	return 0;
}

int FuzzDerived_AcceptDerived(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertype(L, 1, "FuzzDerived", 0, &err) ||
		!tolua_isusertype(L, 2, "FuzzDerived", 1, &err))
	{
		tolua_error(L, "#ferror in function 'AcceptDerived'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 2, nullptr);
	if ((p != nullptr) && env->IsDerivedFamily(p))
	{
		tolua_pushstring(L, static_cast<FuzzDerived *>(p)->Tag.c_str());
		return 1;
	}
	lua_pushnil(L);
	return 1;
}

// FuzzGrandChild bindings
int FuzzGrandChild_Create(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertable(L, 1, "FuzzGrandChild", 0, &err) ||
		!tolua_isnumber(L, 2, 1, &err) ||
		!tolua_isnumber(L, 3, 1, &err))
	{
		tolua_error(L, "#ferror in function 'Create'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number n1 = tolua_tonumber(L, 2, 0);
	lua_Number n2 = tolua_tonumber(L, 3, 99);
	int v = std::isfinite(n1) ? static_cast<int>(std::clamp(n1, -1e6, 1e6)) : 0;
	int ex = std::isfinite(n2) ? static_cast<int>(std::clamp(n2, -1e6, 1e6)) : 99;
	FuzzGrandChild * obj = env->AllocGrandChild(v, ex);
	if (obj == nullptr)
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushusertype_and_takeownership(L, obj, "FuzzGrandChild");
	return 1;
}

int FuzzGrandChild_VarGet_Extra(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsGrandChild(p))
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushnumber(L, static_cast<FuzzGrandChild *>(p)->Extra);
	return 1;
}

// FuzzOther bindings
int FuzzOther_Create(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isusertable(L, 1, "FuzzOther", 0, &err) || !tolua_isnumber(L, 2, 1, &err))
	{
		tolua_error(L, "#ferror in function 'Create'.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	FuzzOther * obj = env->AllocOther(tolua_tonumber(L, 2, 1.5));
	if (obj == nullptr)
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushusertype_and_takeownership(L, obj, "FuzzOther");
	return 1;
}

int FuzzOther_VarGet_Weight(lua_State * L)
{
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsOther(p))
	{
		lua_pushnil(L);
		return 1;
	}
	tolua_pushnumber(L, static_cast<FuzzOther *>(p)->Weight);
	return 1;
}

int FuzzOther_VarSet_Weight(lua_State * L)
{
	tolua_Error err;
	auto * env = GetEnv(L);
	void * p = tolua_tousertype(L, 1, nullptr);
	if ((p == nullptr) || !env->IsOther(p))
	{
		return 0;
	}
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in variable assignment.", &err);
		return 0;
	}
	static_cast<FuzzOther *>(p)->Weight = tolua_tonumber(L, 2, 0.0);
	return 0;
}

// Module FuzzMod callbacks
int FuzzMod_VarGet_Counter(lua_State * L)
{
	auto * env = GetEnv(L);
	tolua_pushnumber(L, env->ModCounter);
	return 1;
}

int FuzzMod_VarSet_Counter(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in variable assignment.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number n = tolua_tonumber(L, 2, 0);
	env->ModCounter = std::isfinite(n) ? static_cast<int>(std::clamp(n, -1e6, 1e6)) : 0;
	return 0;
}

int FuzzMod_ItemsGet(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err))
	{
		tolua_error(L, "#vinvalid type in array indexing.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number idx = tolua_tonumber(L, 2, 0);
	if (!std::isfinite(idx) || (idx < 0) || (idx >= 4))
	{
		tolua_error(L, "array indexing out of range.", nullptr);
		return 0;
	}
	tolua_pushnumber(L, env->ModItems[static_cast<int>(idx)]);
	return 1;
}

int FuzzMod_ItemsSet(lua_State * L)
{
	tolua_Error err;
	if (!tolua_isnumber(L, 2, 0, &err) || !tolua_isnumber(L, 3, 0, &err))
	{
		tolua_error(L, "#vinvalid type in array assignment.", &err);
		return 0;
	}
	auto * env = GetEnv(L);
	lua_Number idx = tolua_tonumber(L, 2, 0);
	if (!std::isfinite(idx) || (idx < 0) || (idx >= 4))
	{
		tolua_error(L, "array indexing out of range.", nullptr);
		return 0;
	}
	lua_Number val = tolua_tonumber(L, 3, 0);
	env->ModItems[static_cast<int>(idx)] =
		std::isfinite(val) ? static_cast<int>(std::clamp(val, -1e6, 1e6)) : 0;
	return 0;
}

int FuzzMod_Ping(lua_State * L)
{
	tolua_pushstring(L, "pong");
	return 1;
}

void RegisterToLuaBindings(lua_State * L, FuzzEnv * env)
{
	lua_pushlightuserdata(L, &kFuzzEnvKey);
	lua_pushlightuserdata(L, env);
	lua_rawset(L, LUA_REGISTRYINDEX);

	tolua_open(L);

	tolua_usertype(L, "FuzzBase");
	tolua_usertype(L, "FuzzDerived");
	tolua_usertype(L, "FuzzGrandChild");
	tolua_usertype(L, "FuzzOther");
	tolua_usertype(L, "FuzzPod");

	tolua_module(L, nullptr, 0);
	tolua_beginmodule(L, nullptr);

		tolua_cclass(L, "FuzzBase", "FuzzBase", "", CollectBase);
		tolua_beginmodule(L, "FuzzBase");
			tolua_constant(L, "VERSION", 42);
			tolua_function(L, "Create", FuzzBase_Create);
			tolua_function(L, "GetValue", FuzzBase_GetValue);
			tolua_function(L, "SetValue", FuzzBase_SetValue);
			tolua_function(L, "AcceptBase", FuzzBase_AcceptBase);
			tolua_variable(L, "Value", FuzzBase_VarGet_Value, FuzzBase_VarSet_Value);
			tolua_variable(L, "ReadOnly", FuzzBase_VarGet_ReadOnly, nullptr);
			tolua_array(L, "Arr", FuzzBase_ArrGet, FuzzBase_ArrSet);
			tolua_array(L, "ConstArr", FuzzBase_ConstArrGet, nullptr);
			tolua_function(L, ".add", FuzzBase_OpBinary);
			tolua_function(L, ".sub", FuzzBase_OpBinary);
			tolua_function(L, ".mul", FuzzBase_OpBinary);
			tolua_function(L, ".div", FuzzBase_OpBinary);
			tolua_function(L, ".lt", FuzzBase_OpCompare);
			tolua_function(L, ".le", FuzzBase_OpCompare);
			tolua_function(L, ".eq", FuzzBase_OpCompare);
			tolua_function(L, ".geti", FuzzBase_OpGetI);
			tolua_function(L, ".seti", FuzzBase_OpSetI);
			tolua_function(L, ".call", FuzzBase_Call);
		tolua_endmodule(L);

		tolua_cclass(L, "FuzzDerived", "FuzzDerived", "FuzzBase", CollectDerived);
		tolua_beginmodule(L, "FuzzDerived");
			tolua_function(L, "Create", FuzzDerived_Create);
			tolua_function(L, "AcceptDerived", FuzzDerived_AcceptDerived);
			tolua_variable(L, "Tag", FuzzDerived_VarGet_Tag, FuzzDerived_VarSet_Tag);
		tolua_endmodule(L);

		tolua_cclass(L, "FuzzGrandChild", "FuzzGrandChild", "FuzzDerived", CollectGrandChild);
		tolua_beginmodule(L, "FuzzGrandChild");
			tolua_function(L, "Create", FuzzGrandChild_Create);
			tolua_variable(L, "Extra", FuzzGrandChild_VarGet_Extra, nullptr);
		tolua_endmodule(L);

		tolua_cclass(L, "FuzzOther", "FuzzOther", "", CollectOther);
		tolua_beginmodule(L, "FuzzOther");
			tolua_function(L, "Create", FuzzOther_Create);
			tolua_variable(L, "Weight", FuzzOther_VarGet_Weight, FuzzOther_VarSet_Weight);
		tolua_endmodule(L);

		tolua_cclass(L, "FuzzPod", "FuzzPod", "", nullptr);
		tolua_beginmodule(L, "FuzzPod");
		tolua_endmodule(L);

		tolua_module(L, "FuzzMod", 1);
		tolua_module(L, "FuzzMod", 1);  // Exercises re-opening existing module (tolua_ismodulemetatable)
		tolua_beginmodule(L, "FuzzMod");
			tolua_constant(L, "MAGIC", 1337);
			tolua_function(L, "Ping", FuzzMod_Ping);
			tolua_variable(L, "Counter", FuzzMod_VarGet_Counter, FuzzMod_VarSet_Counter);
			tolua_array(L, "Items", FuzzMod_ItemsGet, FuzzMod_ItemsSet);
		tolua_endmodule(L);

	tolua_endmodule(L);
}

// ---------------------------------------------------------------------------
// Mode 0: Direct ToLua++ C API fuzzer (FuzzedDataProvider)
// ---------------------------------------------------------------------------

static const char * const kTypeNames[] = {
	"FuzzBase",
	"const FuzzBase",
	"FuzzDerived",
	"const FuzzDerived",
	"FuzzGrandChild",
	"const FuzzGrandChild",
	"FuzzOther",
	"const FuzzOther",
	"FuzzPod",
	"UnknownType",
	"",
};

int MaliciousIndexMM(lua_State * L)
{
	if (lua_isnumber(L, 2) && (lua_tonumber(L, 2) == 2))
	{
		luaL_error(L, "malicious __index error");
	}
	lua_pushstring(L, "mm_val");
	return 1;
}

void PushFuzzedLuaValue(lua_State * L, FuzzedDataProvider & fdp, FuzzEnv & env,
                        FuzzBase * b, FuzzDerived * d, FuzzGrandChild * gc, FuzzOther * o)
{
	lua_checkstack(L, 8);
	uint8_t kind = fdp.ConsumeIntegralInRange<uint8_t>(0, 18);
	switch (kind)
	{
		case 0:
			lua_pushnil(L);
			break;
		case 1:
			tolua_pushboolean(L, fdp.ConsumeBool() ? 1 : 0);
			break;
		case 2:
			tolua_pushnumber(L, fdp.ConsumeFloatingPoint<double>());
			break;
		case 3:
		{
			static const double kEdgeNums[] = {
				0.0, -0.0, 1.0, -1.0, 1e300, -1e300,
				std::numeric_limits<double>::quiet_NaN(),
				std::numeric_limits<double>::infinity(),
				-std::numeric_limits<double>::infinity(),
			};
			tolua_pushnumber(L, fdp.PickValueInArray(kEdgeNums));
			break;
		}
		case 4:
		{
			std::string s = fdp.ConsumeRandomLengthString(32);
			lua_pushlstring(L, s.data(), s.size());
			break;
		}
		case 5:
			tolua_pushstring(L, fdp.ConsumeBool() ? nullptr : "42");
			break;
		case 6:
			tolua_pushusertype(L, b, "FuzzBase");
			break;
		case 7:
			tolua_pushusertype(L, d, "FuzzDerived");
			break;
		case 8:
			tolua_pushusertype(L, gc, "FuzzGrandChild");
			break;
		case 9:
			tolua_pushusertype(L, o, "FuzzOther");
			break;
		case 10:
			tolua_pushusertype(L, b, "const FuzzBase");
			break;
		case 11:
			// Push class table (usertable)
			lua_getglobal(L, fdp.ConsumeBool() ? "FuzzBase" : "FuzzDerived");
			break;
		case 12:
		{
			// Table populated with mixed elements (for array / field APIs)
			lua_newtable(L);
			int n = fdp.ConsumeIntegralInRange<int>(0, 5);
			for (int i = 1; i <= n; ++i)
			{
				uint8_t elemKind = fdp.ConsumeIntegralInRange<uint8_t>(0, 6);
				switch (elemKind)
				{
					case 0: tolua_pushfieldnumber(L, -1, i, fdp.ConsumeIntegralInRange<int>(-100, 100)); break;
					case 1: tolua_pushfieldstring(L, -1, i, "elem"); break;
					case 2: tolua_pushfieldboolean(L, -1, i, fdp.ConsumeBool() ? 1 : 0); break;
					case 3: tolua_pushfieldusertype(L, -1, i, b, "FuzzBase"); break;
					case 4: tolua_pushfielduserdata(L, -1, i, &env.DummyLightTarget); break;
					case 5:
						lua_newtable(L);
						tolua_pushfieldvalue(L, -2, i, lua_gettop(L));
						lua_pop(L, 1);
						break;
					default:
						tolua_pushfieldstring(L, -1, i, nullptr);
						break;
				}
			}
			break;
		}
		case 13:
		{
			// Table with .c_instance (tolua.inherit style)
			lua_newtable(L);
			lua_pushstring(L, ".c_instance");
			if (fdp.ConsumeBool())
			{
				tolua_pushusertype(L, d, "FuzzDerived");
			}
			else
			{
				lua_pushnumber(L, 99);
			}
			lua_rawset(L, -3);
			break;
		}
		case 14:
		{
			// Table with malicious __index metamethod
			lua_newtable(L);
			lua_newtable(L);
			lua_pushstring(L, "__index");
			lua_pushcfunction(L, MaliciousIndexMM);
			lua_rawset(L, -3);
			lua_setmetatable(L, -2);
			break;
		}
		case 15:
			// Full userdata without metatable (sized >= sizeof(void*) with null ptr inside)
			{
				void ** ud = static_cast<void **>(lua_newuserdata(L, sizeof(void *)));
				*ud = nullptr;
			}
			break;
		case 16:
			// Lightuserdata pointing to valid memory (DummyLightTarget)
			tolua_pushuserdata(L, fdp.ConsumeBool() ? &env.DummyLightTarget : nullptr);
			break;
		case 17:
			lua_pushcfunction(L, FuzzMod_Ping);
			break;
		default:
			// Push an existing stack value via tolua_pushvalue if stack non-empty
			if (lua_gettop(L) > 0)
			{
				tolua_pushvalue(L, 1);
			}
			else
			{
				lua_pushnil(L);
			}
			break;
	}
}

struct DirectApiContext
{
	FuzzedDataProvider * fdp;
	FuzzEnv * env;
	FuzzBase * b;
	FuzzDerived * d;
	FuzzGrandChild * gc;
	FuzzOther * o;
};

int RunDirectApiProtected(lua_State * L)
{
	auto * ctx = static_cast<DirectApiContext *>(lua_touserdata(L, 1));
	FuzzedDataProvider & fdp = *ctx->fdp;

	// Clear the lightuserdata arg
	lua_settop(L, 0);

	// Populate initial stack with 0..6 fuzzed values
	int initialCount = fdp.ConsumeIntegralInRange<int>(0, 6);
	for (int i = 0; i < initialCount; ++i)
	{
		PushFuzzedLuaValue(L, fdp, *ctx->env, ctx->b, ctx->d, ctx->gc, ctx->o);
	}

	int ops = fdp.ConsumeIntegralInRange<int>(1, 16);
	for (int opIdx = 0; (opIdx < ops) && (fdp.remaining_bytes() > 0); ++opIdx)
	{
		lua_checkstack(L, 16);
		int top = lua_gettop(L);
		if (top > 24)
		{
			lua_settop(L, 6);
			top = 6;
		}

		uint8_t op = fdp.ConsumeIntegralInRange<uint8_t>(0, 29);
		int lo;
#ifdef FUZZ_TOLUA_UNSAFE_PROBES
		lo = fdp.ConsumeIntegralInRange<int>(-8, 10);
		if (fdp.ConsumeIntegralInRange<uint8_t>(0, 31) == 0)
		{
			lo = INT_MIN;
		}
#else
		// Lua 5.1 C API requires acceptable indices: [1..ci->top] or [-top..-1].
		// Passing out-of-range negative indices (-lo > top) or 0 triggers heap-buffer-underflow
		// in Lua 5.1's index2adr() via tolua_is* when def == 0.
		if ((top > 0) && fdp.ConsumeBool())
		{
			lo = fdp.ConsumeIntegralInRange<int>(-top, -1);
		}
		else
		{
			lo = fdp.ConsumeIntegralInRange<int>(1, top + 4);
		}
#endif
		int def = fdp.ConsumeBool() ? 1 : 0;
		const char * typeName = fdp.PickValueInArray(kTypeNames);
		tolua_Error err{};

		switch (op)
		{
			case 0:  (void)tolua_isnoobj(L, lo, &err); break;
			case 1:  (void)tolua_isvalue(L, lo, def, &err); break;
			case 2:  (void)tolua_isvaluenil(L, lo, &err); break;
			case 3:  (void)tolua_isboolean(L, lo, def, &err); break;
			case 4:  (void)tolua_isnumber(L, lo, def, &err); break;
			case 5:  (void)tolua_isstring(L, lo, def, &err); break;
			case 6:  (void)tolua_istable(L, lo, def, &err); break;
			case 7:  (void)tolua_isuserdata(L, lo, def, &err); break;
			case 8:
				// Negative lo on empty/small stack is fine for isusertable except lo == 0
				if (lo != 0)
				{
					(void)tolua_isusertable(L, lo, typeName, def, &err);
				}
				break;
			case 9:
			{
				// Guard negative lo with push_table_instance bug unless unsafe probes enabled
#ifndef FUZZ_TOLUA_UNSAFE_PROBES
				if (lo < 1)
				{
					lo = (top > 0) ? 1 : 2;
				}
#endif
				int savedTop = lua_gettop(L);
				(void)tolua_isusertype(L, lo, typeName, def, &err);
				// Clean up potential stack leak in lua_isusertype when super[mt] is not a table
				if (lua_gettop(L) > savedTop)
				{
					lua_settop(L, savedTop);
				}
				break;
			}
			case 10:
			case 11:
			case 12:
			case 13:
			case 14:
			case 15:
			case 16:
			{
				// Array checks: lo must be positive table index (negative lo shifts in tolua_is*array!)
				int dim = fdp.ConsumeIntegralInRange<int>(0, 6);
				int arrLo = lo;
#ifndef FUZZ_TOLUA_UNSAFE_PROBES
				if (arrLo < 1)
				{
					arrLo = (top > 0) ? fdp.ConsumeIntegralInRange<int>(1, top) : 1;
				}
#endif
				int savedTop = lua_gettop(L);
				switch (op)
				{
					case 10: (void)tolua_isvaluearray(L, arrLo, dim, def, &err); break;
					case 11: (void)tolua_isbooleanarray(L, arrLo, dim, def, &err); break;
					case 12: (void)tolua_isnumberarray(L, arrLo, dim, def, &err); break;
					case 13: (void)tolua_isstringarray(L, arrLo, dim, def, &err); break;
					case 14: (void)tolua_istablearray(L, arrLo, dim, def, &err); break;
					case 15: (void)tolua_isuserdataarray(L, arrLo, dim, def, &err); break;
					case 16: (void)tolua_isusertypearray(L, arrLo, typeName, dim, def, &err); break;
				}
				// Clean up potential 1-slot leak on failure in tolua_is*array
				if (lua_gettop(L) > savedTop)
				{
					lua_settop(L, savedTop);
				}
				break;
			}
			case 17: (void)tolua_tonumber(L, lo, -1.0); break;
			case 18: (void)tolua_tostring(L, lo, "def"); break;
			case 19: (void)tolua_toboolean(L, lo, def); break;
			case 20: (void)tolua_tovalue(L, lo, 0); break;
			case 21:
			{
				// tolua_touserdata / tolua_tousertype
#ifndef FUZZ_TOLUA_UNSAFE_PROBES
				// Only call on positive indices that aren't lightuserdata (which tolua_tousertype derefs!)
				if ((lo < 1) || (lo > top))
				{
					lo = top + 1;  // tests default return path safely
				}
				else if (lua_islightuserdata(L, lo))
				{
					(void)tolua_touserdata(L, lo, nullptr);
					break;
				}
#endif
				if (fdp.ConsumeBool())
				{
					(void)tolua_touserdata(L, lo, nullptr);
				}
				else
				{
					(void)tolua_tousertype(L, lo, nullptr);
				}
				break;
			}
			case 22:
			case 23:
			case 24:
			case 25:
			{
				// Field getters require a valid positive table index
				int tblIdx = -1;
				for (int i = 1; i <= top; ++i)
				{
					if (lua_istable(L, i))
					{
						tblIdx = i;
						break;
					}
				}
				if (tblIdx < 0)
				{
					break;
				}
				int fieldIdx = fdp.ConsumeIntegralInRange<int>(-1, 6);
				switch (op)
				{
					case 22: (void)tolua_tofieldnumber(L, tblIdx, fieldIdx, 0.0); break;
					case 23: (void)tolua_tofieldstring(L, tblIdx, fieldIdx, "def"); break;
					case 24:
						(void)tolua_tofielduserdata(L, tblIdx, fieldIdx, nullptr);
						(void)tolua_tofieldvalue(L, tblIdx, fieldIdx, 0);
						(void)tolua_getfieldboolean(L, tblIdx, fieldIdx, def);
						break;
					case 25:
#ifdef FUZZ_TOLUA_UNSAFE_PROBES
						(void)tolua_tofieldusertype(L, tblIdx, fieldIdx, nullptr);
#else
						// Known bug in tolua_to.c:112: tolua_tofieldusertype dereferences NULL
						// when the table field is non-nil and not full userdata.
						// Only invoke when the field is nil or a boxed full userdata.
						lua_pushnumber(L, fieldIdx);
						lua_gettable(L, tblIdx);
						bool safeForFieldUsertype = lua_isnil(L, -1) ||
							(lua_type(L, -1) == LUA_TUSERDATA && lua_objlen(L, -1) >= sizeof(void *));
						lua_pop(L, 1);
						if (safeForFieldUsertype)
						{
							(void)tolua_tofieldusertype(L, tblIdx, fieldIdx, nullptr);
						}
#endif
						break;
				}
				break;
			}
			case 26:
			{
				// tolua_typename (pushes a string onto stack)
				(void)tolua_typename(L, lo);
				lua_pop(L, 1);
				break;
			}
			case 27:
			{
				// tolua_fast_isa on two registered class metatables
				static const char * const kValidTypes[] = {
					"FuzzBase", "const FuzzBase", "FuzzDerived", "const FuzzDerived",
					"FuzzGrandChild", "const FuzzGrandChild", "FuzzOther", "const FuzzOther",
				};
				const char * ta = fdp.PickValueInArray(kValidTypes);
				const char * tb = fdp.PickValueInArray(kValidTypes);
				luaL_getmetatable(L, ta);
				int idxA = lua_gettop(L);
				luaL_getmetatable(L, tb);
				int idxB = lua_gettop(L);
				int superIdx = 0;
				if (fdp.ConsumeBool())
				{
					lua_pushliteral(L, "tolua_super");
					lua_rawget(L, LUA_REGISTRYINDEX);
					superIdx = lua_gettop(L);
				}
				// Note: "const FuzzBase" / "const FuzzOther" may have super[mt] == nil if base == "";
				// tolua_fast_isa calls lua_rawget(L, -2) on super[mta] without checking if it's a table!
#ifndef FUZZ_TOLUA_UNSAFE_PROBES
				lua_pushliteral(L, "tolua_super");
				lua_rawget(L, LUA_REGISTRYINDEX);
				lua_pushvalue(L, idxA);
				lua_rawget(L, -2);
				bool hasSuperTbl = lua_istable(L, -1);
				lua_pop(L, 2);
				if (hasSuperTbl || lua_rawequal(L, idxA, idxB))
#endif
				{
					(void)tolua_fast_isa(L, idxA, idxB, superIdx);
				}
				lua_settop(L, top);
				break;
			}
			case 28:
			{
				// Exercise tolua_copy + tolua_pushusertype_and_takeownership +
				// tolua_pushfieldusertype_and_takeownership + tolua_default_collect
				FuzzPod src{ fdp.ConsumeIntegral<int>(), fdp.ConsumeIntegral<int>() };
				void * copy = tolua_copy(L, &src, sizeof(FuzzPod));
				if (copy != nullptr)
				{
					if (fdp.ConsumeBool())
					{
						tolua_pushusertype_and_takeownership(L, copy, "FuzzPod");
						// Registering GC a second time must return 0 (already owned)
						(void)tolua_register_gc(L, lua_gettop(L));
						lua_pop(L, 1);
					}
					else
					{
						lua_newtable(L);
						tolua_pushfieldusertype_and_takeownership(L, -1, 1, copy, "FuzzPod");
						lua_pop(L, 1);
					}
				}
				break;
			}
			case 29:
			{
				// Exercise tolua_error (raises Lua error caught by lua_cpcall!)
				err.index = (top > 0) ? fdp.ConsumeIntegralInRange<int>(1, top) : 1;
				err.array = fdp.ConsumeBool() ? 1 : 0;
				err.type = typeName;
				uint8_t fmtKind = fdp.ConsumeIntegralInRange<uint8_t>(0, 2);
				if (fmtKind == 0)
				{
					tolua_error(L, "#ferror in function 'FuzzFn'.", &err);
				}
				else if (fmtKind == 1)
				{
					tolua_error(L, "#vinvalid variable assignment.", &err);
				}
				else
				{
					tolua_error(L, "plain tolua error", nullptr);
				}
				break;
			}
		}
	}

	lua_gc(L, LUA_GCCOLLECT, 0);
	return 0;
}

void FuzzDirectApi(const uint8_t * Data, size_t Size)
{
	AllocLimit lim;
	FuzzEnv env;
	lua_State * L = lua_newstate(LimitedAlloc, &lim);
	if (L == nullptr)
	{
		return;
	}

	OpenSandboxedLibs(L);
	RegisterToLuaBindings(L, &env);
	lua_sethook(L, InstructionLimitHook, LUA_MASKCOUNT, 5000);

	FuzzBase * b = env.AllocBase(10);
	FuzzDerived * d = env.AllocDerived(20, "hello");
	FuzzGrandChild * gc = env.AllocGrandChild(30, 99);
	FuzzOther * o = env.AllocOther(3.14);

	FuzzedDataProvider fdp(Data, Size);
	DirectApiContext ctx{ &fdp, &env, b, d, gc, o };
	(void)lua_cpcall(L, RunDirectApiProtected, &ctx);

	lua_close(L);
}

// ---------------------------------------------------------------------------
// Mode 1: Adversarial Lua script execution
// ---------------------------------------------------------------------------

void SetupScriptGlobals(lua_State * L, FuzzEnv & env)
{
	FuzzBase * b = env.AllocBase(10);
	FuzzDerived * d = env.AllocDerived(20, "init");
	FuzzGrandChild * gc = env.AllocGrandChild(30, 99);
	FuzzOther * o = env.AllocOther(2.5);

	tolua_pushusertype(L, b, "FuzzBase");
	lua_setglobal(L, "gBase");

	tolua_pushusertype(L, d, "FuzzDerived");
	lua_setglobal(L, "gDerived");

	tolua_pushusertype(L, gc, "FuzzGrandChild");
	lua_setglobal(L, "gGrandChild");

	tolua_pushusertype(L, o, "FuzzOther");
	lua_setglobal(L, "gOther");

	FuzzBase * cb = env.AllocBase(77);
	tolua_pushusertype(L, cb, "const FuzzBase");
	lua_setglobal(L, "gConstBase");

	// Lightuserdata pointing to a live FuzzBase so tolua.cast(gLightBase, "FuzzBase")
	// exercises the lightuserdata path in tolua_bnd_cast (tolua_map.c:211).
	tolua_pushuserdata(L, b);
	lua_setglobal(L, "gLightBase");
}

void FuzzAdversarialLua(const uint8_t * Data, size_t Size)
{
	// Reject binary Lua 5.1 bytecode (prefix 0x1b), same as FuzzDepLua.cpp
	if ((Size > 0) && (Data[0] == 0x1b))
	{
		return;
	}

	AllocLimit lim;
	FuzzEnv env;
	lua_State * L = lua_newstate(LimitedAlloc, &lim);
	if (L == nullptr)
	{
		return;
	}

	OpenSandboxedLibs(L);
	RegisterToLuaBindings(L, &env);
	SetupScriptGlobals(L, env);
	lua_sethook(L, InstructionLimitHook, LUA_MASKCOUNT, 5000);

	if ((Size > 0) && ((Data[0] & 0x01) != 0) && (Size <= 16384))
	{
		// Also exercise tolua_dobuffer (tolua_map.c:697)
		std::vector<char> buf(Data, Data + Size);
		tolua_dobuffer(L, buf.data(), static_cast<unsigned int>(buf.size()), "fuzz_tolua_dobuf");
	}
	else if (luaL_loadbuffer(L, reinterpret_cast<const char *>(Data), Size, "fuzz_tolua") == 0)
	{
		(void)lua_pcall(L, 0, 0, 0);
	}

	lua_gc(L, LUA_GCCOLLECT, 0);
	lua_close(L);
}

// ---------------------------------------------------------------------------
// Mode 2: Structured Lua scenario generator (high-coverage ToLua++ exercise)
// ---------------------------------------------------------------------------

void FuzzStructuredLua(const uint8_t * Data, size_t Size)
{
	FuzzedDataProvider fdp(Data, Size);

	static const char * const kObjs[] = {
		"gBase", "gDerived", "gGrandChild", "gOther", "gConstBase", "tmp"
	};
	static const char * const kTypes[] = {
		"FuzzBase", "const FuzzBase", "FuzzDerived", "FuzzGrandChild", "FuzzOther"
	};

	std::string script = "local tmp = FuzzBase:Create(5)\n";
	int steps = fdp.ConsumeIntegralInRange<int>(1, 24);
	for (int i = 0; (i < steps) && (fdp.remaining_bytes() > 0); ++i)
	{
		const char * obj = fdp.PickValueInArray(kObjs);
		const char * obj2 = fdp.PickValueInArray(kObjs);
		const char * ty = fdp.PickValueInArray(kTypes);
		int num = fdp.ConsumeIntegralInRange<int>(-2, 6);
		uint8_t op = fdp.ConsumeIntegralInRange<uint8_t>(0, 26);

		script += "pcall(function() ";
		switch (op)
		{
			case 0:  script += "local v = " + std::string(obj) + ".Value"; break;
			case 1:  script += std::string(obj) + ".Value = " + std::to_string(num); break;
			case 2:  script += "local v = " + std::string(obj) + ".ReadOnly"; break;
			case 3:  script += std::string(obj) + ".ReadOnly = " + std::to_string(num); break;
			case 4:  script += "local v = " + std::string(obj) + ".Tag; " + std::string(obj) + ".Tag = 'abc'"; break;
			case 5:  script += "local v = " + std::string(obj) + ".Extra; local w = " + std::string(obj) + ".Weight"; break;
			case 6:  script += "local v = " + std::string(obj) + ".Arr[" + std::to_string(num) + "]"; break;
			case 7:  script += std::string(obj) + ".Arr[" + std::to_string(num) + "] = " + std::to_string(num * 3); break;
			case 8:  script += "local v = " + std::string(obj) + ".ConstArr[" + std::to_string(num) + "]; " + std::string(obj) + ".ConstArr[0] = 1"; break;
			case 9:  script += "local v = " + std::string(obj) + "[" + std::to_string(num) + "]; " + std::string(obj) + "[" + std::to_string(num) + "] = 7"; break;
			case 10: script += "local r = " + std::string(obj) + " + " + std::string(obj2) + "; r = " + std::string(obj) + " - " + std::string(obj2); break;
			case 11: script += "local r = " + std::string(obj) + " * " + std::string(obj2) + "; r = " + std::string(obj) + " / " + std::string(obj2); break;
			case 12: script += "local r = (" + std::string(obj) + " < " + std::string(obj2) + ") or (" + std::string(obj) + " <= " + std::string(obj2) + ") or (" + std::string(obj) + " == " + std::string(obj2) + ")"; break;
			case 13: script += "tmp = FuzzBase(" + std::to_string(num) + "); gOther()"; break;
			case 14: script += "tmp = FuzzDerived:Create(" + std::to_string(num) + ", 't'); tmp = FuzzGrandChild:Create(1, 2); tmp = FuzzOther:Create(3.5)"; break;
			case 15: script += std::string(obj) + ":AcceptBase(" + std::string(obj2) + "); " + std::string(obj) + ":AcceptDerived(" + std::string(obj2) + ")"; break;
			case 16: script += "local t = tolua.type(" + std::string(obj) + "); local t2 = tolua.type(FuzzBase); local t3 = tolua.type({}); local t4 = tolua.type(123)"; break;
			case 17: script += "local c = tolua.cast(" + std::string(obj) + ", '" + std::string(ty) + "'); local c2 = tolua.cast(gLightBase, 'FuzzBase')"; break;
			case 18: script += "local t = {}; tolua.inherit(t, " + std::string(obj) + "); gBase:AcceptBase(t); tolua.setpeer(" + std::string(obj) + ", { custom = 123 }); local p = tolua.getpeer(" + std::string(obj) + "); local x = " + std::string(obj) + ".custom"; break;
			case 19: script += "tolua.setpeer(" + std::string(obj) + ", nil); local p = tolua.getpeer(" + std::string(obj) + ")"; break;
			case 20: script += "tolua.takeownership(" + std::string(obj) + "); tolua.releaseownership(" + std::string(obj) + ")"; break;
			case 21: script += "FuzzMod.Counter = " + std::to_string(num) + "; local c = FuzzMod.Counter; FuzzMod.Items[0] = c; local it = FuzzMod.Items[0]; FuzzMod.Ping(); local m = FuzzMod.MAGIC; FuzzMod.Dyn = c; local miss = FuzzMod.NoSuch"; break;
			case 22: script += "local mt = { __index = function() return " + std::to_string(num) + " end, __newindex = function() error('ni') end, __tostring = function() return 'bad' end }; local t = setmetatable({}, mt); tolua.setpeer(" + std::string(obj) + ", t); local x = " + std::string(obj) + ".missing; " + std::string(obj) + ".missing = 1"; break;
			case 23: script += "collectgarbage('collect')"; break;
			case 24: script += "local t = setmetatable({}, { __index = function() error('idx') end }); gBase:AcceptBase(t)"; break;
			case 25: script += "local x = gOther[1]; gOther[1] = 2; local eq = (gOther == gBase); local s = gOther + gOther"; break;
			case 26: script += "local p = newproxy and newproxy(true); if p then getmetatable(p).__gc = function() collectgarbage('step') end end"; break;
		}
		script += " end)\n";
	}

	FuzzAdversarialLua(reinterpret_cast<const uint8_t *>(script.data()), script.size());
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 32768)
	{
		return 0;
	}

	const uint8_t mode = Data[0] % 3;
	if (mode == 0)
	{
		FuzzDirectApi(Data + 1, Size - 1);
	}
	else if (mode == 1)
	{
		FuzzAdversarialLua(Data + 1, Size - 1);
	}
	else
	{
		FuzzStructuredLua(Data + 1, Size - 1);
	}
	return 0;
}
