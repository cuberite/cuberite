
// LuaJson.cpp

// Implements the Json exposure bindings to Lua

#include "Globals.h"
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include "LuaJson.h"
#include "LuaState.h"
#include "tolua++/include/tolua++.h"
#include "json/json.h"
#include "../JsonUtils.h"





static constexpr int MAX_JSON_DEPTH = 128;
static constexpr int MAX_JSON_ARRAY_INDEX = 65536;
static constexpr size_t MAX_JSON_NODES = 65536;
static constexpr size_t MAX_JSON_OUTPUT_SIZE = 8 * 1024 * 1024;
static constexpr size_t MAX_JSON_INDENTATION_LEN = 32;
static constexpr unsigned int MAX_JSON_PRECISION = 32;

// fwd:

static bool PushJsonValue(const Json::Value & a_Value, cLuaState & a_LuaState, int a_Depth, size_t & a_TotalNodes, AString & a_ErrorMsg);
static Json::Value JsonSerializeValue(cLuaState & a_LuaState, int a_Depth, std::unordered_set<const void *> & a_ActiveTables, size_t & a_TotalNodes);





/** Streambuf that appends into an AString up to a hard byte limit, throwing std::length_error if exceeded. */
class BoundedStringBuf:
	public std::streambuf
{
public:
	explicit BoundedStringBuf(size_t a_MaxSize):
		m_MaxSize(a_MaxSize)
	{
	}

	AString TakeBuffer()
	{
		return std::move(m_Buffer);
	}

protected:
	virtual int_type overflow(int_type a_Ch) override
	{
		if (traits_type::eq_int_type(a_Ch, traits_type::eof()))
		{
			return traits_type::not_eof(a_Ch);
		}
		if (m_Buffer.size() >= m_MaxSize)
		{
			throw std::length_error("Serialized Json output exceeds size limit");
		}
		m_Buffer.push_back(traits_type::to_char_type(a_Ch));
		return a_Ch;
	}

	virtual std::streamsize xsputn(const char * a_Src, std::streamsize a_Count) override
	{
		if (a_Count <= 0)
		{
			return 0;
		}
		const auto Count = static_cast<size_t>(a_Count);
		if ((Count > m_MaxSize) || (m_Buffer.size() > (m_MaxSize - Count)))
		{
			throw std::length_error("Serialized Json output exceeds size limit");
		}
		m_Buffer.append(a_Src, Count);
		return a_Count;
	}

private:
	size_t m_MaxSize;
	AString m_Buffer;
};




/** Exception thrown when the input cannot be serialized.
Keeps track of the error message and the problematic value's path in the table.
*/
class CannotSerializeException:
	public std::runtime_error
{
	using Super = std::runtime_error;

public:
	/** Constructs a new instance of the exception based on the provided values directly. */
	explicit CannotSerializeException(const AString & a_ValueName, const char * a_ErrorMsg):
		Super(a_ErrorMsg),
		m_ValueName(a_ValueName)
	{
	}

	/** Constructs a new instance of the exception based on the provided values directly. */
	explicit CannotSerializeException(int a_ValueIndex, const char * a_ErrorMsg):
		Super(a_ErrorMsg),
		m_ValueName(fmt::format(FMT_STRING("{}"), a_ValueIndex))
	{
	}

	/** Constructs a new instance of the exception that takes the error message and value name from the parent, and prefix the value name with the specified prefix.
	Used for prefixing the value name's path along the call stack that lead to the main exception. */
	explicit CannotSerializeException(const CannotSerializeException & a_Parent, const AString & a_ValueNamePrefix):
		Super(a_Parent.what()),
		m_ValueName(a_ValueNamePrefix + "." + a_Parent.m_ValueName)
	{
	}

	/** Constructs a new instance of the exception that takes the error message and value name from the parent, and prefix the value name with the specified prefix.
	Used for prefixing the value name's path along the call stack that lead to the main exception. */
	explicit CannotSerializeException(const CannotSerializeException & a_Parent, int a_ValueNamePrefixIndex):
		Super(a_Parent.what()),
		m_ValueName(fmt::format(FMT_STRING("{}"), a_ValueNamePrefixIndex) + "." + a_Parent.m_ValueName)
	{
	}

	const AString & GetValueName() const { return m_ValueName; }

protected:
	AString m_ValueName;
};





/** Pushes the specified Json array as a table on top of the specified Lua state.
Assumes that a_Value is an array. Returns false on nesting, node count, or stack limit failure. */
static bool PushJsonArray(const Json::Value & a_Value, cLuaState & a_LuaState, int a_Depth, size_t & a_TotalNodes, AString & a_ErrorMsg)
{
	if (!lua_checkstack(a_LuaState, 4))
	{
		a_ErrorMsg = "Lua stack overflow while parsing Json array";
		return false;
	}

	// Create the appropriately-sized Lua table:
	lua_createtable(a_LuaState, static_cast<int>(std::min<size_t>(a_Value.size(), MAX_JSON_NODES)), 0);

	// Insert each value to the appropriate index (1-based):
	int idx = 1;
	for (const auto & v: a_Value)
	{
		// Include Json null values in the array - it will have holes, but indices will stay the same
		if (!PushJsonValue(v, a_LuaState, a_Depth + 1, a_TotalNodes, a_ErrorMsg))
		{
			return false;
		}
		lua_rawseti(a_LuaState, -2, idx);
		idx += 1;
	}  // for v: a_Value[]
	return true;
}





/** Pushes the specified Json object as a table on top of the specified Lua state.
Assumes that a_Value is an object. Returns false on nesting, node count, or stack limit failure. */
static bool PushJsonObject(const Json::Value & a_Value, cLuaState & a_LuaState, int a_Depth, size_t & a_TotalNodes, AString & a_ErrorMsg)
{
	if (!lua_checkstack(a_LuaState, 4))
	{
		a_ErrorMsg = "Lua stack overflow while parsing Json object";
		return false;
	}

	// Create the appropriately-sized Lua table:
	lua_createtable(a_LuaState, 0, static_cast<int>(std::min<size_t>(a_Value.size(), MAX_JSON_NODES)));

	// Json::Value has no means of iterating over children with their names included.
	// We need to iterate over names and "find" them in the object again:
	auto names = a_Value.getMemberNames();
	for (const auto & n: names)
	{
		auto v = a_Value[n];
		if (v.isNull())
		{
			// Skip null values
			continue;
		}

		// Set the value in Lua's table:
		a_LuaState.Push(n);
		if (!PushJsonValue(v, a_LuaState, a_Depth + 1, a_TotalNodes, a_ErrorMsg))
		{
			return false;
		}
		lua_rawset(a_LuaState, -3);
	}  // for itr - a_Value[]
	return true;
}





/** Pushes the specified Json value as an appropriate type on top of the specified Lua state.
Returns false if the nesting depth, node count, or Lua stack limit is exceeded. */
static bool PushJsonValue(const Json::Value & a_Value, cLuaState & a_LuaState, int a_Depth, size_t & a_TotalNodes, AString & a_ErrorMsg)
{
	if (a_Depth > MAX_JSON_DEPTH)
	{
		a_ErrorMsg = "Json nesting depth limit exceeded";
		return false;
	}
	if (++a_TotalNodes > MAX_JSON_NODES)
	{
		a_ErrorMsg = "Json node count limit exceeded";
		return false;
	}
	if (!lua_checkstack(a_LuaState, 4))
	{
		a_ErrorMsg = "Lua stack overflow while parsing Json";
		return false;
	}

	switch (a_Value.type())
	{
		case Json::nullValue:
		{
			a_LuaState.Push(cLuaState::Nil);
			return true;
		}

		case Json::intValue:
		case Json::uintValue:
		case Json::realValue:
		{
			a_LuaState.Push(static_cast<lua_Number>(a_Value.asDouble()));
			return true;
		}

		case Json::booleanValue:
		{
			a_LuaState.Push(a_Value.asBool());
			return true;
		}

		case Json::stringValue:
		{
			a_LuaState.Push(a_Value.asString());
			return true;
		}

		case Json::arrayValue:
		{
			return PushJsonArray(a_Value, a_LuaState, a_Depth, a_TotalNodes, a_ErrorMsg);
		}

		case Json::objectValue:
		{
			return PushJsonObject(a_Value, a_LuaState, a_Depth, a_TotalNodes, a_ErrorMsg);
		}
	}  // switch (v.type())
	return false;
}





/** Serializes the Lua table at the top of the specified Lua state's stack into a Json value.
Lets jsoncpp decides whether to serialize into an object or an array. */
static Json::Value JsonSerializeTable(cLuaState & a_LuaState, int a_Depth, std::unordered_set<const void *> & a_ActiveTables, size_t & a_TotalNodes)
{
	if (a_Depth > MAX_JSON_DEPTH)
	{
		throw CannotSerializeException("", "Table nesting depth limit exceeded");
	}
	if (!lua_checkstack(a_LuaState, 4))
	{
		throw CannotSerializeException("", "Lua stack overflow");
	}

	const void * TablePtr = lua_topointer(a_LuaState, -1);
	if ((TablePtr != nullptr) && !a_ActiveTables.insert(TablePtr).second)
	{
		throw CannotSerializeException("", "Circular table reference");
	}
	struct TableGuard
	{
		std::unordered_set<const void *> & Active;
		const void * Ptr;
		~TableGuard()
		{
			if (Ptr != nullptr)
			{
				Active.erase(Ptr);
			}
		}
	} Guard{ a_ActiveTables, TablePtr };

	Json::Value res;
	lua_pushnil(a_LuaState);
	while (lua_next(a_LuaState, -2) != 0)
	{
		if (lua_type(a_LuaState, -2) == LUA_TNUMBER)
		{
			const double RawIdx = lua_tonumber(a_LuaState, -2);
			if (
				!std::isfinite(RawIdx) ||
				(std::floor(RawIdx) != RawIdx) ||
				(RawIdx < 1.0) ||
				(RawIdx > static_cast<double>(MAX_JSON_ARRAY_INDEX))
			)
			{
				throw CannotSerializeException(0, "Array index must be a positive integer within range");
			}
			const int idx = static_cast<int>(RawIdx);
			const size_t CurrentSize = res.isArray() ? res.size() : 0;
			if (static_cast<size_t>(idx) > CurrentSize)
			{
				const size_t AddedSlots = static_cast<size_t>(idx) - CurrentSize;
				if (AddedSlots > (MAX_JSON_NODES - a_TotalNodes))
				{
					throw CannotSerializeException(idx, "Table node count limit exceeded");
				}
				a_TotalNodes += AddedSlots - 1;
			}
			try
			{
				res[idx - 1] = JsonSerializeValue(a_LuaState, a_Depth + 1, a_ActiveTables, a_TotalNodes);
			}
			catch (const CannotSerializeException & exc)
			{
				throw CannotSerializeException(exc, idx);
			}
			catch (const std::exception & exc)  // Cannot catch Json::Exception, because it's not properly defined
			{
				throw CannotSerializeException(idx, exc.what());
			}
		}
		else
		{
			AString name;
			if (a_LuaState.GetStackValue(-2, name))
			{
				try
				{
					res[name] = JsonSerializeValue(a_LuaState, a_Depth + 1, a_ActiveTables, a_TotalNodes);
				}
				catch (const CannotSerializeException & exc)
				{
					throw CannotSerializeException(exc, name);
				}
				catch (const std::exception & exc)  // Cannot catch Json::Exception, because it's not properly defined
				{
					throw CannotSerializeException(name, exc.what());
				}
			}
		}
		lua_pop(a_LuaState, 1);
	}
	return res;
}





/** Serializes the Lua value at the top of the specified Lua state into a Json value. */
static Json::Value JsonSerializeValue(cLuaState & a_LuaState, int a_Depth, std::unordered_set<const void *> & a_ActiveTables, size_t & a_TotalNodes)
{
	if (++a_TotalNodes > MAX_JSON_NODES)
	{
		throw CannotSerializeException("", "Table node count limit exceeded");
	}

	switch (lua_type(a_LuaState, -1))
	{
		case LUA_TBOOLEAN:
		{
			bool v = false;
			a_LuaState.GetStackValue(-1, v);
			return Json::Value(v);
		}
		case LUA_TNIL:
		{
			return Json::Value(Json::nullValue);
		}
		case LUA_TNUMBER:
		{
			lua_Number v = 0;
			a_LuaState.GetStackValue(-1, v);
			return Json::Value(v);
		}
		case LUA_TSTRING:
		{
			AString v;
			a_LuaState.GetStackValue(-1, v);
			return Json::Value(v);
		}
		case LUA_TTABLE:
		{
			return JsonSerializeTable(a_LuaState, a_Depth, a_ActiveTables, a_TotalNodes);
		}
		default:
		{
			LOGD("Attempting to serialize an unhandled Lua value type: %d", lua_type(a_LuaState, -1));
			return Json::Value(Json::nullValue);
		}
	}
}





static int tolua_cJson_Parse(lua_State * a_LuaState)
{
	// Function signature:
	// cJson:Parse("string") -> table

	// Check the param types:
	cLuaState L(a_LuaState);
	if (
		!L.CheckParamUserTable(1, "cJson") ||
		!L.CheckParamString(2) ||
		!L.CheckParamEnd(3)
	)
	{
		return 0;
	}

	// Get the input string:
	AString input;
	if (!L.GetStackValue(2, input))
	{
		LOGWARNING("cJson:Parse(): Cannot read input string");
		L.LogStackTrace();
		return 0;
	}

	// Parse the string:
	Json::Value root;
	AString ParseError;
	if (!JsonUtils::ParseString(input, root, &ParseError))
	{
		L.Push(cLuaState::Nil, fmt::format(FMT_STRING("Parsing Json failed: {}"), ParseError));
		return 2;
	}

	// Push the Json value onto Lua stack:
	const int SavedTop = lua_gettop(L);
	AString PushError;
	size_t TotalNodes = 0;
	if (!PushJsonValue(root, L, 0, TotalNodes, PushError))
	{
		lua_settop(L, SavedTop);
		L.Push(cLuaState::Nil, fmt::format(FMT_STRING("Parsing Json failed: {}"), PushError));
		return 2;
	}
	return 1;
}





static int tolua_cJson_Serialize(lua_State * a_LuaState)
{
	// Function signature:
	// cJson:Serialize({table}, [{option1 = value1, option2 = value2}]) -> string

	// Check the param types:
	cLuaState L(a_LuaState);
	if (
		!L.CheckParamUserTable(1, "cJson") ||
		!L.CheckParamTable(2) ||
		!L.CheckParamEnd(4)
	)
	{
		return 0;
	}

	// Push the table to the top of the Lua stack, and call the serializing function:
	const int SavedTop = lua_gettop(L);
	lua_pushvalue(L, 2);
	Json::Value root;
	std::unordered_set<const void *> ActiveTables;
	size_t TotalNodes = 0;
	try
	{
		root = JsonSerializeValue(L, 0, ActiveTables, TotalNodes);
	}
	catch (const CannotSerializeException & exc)
	{
		lua_settop(L, SavedTop);
		lua_pushnil(L);
		L.Push(fmt::format(
			FMT_STRING("Cannot serialize into Json, value \"{}\" caused an error \"{}\""),
			exc.GetValueName(), exc.what()
		));
		return 2;
	}
	lua_settop(L, SavedTop);

	// Create the writer, with all properties (optional param 3) applied to it:
	Json::StreamWriterBuilder builder;
	if (lua_istable(L, 3))
	{
		lua_pushnil(L);
		while (lua_next(L, 3) != 0)
		{
			if (lua_type(L, -2) == LUA_TSTRING)
			{
				AString propName;
				if (L.GetStackValue(-2, propName))
				{
					switch (lua_type(L, -1))
					{
						case LUA_TBOOLEAN:
						{
							builder[propName] = (lua_toboolean(L, -1) != 0);
							break;
						}
						case LUA_TNUMBER:
						{
							const double Num = lua_tonumber(L, -1);
							if (std::isfinite(Num) && (Num >= 0.0) && (Num <= static_cast<double>(std::numeric_limits<Json::UInt>::max())) && (std::floor(Num) == Num))
							{
								auto IntVal = static_cast<Json::UInt>(Num);
								if ((propName == "precision") && (IntVal > MAX_JSON_PRECISION))
								{
									IntVal = MAX_JSON_PRECISION;
								}
								builder[propName] = IntVal;
							}
							else
							{
								builder[propName] = Num;
							}
							break;
						}
						case LUA_TSTRING:
						{
							AString propValue;
							if (L.GetStackValue(-1, propValue))
							{
								if ((propName == "indentation") && (propValue.size() > MAX_JSON_INDENTATION_LEN))
								{
									propValue.resize(MAX_JSON_INDENTATION_LEN);
								}
								builder[propName] = propValue;
							}
							break;
						}
						default:
						{
							break;
						}
					}
				}
			}
			lua_pop(L, 1);
		}
		// Check for invalid settings:
		Json::Value invalid;
		if (!builder.validate(&invalid))
		{
			LOGINFO("cJson:Serialize(): detected invalid settings:");
			for (const auto & n: invalid.getMemberNames())
			{
				LOGINFO("  \"%s\" (\"%s\")", n.c_str(), invalid[n].asString().c_str());
			}
		}
	}

	// Serialize the string into a bounded buffer and release C++ temporaries before pushing to Lua:
	AString Result;
	try
	{
		std::unique_ptr<Json::StreamWriter> writer(builder.newStreamWriter());
		BoundedStringBuf buf(MAX_JSON_OUTPUT_SIZE);
		std::ostream os(&buf);
		// Propagate BoundedStringBuf exceptions (std::length_error) instead of letting std::ostream
		// silently swallow them and return truncated invalid JSON:
		os.exceptions(std::ios_base::badbit);
		writer->write(root, &os);
		if (os.bad())
		{
			throw std::length_error("cJson:Serialize() output exceeded maximum size");
		}
		Result = buf.TakeBuffer();
	}
	catch (const std::exception & exc)
	{
		lua_pushnil(L);
		L.Push(fmt::format(FMT_STRING("Cannot serialize into Json: {}"), exc.what()));
		return 2;
	}

	root = Json::Value();
	builder.settings_ = Json::Value();
	L.Push(Result);
	return 1;
}





void cLuaJson::Bind(cLuaState & a_LuaState)
{
	tolua_beginmodule(a_LuaState, nullptr);

		// Create the cJson API class:
		tolua_usertype(a_LuaState, "cJson");
		tolua_cclass(a_LuaState, "cJson", "cJson", "", nullptr);

		// Fill in the functions (alpha-sorted):
		tolua_beginmodule(a_LuaState, "cJson");
			tolua_function(a_LuaState, "Parse",     tolua_cJson_Parse);
			tolua_function(a_LuaState, "Serialize", tolua_cJson_Serialize);
		tolua_endmodule(a_LuaState);
	tolua_endmodule(a_LuaState);
}




