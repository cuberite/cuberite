
// ToLuaBindingsTest.cpp

// Unit tests for Cuberite's ToLua++ code-generation output and generated bindings invariants.
//
// Layer A: Executes real Lua code against live bindings freshly generated at build time via
//          Cuberite's lua + lib/tolua++/src/bin/lua/all.lua + src/Bindings/BindingsProcessor.lua
//          over 11 standalone Cuberite headers + test-only inheritance hierarchies.
// Layer B: Verifies static integrity across Cuberite's full src/Bindings/AllToLua.pkg,
//          CMake/GenerateBindings.cmake, and generated src/Bindings/Bindings.cpp (~50k lines).

#include "Globals.h"
#include "../TestHelpers.h"

#include "ClientHandle.h"
#include "TestHierarchy.h"

extern "C"
{
	#include "lua/src/lua.h"
	#include "lua/src/lualib.h"
	#include "lua/src/lauxlib.h"
}

#include "tolua++/include/tolua++.h"
#include "TestBindings.h"

#include <cmath>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>





// Minimal mock required by src/CompositeChat.cpp (matches tests/CompositeChat/ClientHandle.cpp):
AString cClientHandle::FormatMessageType(bool a_ShouldShowPrefixes, eMessageType a_MsgType, const AString & a_AdditionalData)
{
	UNUSED(a_ShouldShowPrefixes);
	UNUSED(a_MsgType);
	UNUSED(a_AdditionalData);
	return "<FormatMessageType mocked>";
}





namespace
{

/** RAII wrapper for a fresh lua_State with standard libraries and TestBindings opened. */
class cTestLuaState
{
public:
	cTestLuaState(void)
	{
		m_L = luaL_newstate();
		TEST_NOTEQUAL(m_L, nullptr);
		luaL_openlibs(m_L);
		tolua_TestBindings_open(m_L);
	}

	~cTestLuaState(void)
	{
		if (m_L != nullptr)
		{
			lua_close(m_L);
		}
	}

	cTestLuaState(const cTestLuaState &) = delete;
	cTestLuaState & operator = (const cTestLuaState &) = delete;

	lua_State * Get(void) const { return m_L; }

	/** Executes a Lua chunk and asserts it succeeds, leaving the stack balanced. */
	void RunOk(const char * a_Code, const char * a_Desc = "")
	{
		int TopBefore = lua_gettop(m_L);
		int LoadRes = luaL_loadstring(m_L, a_Code);
		if (LoadRes != 0)
		{
			AString Err = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
			lua_settop(m_L, TopBefore);
			TEST_FAIL(fmt::format("Lua syntax/load error ({}): {}", a_Desc, Err));
		}
		int CallRes = lua_pcall(m_L, 0, 0, 0);
		if (CallRes != 0)
		{
			AString Err = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
			lua_settop(m_L, TopBefore);
			TEST_FAIL(fmt::format("Lua runtime error ({}): {}", a_Desc, Err));
		}
		TEST_EQUAL_MSG(lua_gettop(m_L), TopBefore, fmt::format("Lua stack imbalance after {}", a_Desc));
	}

	/** Executes a Lua chunk and asserts it fails with a Lua error (never crashes). */
	AString RunExpectError(const char * a_Code, const char * a_Desc = "")
	{
		int TopBefore = lua_gettop(m_L);
		int LoadRes = luaL_loadstring(m_L, a_Code);
		if (LoadRes != 0)
		{
			AString Err = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
			lua_settop(m_L, TopBefore);
			TEST_FAIL(fmt::format("Unexpected Lua syntax error in RunExpectError ({}): {}", a_Desc, Err));
		}
		int CallRes = lua_pcall(m_L, 0, 0, 0);
		if (CallRes == 0)
		{
			lua_settop(m_L, TopBefore);
			TEST_FAIL(fmt::format("Expected Lua error but succeeded ({}): {}", a_Desc, a_Code));
		}
		AString Err = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
		lua_settop(m_L, TopBefore);
		TEST_FALSE(Err.empty());
		return Err;
	}

	/** Executes a Lua chunk that must NOT crash (may either succeed or return a clean Lua error). */
	int RunNoCrash(const char * a_Code, AString & a_OutErr)
	{
		int TopBefore = lua_gettop(m_L);
		int LoadRes = luaL_loadstring(m_L, a_Code);
		if (LoadRes != 0)
		{
			a_OutErr = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
			lua_settop(m_L, TopBefore);
			TEST_FAIL(fmt::format("Unexpected Lua syntax error in RunNoCrash: {}", a_OutErr));
		}
		int CallRes = lua_pcall(m_L, 0, 0, 0);
		if (CallRes != 0)
		{
			a_OutErr = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "<non-string error>";
		}
		else
		{
			a_OutErr.clear();
		}
		lua_settop(m_L, TopBefore);
		return CallRes;
	}

private:
	lua_State * m_L;
};





/** Reads an entire file into a string; fails the test if the file cannot be opened. */
static AString ReadFileText(const AString & a_Path)
{
	std::ifstream File(a_Path, std::ios::in | std::ios::binary);
	if (!File.is_open())
	{
		TEST_FAIL(fmt::format("Failed to open file: {}", a_Path));
	}
	std::ostringstream Stream;
	Stream << File.rdbuf();
	return Stream.str();
}





/** Checks that a global class table exists in Lua and contains all listed member names. */
static void VerifyClassMembersInLua(
	cTestLuaState & a_Lua,
	const char * a_ClassName,
	const std::vector<const char *> & a_ExpectedMembers
)
{
	lua_State * L = a_Lua.Get();
	int Top = lua_gettop(L);

	lua_getglobal(L, a_ClassName);
	TEST_EQUAL_MSG(lua_type(L, -1), LUA_TTABLE, fmt::format("Global {} should be a table", a_ClassName));

	// Verify table is non-empty:
	lua_pushnil(L);
	bool HasAnyEntry = (lua_next(L, -2) != 0);
	if (HasAnyEntry)
	{
		lua_pop(L, 2);
	}
	TEST_TRUE(HasAnyEntry);

	for (const char * Member : a_ExpectedMembers)
	{
		lua_getfield(L, -1, Member);
		bool Present = !lua_isnil(L, -1);
		lua_pop(L, 1);
		TEST_EQUAL_MSG(Present, true, fmt::format("Missing member {}.{}", a_ClassName, Member));
	}

	lua_settop(L, Top);
}





// ============================================================================
// Layer A — Live execution of real tolua++-generated bindings
// ============================================================================

/** Verifies class registration, non-empty class tables, expected methods (including
modern C++ constexpr constructors, override, final, and const noexcept), and functional
round-trips across all standalone Cuberite classes bound in TestBindings.pkg. */
static void TestClassRegistrationAndMethods(void)
{
	LOG("Layer A.1: TestClassRegistrationAndMethods");
	cTestLuaState Lua;

	VerifyClassMembersInLua(Lua, "Vector3i", {
		"new", "new_local", ".call", "Set", "HasNonZeroLength",
		"Length", "SqrLength", "Dot", "Cross", "Equals", "TurnCW", "TurnCCW",
	});
	VerifyClassMembersInLua(Lua, "Vector3f", {
		"new", "new_local", ".call", "Set", "Normalize", "NormalizeCopy",
		"Length", "SqrLength", "Dot", "Cross", "Floor", "Ceil",
	});
	VerifyClassMembersInLua(Lua, "Vector3d", {
		"new", "new_local", ".call", "Set", "Normalize", "NormalizeCopy",
		"Length", "SqrLength", "Dot", "Cross", "Floor", "Ceil",
	});
	VerifyClassMembersInLua(Lua, "cCuboid", {
		"new", "Sort", "DifX", "DifY", "DifZ", "GetVolume", "DoesIntersect",
		"IsCompletelyInside", "Expand", "Clamp", "ClampSize", "ClampX", "ClampY", "ClampZ",
		"IsSorted", "Engulf",
	});
	VerifyClassMembersInLua(Lua, "cBoundingBox", {
		"new", "Move", "Expand", "DoesIntersect", "Union", "IsInside",
		"GetMinX", "GetMinY", "GetMinZ", "GetMaxX", "GetMaxY", "GetMaxZ",
		"GetMin", "GetMax",
	});
	VerifyClassMembersInLua(Lua, "cColor", {
		"new", "IsValid", "SetColor", "SetRed", "SetGreen", "SetBlue",
		"GetRed", "GetGreen", "GetBlue", "Clear",
		"COLOR_MIN", "COLOR_MAX", "COLOR_LIMIT", "COLOR_NONE",
	});
	VerifyClassMembersInLua(Lua, "cUUID", {
		"new", "Compare", "IsNil", "FromString", "ToShortString", "ToLongString",
		"Version", "Variant", "GenerateVersion3",
	});
	VerifyClassMembersInLua(Lua, "cEnchantments", {
		"new", "Add", "AddFromString", "Count", "ToString",
		"GetLevel", "SetLevel", "Clear", "IsEmpty",
		"CanAddEnchantment", "StringToEnchantmentID",
		"enchProtection", "enchSharpness", "enchUnbreaking", "enchFortune",
	});
	VerifyClassMembersInLua(Lua, "cCompositeChat", {
		"GetMessageType", "GetAdditionalMessageTypeData", "ExtractText", "CreateJsonString",
	});
	VerifyClassMembersInLua(Lua, "cIniFile", {
		"new", "noID", "CaseSensitive", "CaseInsensitive",
		"ReadFile", "WriteFile", "Flush", "Clear",
		"HasValue", "FindKey", "FindValue", "GetNumKeys",
		"AddKeyName", "GetValue", "GetValueSet", "GetValueSetI", "GetValueSetB",
		"AddValue", "SetValue", "SetValueI", "DeleteValue",
		"AddKeyComment", "GetKeyComment", "DeleteKeyComment",
	});
	VerifyClassMembersInLua(Lua, "cChatColor", {
		"Black", "Blue", "Green", "Red", "Bold", "Italic", "Plain",
	});
	VerifyClassMembersInLua(Lua, "cTestBase", {
		"new", "GetBaseTag", "GetValue", "SetValue",
		"VirtualValue", "ConstNoexceptValue", "MutableNoexceptInc", "ConstexprDoubled",
		"AcceptsBase", "AcceptsBasePtr", "AcceptsInt", "AcceptsDouble", "AcceptsUInt8", "AcceptsString",
	});
	VerifyClassMembersInLua(Lua, "cTestMid", {
		"new", "GetMidTag", "VirtualValue", "AcceptsMid",
	});
	VerifyClassMembersInLua(Lua, "cTestLeaf", {
		"new", "GetLeafTag", "VirtualValue",
	});

	// Functional round-trips exercising real generated C++ wrapper functions:
	Lua.RunOk(R"(
		-- Vector3d / Vector3i / Vector3f (constexpr constructors, fields, operators, methods):
		local v = Vector3d(3, 4, 0)
		assert(v.x == 3 and v.y == 4 and v.z == 0)
		assert(math.abs(v:Length() - 5.0) < 1e-9)
		assert(v:HasNonZeroLength() == true)
		local vn = v:NormalizeCopy()
		assert(math.abs(vn.x - 0.6) < 1e-9 and math.abs(vn.y - 0.8) < 1e-9)
		local vsum = v + Vector3d(1, 2, 3)
		assert(vsum.x == 4 and vsum.y == 6 and vsum.z == 3)
		local vi = Vector3i(2, 3, 4)
		assert(vi:Dot(Vector3i(5, 6, 7)) == 2*5 + 3*6 + 4*7)
		local vf = Vector3f(1.5, 2.5, 3.5)
		local vfl = vf:Floor()
		assert(vfl.x == 1 and vfl.y == 2 and vfl.z == 3)

		-- cCuboid:
		local cub = cCuboid(Vector3i(10, 20, 30), Vector3i(1, 2, 3))
		assert(not cub:IsSorted())
		cub:Sort()
		assert(cub:IsSorted())
		assert(cub:DifX() == 9 and cub:DifY() == 18 and cub:DifZ() == 27)
		assert(cub:GetVolume() == 10 * 19 * 28)
		cub:Engulf(Vector3i(12, 20, 30))
		assert(cub:DifX() == 11)
		local inner = cCuboid(Vector3i(2, 3, 4), Vector3i(5, 6, 7))
		assert(inner:IsCompletelyInside(cub))
		assert(cub:DoesIntersect(inner))

		-- cBoundingBox (overloaded ctors, instance + static IsInside, Union):
		local bb1 = cBoundingBox(0, 10, 0, 10, 0, 10)
		local bb2 = cBoundingBox(Vector3d(5, 5, 5), Vector3d(15, 15, 15))
		assert(bb1:IsInside(5, 5, 5))
		assert(not bb1:IsInside(20, 5, 5))
		assert(bb1:DoesIntersect(bb2))
		local u = bb1:Union(bb2)
		assert(u:GetMinX() == 0 and u:GetMaxX() == 15)
		assert(cBoundingBox:IsInside(Vector3d(0, 0, 0), Vector3d(1, 1, 1), 0.5, 0.5, 0.5))

		-- cColor:
		local col = cColor()
		assert(not col:IsValid())
		col:SetColor(12, 34, 56)
		assert(col:IsValid())
		assert(col:GetRed() == 12 and col:GetGreen() == 34 and col:GetBlue() == 56)
		col:SetGreen(99)
		assert(col:GetGreen() == 99)
		col:Clear()
		assert(not col:IsValid())

		-- cUUID:
		local nilUuid = cUUID()
		assert(nilUuid:IsNil())
		local parsed = cUUID()
		assert(parsed:FromString("d188b264-8cc3-11e7-bb31-be2e44b06b34"))
		assert(not parsed:IsNil())
		assert(parsed:ToShortString() == "d188b2648cc311e7bb31be2e44b06b34")
		assert(parsed:ToLongString() == "d188b264-8cc3-11e7-bb31-be2e44b06b34")
		assert(parsed:Compare(parsed) == 0)
		local v3 = cUUID:GenerateVersion3("OfflinePlayer:TestUser")
		assert(v3:Version() == 3)

		-- cEnchantments:
		local ench = cEnchantments("16=5;34=3")
		assert(not ench:IsEmpty())
		assert(ench:Count() == 2)
		assert(ench:GetLevel(cEnchantments.enchSharpness) == 5)
		assert(ench:GetLevel(cEnchantments.enchUnbreaking) == 3)
		ench:SetLevel(cEnchantments.enchLooting, 2)
		assert(ench:Count() == 3)
		assert(cEnchantments:StringToEnchantmentID("sharpness") == cEnchantments.enchSharpness)
		local ench2 = cEnchantments(ench:ToString())
		assert(ench == ench2)
		ench:Clear()
		assert(ench:IsEmpty())

		-- cIniFile (modern C++ override methods: AddKeyName, SetValue, GetValue, HasValue, DeleteValue):
		local ini = cIniFile()
		assert(ini:GetNumKeys() == 0)
		local keyId = ini:AddKeyName("SectionA")
		assert(keyId >= 0)
		assert(ini:SetValue("SectionA", "Greeting", "Hello"))
		assert(ini:HasValue("SectionA", "Greeting"))
		assert(ini:GetValue("SectionA", "Greeting", "Default") == "Hello")
		assert(ini:GetValueSetI("SectionA", "Count", 42) == 42)
		assert(ini:GetValueSetB("SectionA", "Flag", true) == true)
		assert(ini:DeleteValue("SectionA", "Greeting"))
		assert(not ini:HasValue("SectionA", "Greeting"))

		-- StringUtils & Defines global functions:
		assert(TrimString("  cuberite \t ") == "cuberite")
		assert(NoCaseCompare("AbC", "aBc") == 0)
		assert(StripColorCodes(cChatColor.Red .. "Alert") == "Alert")
		assert(BlockFaceToString(BLOCK_FACE_YP) == "BLOCK_FACE_YP")
		assert(ReverseBlockFace(BLOCK_FACE_YP) == BLOCK_FACE_YM)
		assert(RotateBlockFaceCW(BLOCK_FACE_ZM) == BLOCK_FACE_XP)
		assert(IsValidBlock(1) == true)
		assert(IsValidBlock(-5) == false)
		assert(ClickActionToString(caLeftClick) == "caLeftClick")
	)", "functional round-trips");
}





/** Verifies tolua_super inheritance transitivity, metatable method lookup, polymorphic
dispatch (override / final / const noexcept), shared tolua_ubox for valid hierarchies,
AND demonstrates the exact GH #1789 failure when a derived class is registered before its base. */
static void TestInheritanceAndToluaSuper(void)
{
	LOG("Layer A.2: TestInheritanceAndToluaSuper");
	cTestLuaState Lua;

	// 1. Properly ordered 3-level hierarchy: cTestBase -> cTestMid -> cTestLeaf
	Lua.RunOk(R"(
		local reg = debug.getregistry()
		local super = reg.tolua_super
		assert(type(super) == "table", "tolua_super missing from registry")

		local mtBase = reg["cTestBase"]
		local mtMid  = reg["cTestMid"]
		local mtLeaf = reg["cTestLeaf"]
		assert(type(mtBase) == "table" and type(mtMid) == "table" and type(mtLeaf) == "table")

		-- Verify transitive tolua_super entries:
		assert(super[mtMid]["cTestBase"] == true, "cTestMid missing cTestBase in tolua_super")
		assert(super[mtMid]["const cTestMid"] == true)
		assert(super[mtMid]["const cTestBase"] == true, "cTestMid missing const cTestBase in tolua_super")

		assert(super[mtLeaf]["cTestMid"] == true, "cTestLeaf missing cTestMid in tolua_super")
		assert(super[mtLeaf]["cTestBase"] == true, "cTestLeaf missing transitive cTestBase in tolua_super")
		assert(super[mtLeaf]["const cTestLeaf"] == true)
		assert(super[mtLeaf]["const cTestMid"] == true)
		assert(super[mtLeaf]["const cTestBase"] == true, "cTestLeaf missing transitive const cTestBase in tolua_super")

		-- Verify tolua_ubox is shared across the entire properly-ordered hierarchy:
		assert(mtBase.tolua_ubox ~= nil)
		assert(mtMid.tolua_ubox == mtBase.tolua_ubox, "cTestMid did not inherit cTestBase tolua_ubox")
		assert(mtLeaf.tolua_ubox == mtBase.tolua_ubox, "cTestLeaf did not inherit cTestBase tolua_ubox")

		-- Verify runtime method inheritance, virtual dispatch (override / final), const noexcept, and upcasts:
		local b = cTestBase(10)
		local m = cTestMid(20)
		local l = cTestLeaf(30)

		assert(b:GetBaseTag() == 100 and b:VirtualValue() == 1 and b:ConstNoexceptValue(5) == 15)
		assert(b:MutableNoexceptInc(7) == 17 and b:GetValue() == 17)
		assert(b:ConstexprDoubled(21) == 42)
		b:SetValue(10)
		assert(m:GetBaseTag() == 100 and m:GetMidTag() == 200 and m:VirtualValue() == 2 and m:ConstNoexceptValue(5) == 25)
		assert(l:GetBaseTag() == 100 and l:GetMidTag() == 200 and l:GetLeafTag() == 300 and l:VirtualValue() == 3 and l:ConstNoexceptValue(5) == 35)

		-- Upcast passing to base/mid parameter slots:
		assert(b:AcceptsBase(b) == 11)
		assert(b:AcceptsBase(m) == 12)
		assert(b:AcceptsBase(l) == 13)
		assert(b:AcceptsBasePtr(l) == 3)
		assert(b:AcceptsBasePtr(nil) == -1)
		assert(m:AcceptsMid(l) == 203)
	)", "valid 3-level hierarchy");

	// Downcast (passing cTestBase where cTestMid is required) MUST be rejected:
	Lua.RunExpectError(R"(
		local b = cTestBase(10)
		local m = cTestMid(20)
		m:AcceptsMid(b)
	)", "reject base passed as mid");

	// 2. Deliberately misordered 3-level hierarchy (cBadOrderBase -> cBadOrderLeaf -> cBadOrderMid):
	//    Reproduces GH #1789: cBadOrderLeaf loses transitivity to cBadOrderBase AND splits tolua_ubox!
	Lua.RunOk(R"(
		local reg = debug.getregistry()
		local super = reg.tolua_super
		local mtBadBase = reg["cBadOrderBase"]
		local mtBadMid  = reg["cBadOrderMid"]
		local mtBadLeaf = reg["cBadOrderLeaf"]

		-- Direct parent exists, but grandparent is MISSING due to registration order:
		assert(super[mtBadLeaf]["cBadOrderMid"] == true)
		assert(super[mtBadLeaf]["cBadOrderBase"] == nil, "Expected GH #1789 transitivity loss for misordered hierarchy")

		-- tolua_ubox was also split because cBadOrderMid had no ubox when cBadOrderLeaf registered:
		assert(mtBadLeaf.tolua_ubox ~= mtBadBase.tolua_ubox, "Expected split tolua_ubox for misordered hierarchy")
	)", "GH #1789 runtime mechanism check");

	Lua.RunExpectError(R"(
		local bb = cBadOrderBase()
		local bl = cBadOrderLeaf()
		bb:AcceptsBadBase(bl)
	)", "GH #1789 misordered leaf rejected as grandparent");
}





/** Verifies that null/nil self, wrong primitive types, wrong usertypes, missing args,
extra args, nil const-ref args, and manually boxed nullptr userdata are cleanly rejected
via Lua errors and never crash or dereference NULL. */
static void TestNullAndWrongTypeSelfRejection(void)
{
	LOG("Layer A.3: TestNullAndWrongTypeSelfRejection");
	cTestLuaState Lua;

	const std::vector<std::pair<const char *, const char *>> InvalidCalls =
	{
		// nil self:
		{ "Vector3d.Length(nil)",                 "Vector3d nil self" },
		{ "Vector3i.Dot(nil, Vector3i(1,2,3))",   "Vector3i nil self" },
		{ "cCuboid.GetVolume(nil)",               "cCuboid nil self" },
		{ "cBoundingBox.GetMinX(nil)",            "cBoundingBox nil self" },
		{ "cColor.GetRed(nil)",                   "cColor nil self" },
		{ "cUUID.ToLongString(nil)",              "cUUID nil self" },
		{ "cEnchantments.Count(nil)",             "cEnchantments nil self" },
		{ "cIniFile.GetNumKeys(nil)",             "cIniFile nil self" },
		{ "cTestBase.GetBaseTag(nil)",            "cTestBase nil self" },

		// Missing self:
		{ "Vector3d.Length()",                    "Vector3d missing self" },
		{ "cCuboid.GetVolume()",                  "cCuboid missing self" },
		{ "cColor.SetRed()",                      "cColor missing self" },
		{ "cTestBase.VirtualValue()",             "cTestBase missing self" },

		// Wrong primitive types as self:
		{ "Vector3d.Length(42)",                  "number as self" },
		{ "Vector3d.Length('not a vector')",      "string as self" },
		{ "cCuboid.Sort(true)",                   "boolean as self" },
		{ "cColor.GetRed({})",                    "empty table as self" },
		{ "cUUID.IsNil(function() end)",          "function as self" },
		{ "cIniFile.Clear(123.45)",               "float as self" },

		// Wrong usertype as self:
		{ "cColor.GetRed(Vector3d(1, 2, 3))",     "Vector3d as cColor self" },
		{ "cCuboid.Sort(cUUID())",                "cUUID as cCuboid self" },
		{ "cIniFile.Clear(cColor())",             "cColor as cIniFile self" },
		{ "cEnchantments.Count(cCuboid())",       "cCuboid as cEnchantments self" },
		{ "cTestLeaf.GetLeafTag(cTestBase())",    "base as derived self" },
		{ "cTestMid.GetMidTag(cTestBase())",      "base as mid self" },

		// Extra trailing arguments:
		{ "Vector3d(1, 2, 3):Length(999)",        "extra arg to Vector3d:Length" },
		{ "cColor(1, 2, 3):GetRed('extra')",      "extra arg to cColor:GetRed" },
		{ "TrimString('a', 'b')",                 "extra arg to TrimString" },

		// nil passed for non-null const-reference / value-type parameters:
		{ "cCuboid():DoesIntersect(nil)",         "nil const-ref to cCuboid:DoesIntersect" },
		{ "cBoundingBox(0,1,0,1,0,1):Union(nil)", "nil const-ref to cBoundingBox:Union" },
		{ "cTestBase():AcceptsBase(nil)",         "nil const-ref to cTestBase:AcceptsBase" },
		{ "cTestBase():AcceptsBasePtr(cColor())", "wrong usertype to cTestBase:AcceptsBasePtr" },

		// Static method called without class table (dot instead of colon):
		{ "cUUID.GenerateVersion3('OfflinePlayer:Test')", "cUUID static dot-call missing class table" },
		{ "cEnchantments.StringToEnchantmentID('sharpness')", "cEnchantments static dot-call missing class table" },

		// Wrong argument types to constructors & methods:
		{ "Vector3d('not_a_number', 0, 0)",       "non-numeric string to Vector3d ctor" },
		{ "cTestBase():AcceptsInt('abc')",        "non-numeric string to AcceptsInt" },
		{ "cTestBase():AcceptsInt({})",           "table to AcceptsInt" },
		{ "cTestBase():AcceptsString(cColor())",  "usertype to AcceptsString" },
		{ "cUUID():FromString({})",               "table to cUUID:FromString" },
	};

	for (const auto & Entry : InvalidCalls)
	{
		Lua.RunExpectError(Entry.first, Entry.second);
	}

	// Manually construct a userdata with the valid "cTestBase" metatable whose inner C++ pointer is NULL.
	// Generated code MUST check `if (!self) tolua_error(...)` instead of dereferencing nullptr!
	lua_State * L = Lua.Get();
	int Top = lua_gettop(L);
	void ** BoxedNull = static_cast<void **>(lua_newuserdata(L, sizeof(void *)));
	*BoxedNull = nullptr;
	luaL_getmetatable(L, "cTestBase");
	TEST_EQUAL(lua_type(L, -1), LUA_TTABLE);
	lua_setmetatable(L, -2);
	lua_setglobal(L, "g_NullTestBase");
	TEST_EQUAL(lua_gettop(L), Top);

	AString NullSelfErr = Lua.RunExpectError("g_NullTestBase:GetBaseTag()", "boxed nullptr self");
	TEST_NOTEQUAL(NullSelfErr.find("invalid 'self'"), AString::npos);
	AString NullSelfErr2 = Lua.RunExpectError("g_NullTestBase:VirtualValue()", "boxed nullptr virtual self");
	TEST_NOTEQUAL(NullSelfErr2.find("invalid 'self'"), AString::npos);
}





/** Tests NaN (0/0), +Inf (1/0), -Inf (-1/0), and huge doubles (1e20, -1e20, 1e308, -1e308)
passed to floating-point, enum-validated, and integer-parameter generated bindings. */
static void TestNumericEdgeCasesNaNInfHuge(void)
{
	LOG("Layer A.4: TestNumericEdgeCasesNaNInfHuge");
	cTestLuaState Lua;

	// 1. Floating-point generated bindings: must not crash and must preserve IEEE-754 semantics.
	Lua.RunOk(R"(
		local nan = 0 / 0
		local pinf = 1 / 0
		local ninf = -1 / 0

		local vd = Vector3d(nan, pinf, ninf)
		assert(vd.x ~= vd.x, "NaN x should remain NaN")
		assert(vd.y == pinf and vd.z == ninf)
		local len = vd:Length()
		assert(len ~= len or len == pinf)
		vd:Normalize()

		local vInf = Vector3d(pinf, pinf, pinf)
		vInf:Normalize()

		local vHuge = Vector3d(1e20, -1e20, 1e308)
		local _ = vHuge:Length()
		local _ = vHuge:SqrLength()

		local vf = Vector3f(nan, pinf, -1e20)
		local _ = vf:Length()

		local bb = cBoundingBox(nan, pinf, ninf, 1e20, -1e20, 0)
		local _ = bb:IsInside(nan, pinf, ninf)
		local _ = bb:IsInside(0, 0, 0)
		bb:Move(1e20, -1e20, nan)
		bb:Expand(nan, pinf, ninf)

		local b = cTestBase()
		local rNan = b:AcceptsDouble(nan)
		assert(rNan ~= rNan)
		assert(b:AcceptsDouble(pinf) == pinf)
		assert(b:AcceptsDouble(ninf) == ninf)
		assert(b:AcceptsDouble(1e20) == 1e20)
		assert(b:AcceptsDouble(-1e20) == -1e20)
	)", "floating-point NaN/Inf/huge edge cases");

	// 2. Enum-validated generated bindings: tolua_is<Enum> checks (val >= min && val <= max),
	//    so NaN, +Inf, -Inf, 1e20, and -1e20 MUST all be cleanly rejected with Lua errors.
	const std::vector<const char *> BadEnumCalls =
	{
		"BlockFaceToString(0/0)",
		"BlockFaceToString(1/0)",
		"BlockFaceToString(-1/0)",
		"BlockFaceToString(1e20)",
		"BlockFaceToString(-1e20)",
		"ReverseBlockFace(0/0)",
		"ReverseBlockFace(1/0)",
		"ReverseBlockFace(-1/0)",
		"ReverseBlockFace(1e20)",
		"ReverseBlockFace(-1e20)",
		"RotateBlockFaceCW(0/0)",
		"MirrorBlockFaceY(1e308)",
	};
	for (const char * Code : BadEnumCalls)
	{
		Lua.RunExpectError(Code, Code);
	}

	// 3. Integer-parameter generated bindings:
	//    BindingsProcessor.lua rewrites tolua_tonumber() casts into tolua_safe_number_cast<T>(),
	//    so NaN/Inf/out-of-range doubles clamp deterministically with ZERO float-cast-overflow UB:
	Lua.RunOk(R"(
		local b = cTestBase()
		assert(b:AcceptsInt(0/0) == 0, "NaN -> 0")
		assert(b:AcceptsInt(1/0) == 0, "+Inf -> 0")
		assert(b:AcceptsInt(-1/0) == 0, "-Inf -> 0")
		assert(b:AcceptsInt(1e20) == 2147483647, "1e20 -> INT_MAX")
		assert(b:AcceptsInt(-1e20) == -2147483648, "-1e20 -> INT_MIN")
		assert(b:AcceptsUInt8(0/0) == 0, "NaN uint8 -> 0")
		assert(b:AcceptsUInt8(1/0) == 0, "+Inf uint8 -> 0")
		assert(b:AcceptsUInt8(-1/0) == 0, "-Inf uint8 -> 0")
		assert(b:AcceptsUInt8(1e20) == 255, "1e20 uint8 -> 255")
		assert(b:AcceptsUInt8(-1e20) == 0, "-1e20 uint8 -> 0")
	)", "deterministic UB-free clamping in tolua_safe_number_cast");

	const std::vector<const char *> IntEdgeCalls =
	{
		"local _ = Vector3i(0/0, 1/0, -1/0)",
		"local _ = Vector3i(1e20, -1e20, 1e308)",
		"local _ = cCuboid(0/0, 1/0, -1/0)",
		"local _ = cCuboid(1e20, -1e20, 0)",
		"local _ = cColor(0/0, 1/0, -1/0)",
		"local _ = cColor(1e20, -1e20, 1e308)",
		"local c = cColor(); c:SetRed(0/0); c:SetGreen(1/0); c:SetBlue(1e20)",
		"local e = cEnchantments(); e:SetLevel(0/0, 1e20); e:GetLevel(-1e20)",
		"local b = cTestBase(); b:AcceptsInt(0/0); b:AcceptsInt(1/0); b:AcceptsInt(-1/0); b:AcceptsInt(1e20); b:AcceptsInt(-1e20)",
		"local b = cTestBase(); b:AcceptsUInt8(0/0); b:AcceptsUInt8(1/0); b:AcceptsUInt8(-1/0); b:AcceptsUInt8(1e20); b:AcceptsUInt8(-1e20)",
		"local _ = IsValidBlock(0/0); local _ = IsValidBlock(1/0); local _ = IsValidBlock(1e20)",
		"local _ = IsValidItem(0/0); local _ = IsValidItem(-1/0); local _ = IsValidItem(-1e20)",
		"local _ = ClickActionToString(0/0); local _ = ClickActionToString(1e20)",
	};
	AString Err;
	for (const char * Code : IntEdgeCalls)
	{
		Lua.RunNoCrash(Code, Err);
	}
}





/** Tests re-entrant and malicious Lua tables with hostile metamethods (__index, __tostring,
__tonumber, __len, __eq, __call, .c_instance) passed as self and as arguments. */
static void TestMaliciousMetatableTables(void)
{
	LOG("Layer A.5: TestMaliciousMetatableTables");
	cTestLuaState Lua;

	// 1. Table whose __index throws a Lua error (triggers inside tolua's push_table_instance!):
	Lua.RunExpectError(R"(
		local evil = setmetatable({}, {
			__index = function() error("boom from __index") end
		})
		cTestBase.GetBaseTag(evil)
	)", "throwing __index as self");

	Lua.RunExpectError(R"(
		local evil = setmetatable({}, {
			__index = function() error("boom from __index arg") end
		})
		cTestBase():AcceptsBase(evil)
	)", "throwing __index as usertype arg");

	// 2. Table whose __index returns a wrong-type userdata for ".c_instance":
	Lua.RunExpectError(R"(
		local wrongUdata = setmetatable({}, {
			__index = function(t, k)
				if k == ".c_instance" then return cColor(1, 2, 3) end
				return nil
			end
		})
		cTestBase.GetBaseTag(wrongUdata)
	)", "wrong-type .c_instance via __index");

	// 3. Re-entrant __index that triggers GC and mutates table during type check:
	Lua.RunExpectError(R"(
		local reentrant = {}
		setmetatable(reentrant, {
			__index = function(t, k)
				collectgarbage("collect")
				rawset(t, k, "mutated")
				return 12345
			end
		})
		cTestBase():AcceptsBase(reentrant)
	)", "re-entrant GC + mutation in __index");

	// 4. Self-referential table with non-userdata ".c_instance":
	Lua.RunExpectError(R"(
		local selfRef = {}
		selfRef[".c_instance"] = selfRef
		cTestBase.GetBaseTag(selfRef)
	)", "self-referential .c_instance table");

	// 5. Valid tolua.inherit / .c_instance delegation via table MUST work safely:
	Lua.RunOk(R"(
		local wrapped = {}
		local realBase = cTestBase(77)
		tolua.inherit(wrapped, realBase)
		assert(cTestBase.GetValue(wrapped) == 77)
		assert(realBase:AcceptsBase(wrapped) == 78)
	)", "valid tolua.inherit .c_instance table");

	// 6. Table with throwing __tostring passed to string-expecting generated bindings:
	const std::vector<const char *> HostileTostringCalls =
	{
		"local t = setmetatable({}, { __tostring = function() error('boom __tostring') end }); TrimString(t)",
		"local t = setmetatable({}, { __tostring = function() error('boom __tostring') end }); cUUID():FromString(t)",
		"local t = setmetatable({}, { __tostring = function() error('boom __tostring') end }); cIniFile():AddKeyName(t)",
		"local t = setmetatable({}, { __tostring = function() error('boom __tostring') end }); cTestBase():AcceptsString(t)",
		"local t = setmetatable({}, { __tostring = function() return {} end }); TrimString(t)",
		"local t = setmetatable({}, { __tostring = function() return 'sneaky' end }); TrimString(t)",
		"local t = setmetatable({}, { __tonumber = function() return 42 end }); cTestBase():AcceptsInt(t)",
		"local t = setmetatable({}, { __call = function() error('boom __call') end }); cTestBase():AcceptsBase(t)",
		"local t = setmetatable({}, { __eq = function() error('boom __eq') end }); cTestBase():AcceptsBase(t)",
	};
	for (const char * Code : HostileTostringCalls)
	{
		Lua.RunExpectError(Code, Code);
	}

	// Verify Lua state is still completely healthy and usable after all hostile calls:
	Lua.RunOk(R"(
		collectgarbage("collect")
		local v = Vector3d(6, 8, 0)
		assert(math.abs(v:Length() - 10.0) < 1e-9)
	)", "post-hostile sanity check");
}





// ============================================================================
// Layer B — Full src/Bindings/AllToLua.pkg & src/Bindings/Bindings.cpp checks
// ============================================================================

struct sClassRegistration
{
	AString LuaName;
	AString CType;
	AString BaseType;
	size_t LineNumber;
	size_t OrderIndex;
};

struct sParsedBindings
{
	std::unordered_set<AString> UserTypes;
	std::vector<sClassRegistration> Classes;
	std::unordered_map<AString, size_t> ClassByCType;
	std::unordered_map<AString, size_t> ClassByLuaName;
	std::unordered_map<AString, std::unordered_set<AString>> ClassMethods;
};





/** Parses tolua_reg_types() and tolua_AllToLua_open() from Cuberite's generated Bindings.cpp. */
static sParsedBindings ParseFullBindingsCpp(const AString & a_BindingsCppPath)
{
	AString Content = ReadFileText(a_BindingsCppPath);
	sParsedBindings Result;

	// Parse tolua_usertype(tolua_S,"TypeName");
	static const std::regex ReUserType(R"re(tolua_usertype\s*\(\s*tolua_S\s*,\s*"([^"]+)"\s*\))re");
	// Parse tolua_cclass(tolua_S,"LuaName","CType","BaseType",...);
	static const std::regex ReCClass(R"re(tolua_cclass\s*\(\s*tolua_S\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]*)"\s*,)re");
	// Parse tolua_beginmodule(tolua_S,"Name");
	static const std::regex ReBeginMod(R"re(tolua_beginmodule\s*\(\s*tolua_S\s*,\s*"([^"]+)"\s*\))re");
	// Parse tolua_endmodule(tolua_S);
	static const std::regex ReEndMod(R"re(tolua_endmodule\s*\(\s*tolua_S\s*\))re");
	// Parse tolua_function(tolua_S,"FuncName",...);
	static const std::regex ReFunc(R"re(tolua_function\s*\(\s*tolua_S\s*,\s*"([^"]+)"\s*,)re");

	std::istringstream Stream(Content);
	AString Line;
	size_t LineNum = 0;
	bool InOpenFn = false;
	bool InCFallbackBranch = false;
	std::vector<AString> ModuleStack;

	while (std::getline(Stream, Line))
	{
		++LineNum;

		if (!InOpenFn)
		{
			if (Line.find("tolua_usertype(") != AString::npos)
			{
				std::smatch Match;
				if (std::regex_search(Line, Match, ReUserType))
				{
					Result.UserTypes.insert(Match[1].str());
				}
			}
			// Match the definition of tolua_AllToLua_open, not the forward declaration ending with ';':
			if ((Line.find("tolua_AllToLua_open") != AString::npos) && (Line.find(';') == AString::npos))
			{
				InOpenFn = true;
			}
			continue;
		}

		// Stop once we pass the end of tolua_AllToLua_open (at luaopen_AllToLua):
		if (Line.find("luaopen_AllToLua") != AString::npos)
		{
			break;
		}

		// tolua++ emits `#ifdef __cplusplus` / `tolua_cclass(..., collector)` / `#else` / `tolua_cclass(..., nullptr)` / `#endif`.
		// Ignore the `#else` C-fallback branch so each class is counted once (matching C++ builds).
		if (Line.find("#ifdef __cplusplus") != AString::npos)
		{
			InCFallbackBranch = false;
			continue;
		}
		if (Line.find("#else") != AString::npos)
		{
			InCFallbackBranch = true;
			continue;
		}
		if (Line.find("#endif") != AString::npos)
		{
			InCFallbackBranch = false;
			continue;
		}
		if (InCFallbackBranch || (Line.find("tolua_") == AString::npos))
		{
			continue;
		}

		std::smatch Match;
		if ((Line.find("tolua_cclass(") != AString::npos) && std::regex_search(Line, Match, ReCClass))
		{
			sClassRegistration Reg;
			Reg.LuaName = Match[1].str();
			Reg.CType = Match[2].str();
			Reg.BaseType = Match[3].str();
			Reg.LineNumber = LineNum;
			Reg.OrderIndex = Result.Classes.size();

			Result.ClassByCType[Reg.CType] = Reg.OrderIndex;
			Result.ClassByLuaName[Reg.LuaName] = Reg.OrderIndex;
			Result.Classes.push_back(std::move(Reg));
		}
		else if ((Line.find("tolua_beginmodule(") != AString::npos) && std::regex_search(Line, Match, ReBeginMod))
		{
			ModuleStack.push_back(Match[1].str());
		}
		else if ((Line.find("tolua_endmodule(") != AString::npos) && std::regex_search(Line, Match, ReEndMod))
		{
			if (!ModuleStack.empty())
			{
				ModuleStack.pop_back();
			}
		}
		else if (!ModuleStack.empty() && (Line.find("tolua_function(") != AString::npos) && std::regex_search(Line, Match, ReFunc))
		{
			Result.ClassMethods[ModuleStack.back()].insert(Match[1].str());
		}
	}

	return Result;
}





/** Verifies AllToLua.pkg file references exist, have no duplicates, and stay in sync
with CMake/GenerateBindings.cmake's BINDING_DEPENDENCIES list. */
static void TestAllToLuaPkgConsistency(void)
{
	LOG("Layer B.1: TestAllToLuaPkgConsistency");
	const AString SourceDir = CUBERITE_SOURCE_DIR;
	const AString PkgPath = SourceDir + "/src/Bindings/AllToLua.pkg";
	const AString CMakePath = SourceDir + "/CMake/GenerateBindings.cmake";

	AString PkgText = ReadFileText(PkgPath);
	AString CMakeText = ReadFileText(CMakePath);

	static const std::regex ReCFile(R"re(\$cfile\s+"([^"]+)")re");
	std::set<AString> PkgNormalized;

	auto Begin = std::sregex_iterator(PkgText.begin(), PkgText.end(), ReCFile);
	auto End = std::sregex_iterator();
	for (auto It = Begin; It != End; ++It)
	{
		AString RawRel = (*It)[1].str();

		// Normalize relative to src/ (matching src/Bindings/CheckBindingsDependencies.lua):
		AString Norm;
		if (RawRel.rfind("../", 0) == 0)
		{
			Norm = RawRel.substr(3);
		}
		else
		{
			Norm = "Bindings/" + RawRel;
		}

		// Verify referenced header exists on disk:
		AString FullPath = SourceDir + "/src/" + Norm;
		std::ifstream Check(FullPath);
		TEST_EQUAL_MSG(Check.is_open(), true, fmt::format("AllToLua.pkg references missing file: {}", FullPath));

		// Verify no duplicate $cfile entries:
		auto Inserted = PkgNormalized.insert(Norm);
		TEST_EQUAL_MSG(Inserted.second, true, fmt::format("Duplicate $cfile in AllToLua.pkg: {}", Norm));
	}

	TEST_GREATER_THAN_OR_EQUAL(PkgNormalized.size(), static_cast<size_t>(50));

	// Extract BINDING_DEPENDENCIES from CMake/GenerateBindings.cmake:
	size_t DepStart = CMakeText.find("set(BINDING_DEPENDENCIES");
	TEST_NOTEQUAL(DepStart, AString::npos);
	size_t DepEnd = CMakeText.find(')', DepStart);
	TEST_NOTEQUAL(DepEnd, AString::npos);
	AString DepBlock = CMakeText.substr(DepStart + strlen("set(BINDING_DEPENDENCIES"), DepEnd - DepStart - strlen("set(BINDING_DEPENDENCIES"));

	std::set<AString> CMakeDeps;
	std::istringstream DepStream(DepBlock);
	AString Token;
	while (DepStream >> Token)
	{
		if (
			(Token == "Bindings/AllToLua.pkg") ||
			(Token == "Bindings/BindingsProcessor.lua") ||
			(Token == "tolua")
		)
		{
			continue;
		}
		CMakeDeps.insert(Token);
	}

	for (const AString & File : PkgNormalized)
	{
		TEST_EQUAL_MSG(
			CMakeDeps.count(File), static_cast<size_t>(1),
			fmt::format("AllToLua.pkg entry '{}' is missing from CMake/GenerateBindings.cmake", File)
		);
	}
	for (const AString & File : CMakeDeps)
	{
		TEST_EQUAL_MSG(
			PkgNormalized.count(File), static_cast<size_t>(1),
			fmt::format("CMake/GenerateBindings.cmake entry '{}' is missing from AllToLua.pkg", File)
		);
	}
}





/** Verifies across Cuberite's entire generated src/Bindings/Bindings.cpp that every
tolua_cclass(Derived, Base) registers Base BEFORE Derived (preventing GH #1789 regressions),
and that every referenced CType and BaseType is registered in tolua_reg_types(). */
static void TestFullBindingsInheritanceOrder(const sParsedBindings & a_Parsed)
{
	LOG("Layer B.2: TestFullBindingsInheritanceOrder (%zu classes)", a_Parsed.Classes.size());
	TEST_GREATER_THAN_OR_EQUAL(a_Parsed.Classes.size(), static_cast<size_t>(70));

	// Intentional non-exported C++ interface (see IniFile.h:69-70); zero GH #1789 ordering violations allowed:
	static const std::set<std::pair<AString, AString>> KnownPreExistingViolations =
	{
		{ "cIniFile", "cSettingsRepositoryInterface" },
	};

	std::vector<AString> UnexpectedViolations;
	size_t CheckedEdges = 0;

	for (const sClassRegistration & Cls : a_Parsed.Classes)
	{
		// Every registered class CType must appear in tolua_reg_types():
		TEST_EQUAL_MSG(
			a_Parsed.UserTypes.count(Cls.CType), static_cast<size_t>(1),
			fmt::format("Class '{}' (line {}) missing from tolua_reg_types()", Cls.CType, Cls.LineNumber)
		);

		if (Cls.BaseType.empty())
		{
			continue;
		}

		++CheckedEdges;

		// Every referenced BaseType must also appear in tolua_reg_types():
		TEST_EQUAL_MSG(
			a_Parsed.UserTypes.count(Cls.BaseType), static_cast<size_t>(1),
			fmt::format("Base class '{}' of '{}' (line {}) missing from tolua_reg_types()", Cls.BaseType, Cls.CType, Cls.LineNumber)
		);

		auto BaseIt = a_Parsed.ClassByCType.find(Cls.BaseType);
		const bool IsKnown = (KnownPreExistingViolations.count({ Cls.CType, Cls.BaseType }) > 0);

		if (BaseIt == a_Parsed.ClassByCType.end())
		{
			AString Msg = fmt::format(
				"Derived '{}' (line {}) references base '{}' which is never registered via tolua_cclass",
				Cls.CType, Cls.LineNumber, Cls.BaseType
			);
			if (IsKnown)
			{
				LOG("  [KNOWN PRE-EXISTING] %s", Msg.c_str());
			}
			else
			{
				UnexpectedViolations.push_back(Msg);
			}
		}
		else if (BaseIt->second >= Cls.OrderIndex)
		{
			const sClassRegistration & BaseCls = a_Parsed.Classes[BaseIt->second];
			AString Msg = fmt::format(
				"GH #1789 ordering violation: '{}' (line {}, idx {}) registered BEFORE its base '{}' (line {}, idx {})",
				Cls.CType, Cls.LineNumber, Cls.OrderIndex, BaseCls.CType, BaseCls.LineNumber, BaseCls.OrderIndex
			);
			if (IsKnown)
			{
				LOG("  [KNOWN PRE-EXISTING] %s", Msg.c_str());
			}
			else
			{
				UnexpectedViolations.push_back(Msg);
			}
		}
	}

	TEST_GREATER_THAN_OR_EQUAL(CheckedEdges, static_cast<size_t>(35));

	if (!UnexpectedViolations.empty())
	{
		AString Combined;
		for (const AString & V : UnexpectedViolations)
		{
			Combined += "\n  - " + V;
		}
		TEST_FAIL(fmt::format("Found {} unexpected inheritance-order violations in Bindings.cpp:{}", UnexpectedViolations.size(), Combined));
	}
}





/** Verifies that all key exported Cuberite classes are present in Bindings.cpp with their
expected parent classes and expected exported methods (including methods annotated with
modern C++ override / constexpr in Cuberite headers). */
static void TestFullBindingsKeyClassesAndMethods(const sParsedBindings & a_Parsed)
{
	LOG("Layer B.3: TestFullBindingsKeyClassesAndMethods");

	struct sExpectedClassSpec
	{
		const char * LuaName;
		const char * ExpectedCType;
		const char * ExpectedBase;
		std::vector<const char *> RequiredMethods;
	};

	const std::vector<sExpectedClassSpec> ExpectedClasses =
	{
		{ "Vector3i",              "Vector3<int>",          "",                             { "new", "Set", "Length", "SqrLength", "Dot", "Cross", "Equals" } },
		{ "Vector3f",              "Vector3<float>",        "",                             { "new", "Set", "Length", "Normalize", "Floor", "Ceil" } },
		{ "Vector3d",              "Vector3<double>",       "",                             { "new", "Set", "Length", "Normalize", "Floor", "Ceil" } },
		{ "cEntity",               "cEntity",               "",                             { "GetUniqueID", "GetEntityType", "GetPosX", "GetWorld", "TeleportToCoords", "IsPlayer", "IsPawn", "TakeDamage" } },
		{ "cPawn",                 "cPawn",                 "cEntity",                      { "AddEntityEffect", "RemoveEntityEffect", "HasEntityEffect", "ClearEntityEffects" } },
		{ "cPlayer",               "cPlayer",               "cPawn",                        { "GetName", "GetClientHandle", "GetInventory", "GetEquippedItem", "IsFireproof", "Heal", "GetEyeHeight" } },
		{ "cMonster",              "cMonster",              "cPawn",                        { "GetMobType", "GetMobFamily", "IsBaby", "MoveToPosition" } },
		{ "cProjectileEntity",     "cProjectileEntity",     "cEntity",                      { "GetProjectileKind", "IsInGround" } },
		{ "cArrowEntity",          "cArrowEntity",          "cProjectileEntity",            { "GetPickupState", "IsCritical", "CanPickup" } },
		{ "cWorld",                "cWorld",                "",                             { "GetName", "GetDimension", "GetGameMode", "BroadcastChat", "BroadcastEntityAnimation", "SpawnMob", "IsWeatherWetAt", "WakeUpSimulators" } },
		{ "cClientHandle",         "cClientHandle",         "",                             { "GetUsername", "GetIPString", "Kick", "GetPlayer" } },
		{ "cBlockArea",            "cBlockArea",            "",                             { "new", "Clear", "CopyTo", "CopyFrom", "GetSizeX", "GetSizeY", "GetSizeZ", "Fill" } },
		{ "cItem",                 "cItem",                 "",                             { "new", "Empty", "Clear", "IsEmpty", "IsEqual", "CopyOne", "AddCount", "GetMaxDamage", "DamageItem" } },
		{ "cEnchantments",         "cEnchantments",         "",                             { "new", "Add", "AddFromString", "Count", "ToString", "GetLevel", "SetLevel", "Clear", "IsEmpty" } },
		{ "cCuboid",               "cCuboid",               "",                             { "new", "Sort", "GetVolume", "DoesIntersect", "Expand", "Clamp" } },
		{ "cBoundingBox",          "cBoundingBox",          "",                             { "new", "Move", "Expand", "DoesIntersect", "Union", "IsInside" } },
		{ "cColor",                "cColor",                "",                             { "new", "IsValid", "SetColor", "GetRed", "GetGreen", "GetBlue", "Clear" } },
		{ "cUUID",                 "cUUID",                 "",                             { "new", "Compare", "IsNil", "FromString", "ToShortString", "ToLongString", "GenerateVersion3" } },
		{ "cCompositeChat",        "cCompositeChat",        "",                             { "GetMessageType", "ExtractText", "CreateJsonString" } },
		{ "cIniFile",              "cIniFile",              "cSettingsRepositoryInterface", { "new", "ReadFile", "WriteFile", "Flush", "HasValue", "AddKeyName", "GetValue", "GetValueSet", "SetValue", "DeleteValue" } },
		{ "cWindow",               "cWindow",               "",                             { "GetWindowID", "GetWindowType", "GetWindowTitle", "GetSlot", "SetSlot" } },
		{ "cLuaWindow",            "cLuaWindow",            "cWindow",                      { "delete", "GetContents" } },
		{ "cBlockEntity",          "cBlockEntity",          "",                             { "GetPosX", "GetPosY", "GetPosZ", "GetBlockType", "GetWorld" } },
		{ "cBlockEntityWithItems", "cBlockEntityWithItems", "cBlockEntity",                 { "GetContents", "GetSlot", "SetSlot" } },
		{ "cChestEntity",          "cChestEntity",          "cBlockEntityWithItems",        {} },
		{ "cFurnaceEntity",        "cFurnaceEntity",        "cBlockEntityWithItems",        { "GetFuelBurnTimeLeft", "GetTimeCooked", "GetInputSlot" } },
		{ "cDropSpenserEntity",    "cDropSpenserEntity",    "cBlockEntityWithItems",        { "Activate" } },
		{ "cDispenserEntity",      "cDispenserEntity",      "cDropSpenserEntity",           { "SpawnProjectileFromDispenser" } },
		{ "cBeaconEntity",         "cBeaconEntity",         "cBlockEntityWithItems",        { "IsActive", "GetBeaconLevel", "CalculatePyramidLevel" } },
		{ "cPlugin",               "cPlugin",               "",                             { "GetName", "GetVersion", "IsLoaded" } },
		{ "cPluginLua",            "cPluginLua",            "cPlugin",                      {} },
	};

	for (const sExpectedClassSpec & Spec : ExpectedClasses)
	{
		auto It = a_Parsed.ClassByLuaName.find(Spec.LuaName);
		TEST_EQUAL_MSG(
			It != a_Parsed.ClassByLuaName.end(), true,
			fmt::format("Key class '{}' not registered in Bindings.cpp", Spec.LuaName)
		);

		const sClassRegistration & Reg = a_Parsed.Classes[It->second];
		TEST_EQUAL_MSG(Reg.CType, Spec.ExpectedCType, fmt::format("Unexpected CType for {}", Spec.LuaName));
		TEST_EQUAL_MSG(Reg.BaseType, Spec.ExpectedBase, fmt::format("Unexpected BaseType for {}", Spec.LuaName));

		auto MethodsIt = a_Parsed.ClassMethods.find(Spec.LuaName);
		for (const char * Method : Spec.RequiredMethods)
		{
			bool HasMethod = (MethodsIt != a_Parsed.ClassMethods.end()) && (MethodsIt->second.count(Method) > 0);
			TEST_EQUAL_MSG(
				HasMethod, true,
				fmt::format("Expected method {}.{} missing from Bindings.cpp (possible silent tolua++ parse drop!)", Spec.LuaName, Method)
			);
		}
	}
}

}  // namespace





IMPLEMENT_TEST_MAIN("ToLuaBindings",
	// Layer A — Live generated binding execution:
	TestClassRegistrationAndMethods();
	TestInheritanceAndToluaSuper();
	TestNullAndWrongTypeSelfRejection();
	TestNumericEdgeCasesNaNInfHuge();
	TestMaliciousMetatableTables();

	// Layer B — Full AllToLua.pkg / Bindings.cpp static integrity:
	TestAllToLuaPkgConsistency();
	const sParsedBindings FullBindings = ParseFullBindingsCpp(AString(CUBERITE_SOURCE_DIR) + "/src/Bindings/Bindings.cpp");
	TestFullBindingsInheritanceOrder(FullBindings);
	TestFullBindingsKeyClassesAndMethods(FullBindings);
)
