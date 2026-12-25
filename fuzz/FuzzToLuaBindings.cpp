// FuzzToLuaBindings.cpp
//
// libFuzzer + ASan + UBSan harness that fuzzes Cuberite's REAL tolua++-generated
// C++ binding functions (generated at CMake build time via lib/tolua++/src/bin/lua/all.lua
// and src/Bindings/BindingsProcessor.lua) for standalone/value-type Cuberite classes:
//   Vector3d, Vector3f, Vector3i, cCuboid, cBoundingBox, cColor, cUUID,
//   cEnchantments, cItem, cItems, cItemGrid, cCompositeChat, cIniFile,
//   cBlockArea, cChunkDesc, cCraftingGrid, cCraftingRecipe, cBlockInfo,
//   cChatColor, plus free functions from StringUtils.h, Defines.h, BiomeDef.h,
//   and BlockType.h.
//
// Modes:
//   Mode 0: Raw Lua script fuzzing directly against all bound Cuberite classes/functions
//   Mode 1: Structured adversarial method & free-function dispatch (NaN, +/-Inf, 1e20,
//           INT_MIN/INT_MAX, negative indices, huge/NUL strings, empty/metamethod tables,
//           nil/wrong-type self, repeated GC cycles)
//   Mode 2: Cross-type / ownership / reflection / property .get/.set / operator /
//           value-type copy & delete lifecycle stress

#include "Globals.h"

extern "C"
{
	#include "lua/src/lua.h"
	#include "lua/src/lauxlib.h"
	#include "lua/src/lualib.h"
}
#include "tolua++/include/tolua++.h"
#include "FuzzToLuaBindings_gen.h"

#include "BiomeDef.h"
#include "BlockArea.h"
#include "BlockInfo.h"
#include "BlockType.h"
#include "BoundingBox.h"
#include "ChatColor.h"
#include "Color.h"
#include "CompositeChat.h"
#include "CraftingRecipes.h"
#include "Cuboid.h"
#include "Defines.h"
#include "Enchantments.h"
#include "Generating/ChunkDesc.h"
#include "IniFile.h"
#include "Item.h"
#include "ItemGrid.h"
#include "StringUtils.h"
#include "UUID.h"
#include "Vector3.h"

#include "Blocks/BlockHandler.h"
#include "BlockEntities/BlockEntity.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include <fuzzer/FuzzedDataProvider.h>


////////////////////////////////////////////////////////////////////////////////
// Minimal cBlockHandler / cBlockEntity stubs needed by BlockArea.cpp & ChunkDesc.cpp
// (cBoundingBox uses the real src/BoundingBox.cpp implementation):

cBoundingBox cBlockHandler::GetPlacementCollisionBox(
	BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE, BLOCKTYPE
) const
{
	return cBoundingBox(0, 0, 0, 0, 0, 0);
}

void cBlockHandler::OnUpdate(cChunkInterface &, cWorldInterface &, cBlockPluginInterface &, cChunk &, Vector3i) const {}
void cBlockHandler::OnNeighborChanged(cChunkInterface &, Vector3i, eBlockFace) const {}
void cBlockHandler::NeighborChanged(cChunkInterface &, Vector3i, eBlockFace) {}
cItems cBlockHandler::ConvertToPickups(NIBBLETYPE, const cItem *) const { return cItems(); }
bool cBlockHandler::CanBeAt(const cChunk &, Vector3i, NIBBLETYPE) const { return true; }
bool cBlockHandler::IsUseable() const { return false; }
bool cBlockHandler::DoesIgnoreBuildCollision(const cWorld &, const cItem &, Vector3i, NIBBLETYPE, eBlockFace, bool) const
{
	return m_BlockType == E_BLOCK_AIR;
}
void cBlockHandler::Check(cChunkInterface &, cBlockPluginInterface &, Vector3i, cChunk &) const {}
ColourID cBlockHandler::GetMapBaseColourID(NIBBLETYPE) const { return 0; }
bool cBlockHandler::IsInsideBlock(Vector3d, NIBBLETYPE) const { return true; }

const cBlockHandler & cBlockHandler::For(BLOCKTYPE)
{
	static cBlockHandler Handler(E_BLOCK_AIR);
	return Handler;
}

bool cBlockEntity::IsBlockEntityBlockType(BLOCKTYPE a_BlockType)
{
	switch (a_BlockType)
	{
		case E_BLOCK_BEACON:
		case E_BLOCK_BED:
		case E_BLOCK_BREWING_STAND:
		case E_BLOCK_CHEST:
		case E_BLOCK_COMMAND_BLOCK:
		case E_BLOCK_DISPENSER:
		case E_BLOCK_DROPPER:
		case E_BLOCK_ENDER_CHEST:
		case E_BLOCK_FLOWER_POT:
		case E_BLOCK_FURNACE:
		case E_BLOCK_HEAD:
		case E_BLOCK_HOPPER:
		case E_BLOCK_JUKEBOX:
		case E_BLOCK_LIT_FURNACE:
		case E_BLOCK_MOB_SPAWNER:
		case E_BLOCK_NOTE_BLOCK:
		case E_BLOCK_SIGN_POST:
		case E_BLOCK_TRAPPED_CHEST:
		case E_BLOCK_WALLSIGN:
			return true;
		default:
			return false;
	}
}

namespace
{

class cFuzzBlockEntity final : public cBlockEntity
{
public:
	cFuzzBlockEntity(BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta, Vector3i a_Pos, cWorld * a_World) :
		cBlockEntity(a_BlockType, a_BlockMeta, a_Pos, a_World)
	{
	}

	virtual void SendTo(cClientHandle &) override {}
	virtual bool UsedBy(cPlayer *) override { return false; }
};

}  // namespace

cBlockEntity::cBlockEntity(const BLOCKTYPE a_BlockType, const NIBBLETYPE a_BlockMeta, const Vector3i a_Pos, cWorld * const a_World) :
	m_Pos(a_Pos),
	m_RelX(a_Pos.x - cChunkDef::Width * FAST_FLOOR_DIV(a_Pos.x, cChunkDef::Width)),
	m_RelZ(a_Pos.z - cChunkDef::Width * FAST_FLOOR_DIV(a_Pos.z, cChunkDef::Width)),
	m_BlockType(a_BlockType),
	m_BlockMeta(a_BlockMeta),
	m_World(a_World)
{
}

cItems cBlockEntity::ConvertToPickups() const { return {}; }
void cBlockEntity::CopyFrom(const cBlockEntity &) {}
void cBlockEntity::Destroy() {}
void cBlockEntity::OnAddToWorld(cWorld &, cChunk &) {}
void cBlockEntity::OnRemoveFromWorld() {}
bool cBlockEntity::Tick(std::chrono::milliseconds, cChunk &) { return false; }

void cBlockEntity::SetPos(Vector3i a_NewPos)
{
	m_Pos = a_NewPos;
	m_RelX = a_NewPos.x - cChunkDef::Width * FAST_FLOOR_DIV(a_NewPos.x, cChunkDef::Width);
	m_RelZ = a_NewPos.z - cChunkDef::Width * FAST_FLOOR_DIV(a_NewPos.z, cChunkDef::Width);
}

OwnedBlockEntity cBlockEntity::Clone(Vector3i a_Pos)
{
	return CreateByBlockType(m_BlockType, m_BlockMeta, a_Pos, m_World);
}

OwnedBlockEntity cBlockEntity::CreateByBlockType(BLOCKTYPE a_BlockType, NIBBLETYPE a_BlockMeta, Vector3i a_Pos, cWorld * a_World)
{
	if (!IsBlockEntityBlockType(a_BlockType))
	{
		return nullptr;
	}
	return std::make_unique<cFuzzBlockEntity>(a_BlockType, a_BlockMeta, a_Pos, a_World);
}


////////////////////////////////////////////////////////////////////////////////
// Sandboxed Lua 5.1 environment + real tolua_FuzzToLua_open bindings:

namespace
{

struct AllocLimit
{
	size_t Used = 0;
	size_t Limit = 16 * 1024 * 1024;  // 16 MiB cap for Lua allocations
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

// Remove filesystem-touching methods from a tolua++ class table / metatable so
// fuzz inputs can never read or write arbitrary host files.
void DisableClassMethod(lua_State * L, const char * a_ClassName, const char * a_MethodName)
{
	lua_getglobal(L, a_ClassName);
	if (lua_istable(L, -1))
	{
		lua_pushstring(L, a_MethodName);
		lua_pushnil(L);
		lua_rawset(L, -3);
	}
	lua_pop(L, 1);

	luaL_getmetatable(L, a_ClassName);
	if (lua_istable(L, -1))
	{
		lua_pushstring(L, a_MethodName);
		lua_pushnil(L);
		lua_rawset(L, -3);
	}
	lua_pop(L, 1);
}

struct SandboxedToLuaEnv
{
	AllocLimit Lim;
	lua_State * L = nullptr;
	uint64_t RunsSinceRebuild = 0;

	// C++-owned helper instances pushed into Lua (non-owning usertypes) so methods on
	// classes without Lua constructors or needing pre-sized backing storage can be fuzzed:
	Vector3d V3d{ 1.5, 64.25, -3.75 };
	Vector3f V3f{ 1.5f, 64.25f, -3.75f };
	Vector3i V3i{ 1, 64, -3 };
	cCuboid Cuboid{ { 0, 0, 0 }, { 4, 4, 4 } };
	cBoundingBox BBox{ 0.0, 2.0, 0.0, 2.0, 0.0, 2.0 };
	cColor Color{ 128, 64, 32 };
	cUUID Uuid;
	cEnchantments Ench;
	cItem Item{ E_ITEM_DIAMOND_SWORD, 1, 0 };
	cItems Items;
	cCompositeChat Chat;
	cIniFile Ini;
	cBlockArea BlockArea;
	cItemGrid ItemGrid{ 3, 3 };
	cChunkDesc ChunkDesc{ { 0, 0 } };
	cCraftingGrid CraftGrid{ 3, 3 };
	cCraftingRecipe CraftRecipe{ CraftGrid };

	int RefGetProp = LUA_NOREF;
	int RefSetProp = LUA_NOREF;
	int RefOps[7] = { LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF };
	int RefLifecycle[18] = {
		LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF,
		LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF,
		LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF
	};
	int RefMmNum = LUA_NOREF;
	int RefMmStr = LUA_NOREF;
	int RefMmErr = LUA_NOREF;
	cUUID DefaultUuid;

	SandboxedToLuaEnv()
	{
		DefaultUuid.FromString("01234567-89ab-cdef-0123-456789abcdef");
		BlockArea.Create(4, 4, 4, cBlockArea::baTypes | cBlockArea::baMetas);
		Items.Add(Item);
		Chat.AddTextPart("hello");
		Ini.AddValue("Section", "Key", "Val");
		RebuildLuaState();
	}

	void ResetInstances()
	{
		V3d.Set(1.5, 64.25, -3.75);
		V3f.Set(1.5f, 64.25f, -3.75f);
		V3i.Set(1, 64, -3);
		Cuboid.Assign({ 0, 0, 0 }, { 4, 4, 4 });
		BBox = cBoundingBox(0.0, 2.0, 0.0, 2.0, 0.0, 2.0);
		Color.SetColor(128, 64, 32);
		Uuid = DefaultUuid;
		if (!Ench.IsEmpty())
		{
			Ench.Clear();
		}
		if (
			(Item.m_ItemType != E_ITEM_DIAMOND_SWORD) ||
			(Item.m_ItemCount != 1) ||
			(Item.m_ItemDamage != 0) ||
			!Item.m_CustomName.empty() ||
			!Item.m_Enchantments.IsEmpty() ||
			(Item.m_RepairCost != 0)
		)
		{
			Item = cItem(E_ITEM_DIAMOND_SWORD, 1, 0);
		}
		if (Items.Size() != 1)
		{
			Items.Clear();
			Items.Add(Item);
		}
		if (Chat.GetParts().size() != 1)
		{
			Chat.Clear();
			Chat.AddTextPart("hello");
		}
		if (Ini.GetNumKeys() != 1)
		{
			Ini.Clear();
			Ini.AddValue("Section", "Key", "Val");
		}
		if (
			(BlockArea.GetSizeX() != 4) ||
			(BlockArea.GetSizeY() != 4) ||
			(BlockArea.GetSizeZ() != 4) ||
			!BlockArea.HasBlockTypes() ||
			!BlockArea.HasBlockMetas()
		)
		{
			BlockArea.Create(4, 4, 4, cBlockArea::baTypes | cBlockArea::baMetas);
		}
		if (ItemGrid.GetFirstUsedSlot() != -1)
		{
			ItemGrid.Clear();
		}
		if (
			!CraftGrid.GetItem(0, 0).IsEmpty() ||
			!CraftRecipe.GetResult().IsEmpty()
		)
		{
			CraftGrid.Clear();
			CraftRecipe.Clear();
		}
	}

	int CompileHelperRef(const char * a_Code)
	{
		if ((luaL_loadstring(L, a_Code) == 0) && (lua_pcall(L, 0, 1, 0) == 0))
		{
			return luaL_ref(L, LUA_REGISTRYINDEX);
		}
		lua_settop(L, 0);
		return LUA_NOREF;
	}

	int CompileChunkRef(const char * a_Code)
	{
		if (luaL_loadstring(L, a_Code) == 0)
		{
			return luaL_ref(L, LUA_REGISTRYINDEX);
		}
		lua_settop(L, 0);
		return LUA_NOREF;
	}

	void RebuildLuaState()
	{
		if (L != nullptr)
		{
			lua_close(L);
			L = nullptr;
		}
		Lim.Used = 0;
		RunsSinceRebuild = 0;
		RefGetProp = LUA_NOREF;
		RefSetProp = LUA_NOREF;
		for (int & R : RefOps) { R = LUA_NOREF; }
		for (int & R : RefLifecycle) { R = LUA_NOREF; }
		RefMmNum = LUA_NOREF;
		RefMmStr = LUA_NOREF;
		RefMmErr = LUA_NOREF;

		L = lua_newstate(LimitedAlloc, &Lim);
		if (L == nullptr)
		{
			return;
		}

		// Open safe base/string/table/math libs only (NO os, io, package, debug):
		lua_pushcfunction(L, luaopen_base);
		lua_pushstring(L, "");
		lua_call(L, 1, 0);

		static const char * const kUnsafeGlobals[] = {
			"dofile", "loadfile", "load", "loadstring", "print", "module", "require"
		};
		for (const char * Name : kUnsafeGlobals)
		{
			lua_pushnil(L);
			lua_setglobal(L, Name);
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

		// Open tolua++ runtime + ALL real generated C++ bindings:
		tolua_open(L);
		tolua_FuzzToLua_open(L);

		// Strip filesystem I/O methods so fuzzing stays purely in-memory:
		DisableClassMethod(L, "cIniFile", "ReadFile");
		DisableClassMethod(L, "cIniFile", "WriteFile");
		DisableClassMethod(L, "cIniFile", "Flush");
		DisableClassMethod(L, "cBlockArea", "DumpToRawFile");

		// Pre-compile small helper closures once per Lua state for fast Modes 1 & 2:
		RefGetProp = CompileHelperRef("return function(obj, k) return obj[k] end");
		RefSetProp = CompileHelperRef("return function(obj, k, v) obj[k] = v end");
		RefOps[0] = CompileHelperRef("return function(a, b) return a + b end");
		RefOps[1] = CompileHelperRef("return function(a, b) return a - b end");
		RefOps[2] = CompileHelperRef("return function(a, b) return a * b end");
		RefOps[3] = CompileHelperRef("return function(a, b) return a / b end");
		RefOps[4] = CompileHelperRef("return function(a, b) return a == b end");
		RefOps[5] = CompileHelperRef("return function(a, b) return a < b end");
		RefOps[6] = CompileHelperRef("return function(a, b) return -a end");
		RefMmNum = CompileHelperRef("return function() return 1e20 end");
		RefMmStr = CompileHelperRef("return function() return 'bad\\0str' end");
		RefMmErr = CompileHelperRef("return function() error('mm_boom') end");

		static const char * const kLifecycleScripts[18] = {
			"local a = cItem(276, 1, 0); local b = cItem(a); local c = a:CopyOne(); a:AddCount(5)",
			"local a = cItem:new(1, 2, 3); tolua.takeownership(a); a:Empty()",
			"local a = cEnchantments('1=2;3=4'); local b = cEnchantments(a); b:AddFromString('5=6'); local s = b:ToString()",
			"local a = cEnchantments:new('0=1'); tolua.takeownership(a); a:Clear()",
			"local a = cBlockArea(); local b = cBlockArea(); g_BA:CopyTo(a); a:CopyTo(b); a:RotateCW(); b:MirrorXY()",
			"local a = cBlockArea:new(); tolua.takeownership(a); g_BA:CopyTo(a)",
			"local a = cCuboid(g_V3i, Vector3i(5, 6, 7)); local b = cCuboid(a); b:Sort(); b:Expand(1, 2, 3, 4, 5, 6)",
			"local a = cCuboid:new(0, 0, 0, 10, 10, 10); tolua.takeownership(a); a:ClampY(0, 255)",
			"local a = cBoundingBox(0, 1, 0, 1, 0, 1); local b = cBoundingBox(a); local c = a:Union(b)",
			"local a = cBoundingBox:new(g_V3d, 2.0); tolua.takeownership(a); a:Expand(1, 2, 3)",
			"g_Chat:Clear(); g_Chat:AddUrlPart('x', 'https://example.com'); g_Chat:ParseText('@2hello'); local t = g_Chat:ExtractText()",
			"local a = cIniFile:new(); tolua.takeownership(a); a:SetValue('s', 'k', 'v'); local v = a:GetValue('s', 'k')",
			"local a = Vector3d(1, 2, 3); local b = Vector3d(a); local c = a + b; local d = c - a; local e = d * 2",
			"local a = Vector3f:new(1, 2, 3); tolua.takeownership(a); a:Normalize()",
			"local a = Vector3i:new(1, 2, 3); tolua.takeownership(a); a:TurnCW()",
			"local a = cUUID:new(); tolua.takeownership(a); a:FromString('0123456789abcdef0123456789abcdef'); local s = a:ToLongString()",
			"local a = cColor:new(10, 20, 30); tolua.takeownership(a); a:SetRed(255)",
			"local a = cItems:new(); tolua.takeownership(a); a:Add(g_Item); a:Add(1, 2, 3); a:Delete(0)",
		};
		for (size_t i = 0; i < 18; ++i)
		{
			RefLifecycle[i] = CompileChunkRef(kLifecycleScripts[i]);
		}

		// Expose C++-owned instances as globals for both raw scripts and structured modes:
		PushGlobalUsertype("g_V3d", &V3d, "Vector3<double>");
		PushGlobalUsertype("g_V3f", &V3f, "Vector3<float>");
		PushGlobalUsertype("g_V3i", &V3i, "Vector3<int>");
		PushGlobalUsertype("g_Cuboid", &Cuboid, "cCuboid");
		PushGlobalUsertype("g_BBox", &BBox, "cBoundingBox");
		PushGlobalUsertype("g_Color", &Color, "cColor");
		PushGlobalUsertype("g_UUID", &Uuid, "cUUID");
		PushGlobalUsertype("g_Ench", &Ench, "cEnchantments");
		PushGlobalUsertype("g_Item", &Item, "cItem");
		PushGlobalUsertype("g_Items", &Items, "cItems");
		PushGlobalUsertype("g_Chat", &Chat, "cCompositeChat");
		PushGlobalUsertype("g_Ini", &Ini, "cIniFile");
		PushGlobalUsertype("g_BA", &BlockArea, "cBlockArea");
		PushGlobalUsertype("g_Grid", &ItemGrid, "cItemGrid");
		PushGlobalUsertype("g_ChunkDesc", &ChunkDesc, "cChunkDesc");
		PushGlobalUsertype("g_CraftGrid", &CraftGrid, "cCraftingGrid");
		PushGlobalUsertype("g_CraftRecipe", &CraftRecipe, "cCraftingRecipe");

		lua_settop(L, 0);
	}

	void PushGlobalUsertype(const char * a_GlobalName, void * a_Ptr, const char * a_TypeName)
	{
		tolua_pushusertype(L, a_Ptr, a_TypeName);
		lua_setglobal(L, a_GlobalName);
	}

	~SandboxedToLuaEnv()
	{
		if (L != nullptr)
		{
			lua_close(L);
		}
	}
};

// Class & method descriptors matching the real bound classes in FuzzToLua.pkg:
struct ClassDesc
{
	const char * LuaName;
	const char * CppTypeName;
	const char * GlobalInst;
	bool HasLuaCtor;
	const char * const * Methods;
	size_t NumMethods;
};

static const char * const kVecMethods[] = {
	"Set", "Normalize", "NormalizeCopy", "NormalizeCopy2", "Length", "SqrLength",
	"Dot", "Cross", "Equals", "EqualsEps", "AddedX", "AddedY", "AddedZ", "AddedXZ",
	"Clamp", "Floor", "Ceil", "Move", "TurnCCW", "TurnCW",
	"LineCoeffToXYPlane", "LineCoeffToXZPlane", "LineCoeffToYZPlane",
	"Abs", "HasNonZeroLength", "IsZero"
};

static const char * const kCuboidMethods[] = {
	"Assign", "Sort", "IsInside", "GetSizeX", "GetSizeY", "GetSizeZ",
	"GetVolume", "DoesIntersect", "Move", "Expand", "Clamp", "ClampSize",
	"ClampX", "ClampY", "ClampZ", "IsSorted", "Engulf"
};

static const char * const kBBoxMethods[] = {
	"Move", "Expand", "DoesIntersect", "Union", "IsInside",
	"GetMinX", "GetMinY", "GetMinZ", "GetMaxX", "GetMaxY", "GetMaxZ",
	"GetMin", "GetMax"
};

static const char * const kColorMethods[] = {
	"IsValid", "SetColor", "SetRed", "SetGreen", "SetBlue",
	"GetRed", "GetGreen", "GetBlue", "Clear"
};

static const char * const kUUIDMethods[] = {
	"FromString", "ToShortString", "ToLongString", "IsNil",
	"Version", "Variant", "Compare", "GenerateVersion3"
};

static const char * const kEnchMethods[] = {
	"AddFromString", "ToString", "GetLevel", "SetLevel", "Clear",
	"IsEmpty", "Count", "StringToEnchantmentID"
};

static const char * const kItemMethods[] = {
	"Empty", "Clear", "IsEmpty", "IsEqual", "IsSameType",
	"IsBothNameAndLoreEmpty", "IsCustomNameEmpty", "IsLoreEmpty",
	"CopyOne", "AddCount", "GetMaxDamage", "DamageItem", "IsDamageable",
	"IsFullStack", "GetMaxStackSize", "IsEnchantable", "GetEnchantability",
	"AddEnchantment", "AddEnchantmentsFromItem"
};

static const char * const kItemsMethods[] = {
	"Get", "Set", "Add", "Delete", "Clear", "Size",
	"Contains", "ContainsType", "AddItemGrid"
};

static const char * const kItemGridMethods[] = {
	"GetWidth", "GetHeight", "GetNumSlots", "GetSlotNum",
	"GetSlot", "SetSlot", "EmptySlot", "IsSlotEmpty", "Clear",
	"HowManyCanFit", "AddItem", "AddItems", "ChangeSlotCount",
	"DamageItem", "RemoveItem", "RemoveOneItem", "HowManyItems",
	"HasItems", "GetFirstEmptySlot", "GetFirstUsedSlot",
	"GetLastEmptySlot", "GetLastUsedSlot", "GetNextEmptySlot",
	"GetNextUsedSlot", "CopyToItems"
};

static const char * const kChatMethods[] = {
	"Clear", "AddTextPart", "AddClientTranslatedPart", "AddUrlPart",
	"AddRunCommandPart", "AddSuggestCommandPart", "AddShowAchievementPart",
	"ParseText", "UnderlineUrls", "SetMessageType", "ExtractText",
	"GetMessageType", "GetAdditionalMessageTypeData"
};

static const char * const kIniMethods[] = {
	"CaseSensitive", "CaseInsensitive", "Clear", "HasValue",
	"FindKey", "FindValue", "GetNumKeys", "AddKeyName", "GetKeyName",
	"GetNumValues", "GetValueName", "GetValue", "GetValueF", "GetValueI", "GetValueB",
	"GetValueSet", "GetValueSetF", "GetValueSetI", "GetValueSetB",
	"AddValue", "AddValueI", "AddValueB", "AddValueF",
	"SetValue", "SetValueI", "SetValueB", "SetValueF",
	"DeleteValueByID", "DeleteValue", "DeleteKey",
	"GetNumHeaderComments", "AddHeaderComment", "GetHeaderComment",
	"DeleteHeaderComment", "DeleteHeaderComments",
	"GetNumKeyComments", "AddKeyComment", "GetKeyComment",
	"DeleteKeyComment", "DeleteKeyComments"
};

static const char * const kBlockAreaMethods[] = {
	"IsValidDataTypeCombination", "Clear", "SetOrigin",
	"IsValidRelCoords", "IsValidCoords", "CopyTo", "CopyFrom",
	"Crop", "Expand", "Merge", "Fill",
	"RotateCCW", "RotateCW", "MirrorXY", "MirrorXZ", "MirrorYZ",
	"RotateCCWNoMeta", "RotateCWNoMeta", "MirrorXYNoMeta", "MirrorXZNoMeta", "MirrorYZNoMeta",
	"SetWEOffset", "GetWEOffset", "GetBounds",
	"GetSizeX", "GetSizeY", "GetSizeZ", "GetVolume",
	"GetOriginX", "GetOriginY", "GetOriginZ", "GetDataTypes",
	"HasBlockTypes", "HasBlockMetas", "HasBlockLights", "HasBlockSkyLights", "HasBlockEntities",
	"CountNonAirBlocks", "CountSpecificBlocks"
};

static const char * const kChunkDescMethods[] = {
	"GetChunkX", "GetChunkZ", "FillBlocks", "SetBlockTypeMeta",
	"SetBlockType", "GetBlockType", "SetBlockMeta", "GetBlockMeta",
	"SetBiome", "GetBiome", "SetHeight", "GetHeight",
	"SetUseDefaultBiomes", "IsUsingDefaultBiomes",
	"SetUseDefaultHeight", "IsUsingDefaultHeight",
	"SetUseDefaultComposition", "IsUsingDefaultComposition",
	"SetUseDefaultFinish", "IsUsingDefaultFinish",
	"WriteBlockArea", "ReadBlockArea", "GetMaxHeight", "GetMinHeight",
	"FillRelCuboid", "ReplaceRelCuboid", "FloorRelCuboid", "RandomFillRelCuboid",
	"GetBlockEntity", "UpdateHeightmap"
};

static const char * const kCraftGridMethods[] = {
	"GetWidth", "GetHeight", "GetItem", "SetItem", "Clear", "ConsumeGrid", "Dump"
};

static const char * const kCraftRecipeMethods[] = {
	"Clear", "GetIngredientsWidth", "GetIngredientsHeight", "GetIngredient",
	"GetResult", "SetResult", "SetIngredient", "ConsumeIngredients", "Dump"
};

static const char * const kBlockInfoMethods[] = {
	"GetLightValue", "GetSpreadLightFalloff", "CanBeTerraformed",
	"FullyOccupiesVoxel", "IsClickedThrough", "IsOneHitDig",
	"IsPistonBreakable", "IsRainBlocker", "IsSkylightDispersant",
	"IsSnowable", "IsSolid", "IsTransparent", "IsUseableBySpectator",
	"GetBlockHeight", "GetHardness"
};

#define CLASS_ENTRY(LuaName, CppTypeName, GlobalInst, HasCtor, Arr) \
	{ LuaName, CppTypeName, GlobalInst, HasCtor, Arr, sizeof(Arr) / sizeof(Arr[0]) }

static const ClassDesc kClasses[] = {
	CLASS_ENTRY("Vector3d",        "Vector3<double>", "g_V3d",         true,  kVecMethods),
	CLASS_ENTRY("Vector3f",        "Vector3<float>",  "g_V3f",         true,  kVecMethods),
	CLASS_ENTRY("Vector3i",        "Vector3<int>",    "g_V3i",         true,  kVecMethods),
	CLASS_ENTRY("cCuboid",         "cCuboid",         "g_Cuboid",      true,  kCuboidMethods),
	CLASS_ENTRY("cBoundingBox",    "cBoundingBox",    "g_BBox",        true,  kBBoxMethods),
	CLASS_ENTRY("cColor",          "cColor",          "g_Color",       true,  kColorMethods),
	CLASS_ENTRY("cUUID",           "cUUID",           "g_UUID",        true,  kUUIDMethods),
	CLASS_ENTRY("cEnchantments",   "cEnchantments",   "g_Ench",        true,  kEnchMethods),
	CLASS_ENTRY("cItem",           "cItem",           "g_Item",        true,  kItemMethods),
	CLASS_ENTRY("cItems",          "cItems",          "g_Items",       true,  kItemsMethods),
	CLASS_ENTRY("cItemGrid",       "cItemGrid",       "g_Grid",        false, kItemGridMethods),
	CLASS_ENTRY("cCompositeChat",  "cCompositeChat",  "g_Chat",        true,  kChatMethods),
	CLASS_ENTRY("cIniFile",        "cIniFile",        "g_Ini",         true,  kIniMethods),
	CLASS_ENTRY("cBlockArea",      "cBlockArea",      "g_BA",          true,  kBlockAreaMethods),
	CLASS_ENTRY("cChunkDesc",      "cChunkDesc",      "g_ChunkDesc",   false, kChunkDescMethods),
	CLASS_ENTRY("cCraftingGrid",   "cCraftingGrid",   "g_CraftGrid",   true,  kCraftGridMethods),
	CLASS_ENTRY("cCraftingRecipe", "cCraftingRecipe", "g_CraftRecipe", false, kCraftRecipeMethods),
	CLASS_ENTRY("cBlockInfo",      "cBlockInfo",      nullptr,         false, kBlockInfoMethods),
};

static const char * const kFreeFunctions[] = {
	// StringUtils.h
	"TrimString", "NoCaseCompare", "ReplaceString", "EscapeString", "StripColorCodes",
	// BiomeDef.h
	"StringToBiome", "BiomeToString", "IsBiomeNoDownfall", "IsBiomeVeryCold",
	"IsBiomeCold", "IsBiomeMountain", "IsBiomeOcean", "GetSnowStartHeight",
	// BlockType.h
	"ItemTypeToString", "StringToItem", "ItemToString", "ItemToFullString",
	"IsValidBlock", "IsValidItem",
	// Defines.h
	"AddFaceDirection", "MirrorBlockFaceY", "RotateBlockFaceCCW", "RotateBlockFaceCW",
	"ReverseBlockFace", "BlockFaceToString", "ClickActionToString",
	"DamageTypeToString", "DimensionToString", "StringToDimension",
	"StringToDamageType", "StringToGameMode", "Clamp", "FloorC", "CeilC"
};

static const char * const kGlobalInstances[] = {
	"g_V3d", "g_V3f", "g_V3i", "g_Cuboid", "g_BBox", "g_Color",
	"g_UUID", "g_Ench", "g_Item", "g_Items", "g_Chat", "g_Ini",
	"g_BA", "g_Grid", "g_ChunkDesc", "g_CraftGrid", "g_CraftRecipe"
};

// Push a table with adversarial Lua metamethods (__index, __tostring, __eq, __newindex):
void PushMetamethodTable(SandboxedToLuaEnv & a_Env, FuzzedDataProvider & a_FDP)
{
	lua_State * L = a_Env.L;
	lua_newtable(L);
	lua_newtable(L);  // metatable
	const uint8_t Variant = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
	if (Variant == 0)
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, a_Env.RefMmNum);
		lua_setfield(L, -2, "__index");
		lua_rawgeti(L, LUA_REGISTRYINDEX, a_Env.RefMmStr);
		lua_setfield(L, -2, "__tostring");
	}
	else if (Variant == 1)
	{
		lua_rawgeti(L, LUA_REGISTRYINDEX, a_Env.RefMmErr);
		lua_pushvalue(L, -1);
		lua_setfield(L, -3, "__tostring");
		lua_setfield(L, -2, "__index");
	}
	else if (Variant == 2)
	{
		lua_getglobal(L, "cItem");
		lua_setfield(L, -2, "__index");
	}
	else
	{
		lua_pushvalue(L, -2);
		lua_setfield(L, -2, "__index");
	}
	lua_setmetatable(L, -2);
}

// Push one adversarial Lua argument (NaN, +/-Inf, 1e20, INT_MIN/INT_MAX, negative indices,
// huge/NUL strings, empty/metamethod tables, live C++ usertypes, nil, bool):
void PushAdversarialArg(SandboxedToLuaEnv & a_Env, FuzzedDataProvider & a_FDP)
{
	lua_State * L = a_Env.L;
	if (!lua_checkstack(L, 8))
	{
		lua_pushnil(L);
		return;
	}

	const uint8_t Kind = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 23);
	switch (Kind)
	{
		case 0:  lua_pushnil(L); break;
		case 1:  lua_pushboolean(L, a_FDP.ConsumeBool() ? 1 : 0); break;
		case 2:  lua_pushnumber(L, std::numeric_limits<double>::quiet_NaN()); break;
		case 3:  lua_pushnumber(L, std::numeric_limits<double>::infinity()); break;
		case 4:  lua_pushnumber(L, -std::numeric_limits<double>::infinity()); break;
		case 5:  lua_pushnumber(L, 1e20); break;
		case 6:  lua_pushnumber(L, -1e20); break;
		case 7:  lua_pushnumber(L, static_cast<double>(std::numeric_limits<int32_t>::min())); break;
		case 8:  lua_pushnumber(L, static_cast<double>(std::numeric_limits<int32_t>::max())); break;
		case 9:  lua_pushnumber(L, static_cast<double>(std::numeric_limits<uint32_t>::max())); break;
		case 10: lua_pushnumber(L, -0.0); break;
		case 11: lua_pushnumber(L, a_FDP.ConsumeIntegralInRange<int>(-16, 16)); break;
		case 12: lua_pushnumber(L, a_FDP.ConsumeIntegralInRange<int>(-1000, 1000)); break;
		case 13: lua_pushnumber(L, a_FDP.ConsumeFloatingPoint<double>()); break;
		case 14: lua_pushliteral(L, ""); break;
		case 15:
		{
			static const char kNulStr[] = "foo\0bar\0baz=1;2=3";
			lua_pushlstring(L, kNulStr, sizeof(kNulStr) - 1);
			break;
		}
		case 16:
		{
			std::string S = a_FDP.ConsumeRandomLengthString(128);
			lua_pushlstring(L, S.data(), S.size());
			break;
		}
		case 17:
		{
			size_t Len = a_FDP.ConsumeIntegralInRange<size_t>(512, 4096);
			char Ch = a_FDP.ConsumeIntegral<char>();
			std::string Big(Len, Ch);
			lua_pushlstring(L, Big.data(), Big.size());
			break;
		}
		case 18: lua_newtable(L); break;
		case 19: PushMetamethodTable(a_Env, a_FDP); break;
		case 20:
		case 21:
		{
			size_t Idx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kGlobalInstances) / sizeof(kGlobalInstances[0])) - 1);
			lua_getglobal(L, kGlobalInstances[Idx]);
			break;
		}
		case 22:
		{
			size_t Idx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kClasses) / sizeof(kClasses[0])) - 1);
			lua_getglobal(L, kClasses[Idx].LuaName);
			break;
		}
		default:
		{
			static const double kExtremes[] = {
				1e308, -1e308, 1e-308, 9223372036854775808.0, -9223372036854775808.0,
				32767.0, -32768.0, 65536.0, 255.0, 256.0, -128.0, -129.0, 127.0, 128.0
			};
			size_t Idx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kExtremes) / sizeof(kExtremes[0])) - 1);
			lua_pushnumber(L, kExtremes[Idx]);
			break;
		}
	}
}

// Safely push an instance via real tolua++ constructor (new_local so Lua GC owns it),
// or fallback to the pre-created global instance if constructor throws a Lua error.
bool PushConstructedInstance(SandboxedToLuaEnv & a_Env, const ClassDesc & a_Cls, FuzzedDataProvider & a_FDP)
{
	lua_State * L = a_Env.L;
	if (!a_Cls.HasLuaCtor)
	{
		if (a_Cls.GlobalInst != nullptr)
		{
			lua_getglobal(L, a_Cls.GlobalInst);
			return true;
		}
		return false;
	}

	lua_getglobal(L, a_Cls.LuaName);
	if (!lua_istable(L, -1))
	{
		lua_pop(L, 1);
		return false;
	}

	bool UseNewLocal = a_FDP.ConsumeBool();
	int NArgs = a_FDP.ConsumeIntegralInRange<int>(0, 4);
	bool IsCraftGrid = (std::strcmp(a_Cls.LuaName, "cCraftingGrid") == 0);

	if (UseNewLocal)
	{
		lua_getfield(L, -1, "new_local");
		if (!lua_isfunction(L, -1))
		{
			lua_pop(L, 2);
			return false;
		}
		lua_pushvalue(L, -2);
		for (int i = 0; i < NArgs; ++i)
		{
			if (IsCraftGrid)
			{
				lua_pushinteger(L, a_FDP.ConsumeIntegralInRange<int>(-4, 8));
			}
			else
			{
				PushAdversarialArg(a_Env, a_FDP);
			}
		}
		int rc = lua_pcall(L, 1 + NArgs, 1, 0);
		lua_remove(L, -2);
		if (rc == 0)
		{
			return true;
		}
		lua_pop(L, 1);
		return false;
	}
	else
	{
		for (int i = 0; i < NArgs; ++i)
		{
			if (IsCraftGrid)
			{
				lua_pushinteger(L, a_FDP.ConsumeIntegralInRange<int>(-4, 8));
			}
			else
			{
				PushAdversarialArg(a_Env, a_FDP);
			}
		}
		int rc = lua_pcall(L, NArgs, 1, 0);
		if (rc == 0)
		{
			return true;
		}
		lua_pop(L, 1);
		return false;
	}
}

bool RunMode0_RawLuaScript(lua_State * L, FuzzedDataProvider & a_FDP)
{
	std::string Script = a_FDP.ConsumeRemainingBytesAsString();
	// Reject binary Lua 5.1 bytecode (0x1b header):
	if (Script.empty() || (static_cast<unsigned char>(Script[0]) == 0x1b))
	{
		return false;
	}
	if (luaL_loadbuffer(L, Script.data(), Script.size(), "fuzz") == 0)
	{
		// Run in a per-call sandboxed environment table backed by _G:
		lua_newtable(L);
		lua_newtable(L);
		lua_pushvalue(L, LUA_GLOBALSINDEX);
		lua_setfield(L, -2, "__index");
		lua_setmetatable(L, -2);
		lua_setfenv(L, -2);

		(void)lua_pcall(L, 0, 0, 0);
		lua_settop(L, 0);
		lua_gc(L, LUA_GCCOLLECT, 0);
		return true;
	}
	lua_settop(L, 0);
	return false;
}

void RunMode1_StructuredDispatch(SandboxedToLuaEnv & a_Env, FuzzedDataProvider & a_FDP)
{
	lua_State * L = a_Env.L;
	const int Steps = a_FDP.ConsumeIntegralInRange<int>(1, 8);
	for (int Step = 0; (Step < Steps) && (a_FDP.remaining_bytes() > 0); ++Step)
	{
		lua_settop(L, 0);
		const uint8_t Action = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

		if (Action == 0)
		{
			size_t FnIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kFreeFunctions) / sizeof(kFreeFunctions[0])) - 1);
			lua_getglobal(L, kFreeFunctions[FnIdx]);
			if (lua_isfunction(L, -1))
			{
				int NArgs = a_FDP.ConsumeIntegralInRange<int>(0, 5);
				for (int i = 0; i < NArgs; ++i)
				{
					PushAdversarialArg(a_Env, a_FDP);
				}
				(void)lua_pcall(L, NArgs, 0, 0);
			}
		}
		else if (Action == 1)
		{
			size_t ClsIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kClasses) / sizeof(kClasses[0])) - 1);
			const ClassDesc & Cls = kClasses[ClsIdx];
			if (PushConstructedInstance(a_Env, Cls, a_FDP))
			{
				size_t MIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, Cls.NumMethods - 1);
				lua_getglobal(L, Cls.LuaName);
				lua_getfield(L, -1, Cls.Methods[MIdx]);
				if (lua_isfunction(L, -1))
				{
					lua_pushvalue(L, -3);
					int NArgs = a_FDP.ConsumeIntegralInRange<int>(0, 6);
					bool IsBAExpand = (std::strcmp(Cls.LuaName, "cBlockArea") == 0) &&
						(std::strcmp(Cls.Methods[MIdx], "Expand") == 0);
					for (int i = 0; i < NArgs; ++i)
					{
						if (IsBAExpand)
						{
							lua_pushinteger(L, a_FDP.ConsumeIntegralInRange<int>(-4, 8));
						}
						else
						{
							PushAdversarialArg(a_Env, a_FDP);
						}
					}
					(void)lua_pcall(L, 1 + NArgs, 0, 0);
				}
			}
		}
		else
		{
			size_t ClsIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kClasses) / sizeof(kClasses[0])) - 1);
			const ClassDesc & Cls = kClasses[ClsIdx];
			size_t MIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, Cls.NumMethods - 1);

			lua_getglobal(L, Cls.LuaName);
			if (!lua_istable(L, -1))
			{
				continue;
			}
			lua_getfield(L, -1, Cls.Methods[MIdx]);
			if (!lua_isfunction(L, -1))
			{
				continue;
			}

			int TotalArgs = 0;
			const uint8_t SelfKind = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 6);
			if (SelfKind <= 2)
			{
				if (Cls.GlobalInst != nullptr)
				{
					lua_getglobal(L, Cls.GlobalInst);
					TotalArgs = 1;
				}
				else if (a_FDP.ConsumeBool())
				{
					lua_getglobal(L, Cls.LuaName);
					TotalArgs = 1;
				}
			}
			else if (SelfKind == 3)
			{
				lua_pushnil(L);
				TotalArgs = 1;
			}
			else if (SelfKind == 4)
			{
				size_t OtherIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kGlobalInstances) / sizeof(kGlobalInstances[0])) - 1);
				lua_getglobal(L, kGlobalInstances[OtherIdx]);
				TotalArgs = 1;
			}
			else if (SelfKind == 5)
			{
				PushMetamethodTable(a_Env, a_FDP);
				TotalArgs = 1;
			}
			else
			{
				TotalArgs = 0;
			}

			int ExtraArgs = a_FDP.ConsumeIntegralInRange<int>(0, 6);
			bool IsBAExpand = (std::strcmp(Cls.LuaName, "cBlockArea") == 0) &&
				(std::strcmp(Cls.Methods[MIdx], "Expand") == 0);
			for (int i = 0; i < ExtraArgs; ++i)
			{
				if (IsBAExpand)
				{
					lua_pushinteger(L, a_FDP.ConsumeIntegralInRange<int>(-4, 8));
				}
				else
				{
					PushAdversarialArg(a_Env, a_FDP);
				}
				++TotalArgs;
			}
			(void)lua_pcall(L, TotalArgs, 0, 0);
		}

		lua_settop(L, 0);
		if (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 15) == 0)
		{
			lua_gc(L, LUA_GCCOLLECT, 0);
		}
		else
		{
			lua_gc(L, LUA_GCSTEP, 2);
		}
	}
}

void RunMode2_CrossTypeOwnershipAndProps(SandboxedToLuaEnv & a_Env, FuzzedDataProvider & a_FDP)
{
	lua_State * L = a_Env.L;
	const int Steps = a_FDP.ConsumeIntegralInRange<int>(1, 8);
	for (int Step = 0; (Step < Steps) && (a_FDP.remaining_bytes() > 0); ++Step)
	{
		lua_settop(L, 0);
		const uint8_t Sub = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 4);

		switch (Sub)
		{
			case 0:
			{
				static const char * const kToLuaFuncs[] = {
					"type", "isnull", "getpeer", "setpeer"
				};
				size_t FIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, 3);
				lua_getglobal(L, "tolua");
				if (lua_istable(L, -1))
				{
					lua_getfield(L, -1, kToLuaFuncs[FIdx]);
					if (lua_isfunction(L, -1))
					{
						int NArgs = (FIdx == 3) ? 2 : 1;
						for (int i = 0; i < NArgs; ++i)
						{
							PushAdversarialArg(a_Env, a_FDP);
						}
						(void)lua_pcall(L, NArgs, 1, 0);
					}
				}
				break;
			}

			case 1:
			{
				struct PropTarget
				{
					const char * GlobalName;
					const char * PropName;
				};
				static const PropTarget kProps[] = {
					{ "g_V3d",    "x" },
					{ "g_V3d",    "y" },
					{ "g_V3d",    "z" },
					{ "g_V3f",    "x" },
					{ "g_V3f",    "y" },
					{ "g_V3f",    "z" },
					{ "g_V3i",    "x" },
					{ "g_V3i",    "y" },
					{ "g_V3i",    "z" },
					{ "g_Cuboid", "p1" },
					{ "g_Cuboid", "p2" },
					{ "g_Item",   "m_ItemType" },
					{ "g_Item",   "m_ItemCount" },
					{ "g_Item",   "m_ItemDamage" },
					{ "g_Item",   "m_Enchantments" },
					{ "g_Item",   "m_CustomName" },
					{ "g_Item",   "m_RepairCost" },
					{ "g_Item",   "m_ItemColor" },
					{ "g_Item",   "m_FireworkItem" },
					{ "cChatColor", "Red" },
					{ "cChatColor", "Delimiter" },
					{ "cChatColor", "Plain" },
				};
				size_t PIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kProps) / sizeof(kProps[0])) - 1);
				bool DoSet = a_FDP.ConsumeBool();
				int Ref = DoSet ? a_Env.RefSetProp : a_Env.RefGetProp;
				if (Ref != LUA_NOREF)
				{
					lua_rawgeti(L, LUA_REGISTRYINDEX, Ref);
					if (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 4) == 0)
					{
						PushAdversarialArg(a_Env, a_FDP);
					}
					else
					{
						lua_getglobal(L, kProps[PIdx].GlobalName);
					}
					if (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 5) == 0)
					{
						auto K = a_FDP.ConsumeRandomLengthString(24);
						lua_pushlstring(L, K.data(), K.size());
					}
					else
					{
						lua_pushstring(L, kProps[PIdx].PropName);
					}
					if (DoSet)
					{
						PushAdversarialArg(a_Env, a_FDP);
						(void)lua_pcall(L, 3, 0, 0);
					}
					else
					{
						(void)lua_pcall(L, 2, 1, 0);
					}
				}
				break;
			}

			case 2:
			{
				size_t SIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, 17);
				if (a_Env.RefLifecycle[SIdx] != LUA_NOREF)
				{
					lua_rawgeti(L, LUA_REGISTRYINDEX, a_Env.RefLifecycle[SIdx]);
					(void)lua_pcall(L, 0, 0, 0);
				}
				lua_settop(L, 0);
				lua_gc(L, LUA_GCSTEP, 8);
				break;
			}

			case 3:
			{
				size_t OIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, 6);
				if (a_Env.RefOps[OIdx] != LUA_NOREF)
				{
					lua_rawgeti(L, LUA_REGISTRYINDEX, a_Env.RefOps[OIdx]);
					static const char * const kOpTargets[] = { "g_V3d", "g_V3f", "g_V3i", "g_Ench", "g_UUID" };
					if (a_FDP.ConsumeBool())
					{
						size_t TIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, 4);
						lua_getglobal(L, kOpTargets[TIdx]);
					}
					else
					{
						PushAdversarialArg(a_Env, a_FDP);
					}
					if (a_FDP.ConsumeBool())
					{
						size_t TIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, 4);
						lua_getglobal(L, kOpTargets[TIdx]);
					}
					else
					{
						PushAdversarialArg(a_Env, a_FDP);
					}
					(void)lua_pcall(L, 2, 1, 0);
				}
				break;
			}

			default:
			{
				size_t ClsA = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kClasses) / sizeof(kClasses[0])) - 1);
				size_t ClsB = a_FDP.ConsumeIntegralInRange<size_t>(0, (sizeof(kClasses) / sizeof(kClasses[0])) - 1);
				const ClassDesc & A = kClasses[ClsA];
				const ClassDesc & B = kClasses[ClsB];
				size_t MIdx = a_FDP.ConsumeIntegralInRange<size_t>(0, A.NumMethods - 1);

				lua_getglobal(L, A.LuaName);
				if (lua_istable(L, -1))
				{
					lua_getfield(L, -1, A.Methods[MIdx]);
					if (lua_isfunction(L, -1))
					{
						if (B.GlobalInst != nullptr)
						{
							lua_getglobal(L, B.GlobalInst);
						}
						else
						{
							lua_pushnil(L);
						}
						int Extra = a_FDP.ConsumeIntegralInRange<int>(0, 3);
						for (int i = 0; i < Extra; ++i)
						{
							PushAdversarialArg(a_Env, a_FDP);
						}
						(void)lua_pcall(L, 1 + Extra, 0, 0);
					}
				}
				break;
			}
		}

		lua_settop(L, 0);
	}
	if (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 15) == 0)
	{
		lua_gc(L, LUA_GCCOLLECT, 0);
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 2)
	{
		return 0;
	}

	static SandboxedToLuaEnv Env;
	if ((Env.L == nullptr) || (Env.RunsSinceRebuild >= 1024) || (Env.Lim.Used > (4 * 1024 * 1024)))
	{
		Env.RebuildLuaState();
		if (Env.L == nullptr)
		{
			return 0;
		}
	}

	Env.ResetInstances();
	++Env.RunsSinceRebuild;

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);

	lua_sethook(Env.L, InstructionLimitHook, LUA_MASKCOUNT, 5000);

	switch (Mode)
	{
		case 0:
		{
			if (RunMode0_RawLuaScript(Env.L, FDP))
			{
				// A raw script compiled and executed: rebuild Lua state to prevent
				// any metatable/class-table mutations from persisting across inputs.
				Env.RebuildLuaState();
			}
			break;
		}
		case 1:
		{
			RunMode1_StructuredDispatch(Env, FDP);
			break;
		}
		default:
		{
			RunMode2_CrossTypeOwnershipAndProps(Env, FDP);
			break;
		}
	}

	if (Env.L != nullptr)
	{
		lua_sethook(Env.L, nullptr, 0, 0);
		lua_settop(Env.L, 0);
	}
	return 0;
}
