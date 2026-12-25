
// FastNBT.cpp

// Implements the fast NBT parser and writer

#include "Globals.h"
#include "FastNBT.h"
#include "../FormalKernels.h"





// The number of NBT tags that are reserved when an NBT parsing is started.
// You can override this by using a cmdline define
#ifndef NBT_RESERVE_SIZE
	#define NBT_RESERVE_SIZE 200
#endif  // NBT_RESERVE_SIZE

#ifdef _MSC_VER
	// Dodge a C4127 (conditional expression is constant) for this specific macro usage
	#define PROPAGATE_ERROR(X) do { auto Err = (X); if (Err != eNBTParseError::npSuccess) return Err; } while ((false, false))
#else
	#define PROPAGATE_ERROR(X) do { auto Err = (X); if (Err != eNBTParseError::npSuccess) return Err; } while (false)
#endif



////////////////////////////////////////////////////////////////////////////////
// cNBTParseErrorCategory:

namespace
{

class cNBTParseErrorCategory final :
	public std::error_category
{
	cNBTParseErrorCategory() = default;
public:
	/** Category name */
	virtual const char * name() const noexcept override
	{
		return "NBT parse error";
	}

	/** Maps a parse error code to an error message */
	virtual AString message(int a_Condition) const override;

	/** Returns the canonical error category instance. */
	static const cNBTParseErrorCategory & Get() noexcept
	{
		static cNBTParseErrorCategory Category;
		return Category;
	}
};





AString cNBTParseErrorCategory::message(int a_Condition) const
{
	switch (static_cast<eNBTParseError>(a_Condition))
	{
		case eNBTParseError::npSuccess:
		{
			return "Parsing succeded";
		}
		case eNBTParseError::npNeedBytes:
		{
			return "Expected more data";
		}
		case eNBTParseError::npNoTopLevelCompound:
		{
			return "No top level compound tag";
		}
		case eNBTParseError::npStringMissingLength:
		{
			return "Expected a string length but had insufficient data";
		}
		case eNBTParseError::npStringInvalidLength:
		{
			return "String length invalid";
		}
		case eNBTParseError::npCompoundImbalancedTag:
		{
			return "Compound tag was unmatched at end of file";
		}
		case eNBTParseError::npListMissingType:
		{
			return "Expected a list type but had insuffiecient data";
		}
		case eNBTParseError::npListMissingLength:
		{
			return "Expected a list length but had insufficient data";
		}
		case eNBTParseError::npListInvalidLength:
		{
			return "List length invalid";
		}
		case eNBTParseError::npSimpleMissing:
		{
			return "Expected a numeric type but had insufficient data";
		}
		case eNBTParseError::npArrayMissingLength:
		{
			return "Expected an array length but had insufficient data";
		}
		case eNBTParseError::npArrayInvalidLength:
		{
			return "Array length invalid";
		}
		case eNBTParseError::npUnknownTag:
		{
			return "Unknown tag";
		}
		case eNBTParseError::npMaxDepthExceeded:
		{
			return "Maximum NBT nesting depth exceeded";
		}
		case eNBTParseError::npMaxTagsExceeded:
		{
			return "Maximum NBT tag count exceeded";
		}
	}
	UNREACHABLE("Unsupported nbt parse error");
}

}  // namespace (anonymous)





std::error_code make_error_code(eNBTParseError a_Err) noexcept
{
	return { static_cast<int>(a_Err), cNBTParseErrorCategory::Get() };
}





////////////////////////////////////////////////////////////////////////////////
// cParsedNBT:

#define NEEDBYTES(N, ERR) \
	do { \
		if (m_Data.size() - m_Pos < static_cast<size_t>(N)) \
		{ \
			return ERR; \
		} \
	} while (false)





cParsedNBT::cParsedNBT(const ContiguousByteBufferView a_Data) :
	m_Data(a_Data),
	m_Pos(0)
{
	m_Error = Parse();
}





eNBTParseError cParsedNBT::Parse(void)
{
	if (m_Data.size() < 3)
	{
		// Data too short
		return eNBTParseError::npNeedBytes;
	}
	if (m_Data[0] != std::byte(TAG_Compound))
	{
		// The top-level tag must be a Compound
		return eNBTParseError::npNoTopLevelCompound;
	}

	m_Tags.reserve(NBT_RESERVE_SIZE);

	m_Tags.emplace_back(TAG_Compound, -1);

	m_Pos = 1;

	PROPAGATE_ERROR(ReadString(m_Tags.back().m_NameStart, m_Tags.back().m_NameLength));

	// Parse iteratively using an explicit heap stack so deeply nested NBT cannot exhaust thread call stack:
	struct sParseFrame
	{
		size_t   m_ParentIdx;
		int      m_PrevSibling;
		eTagType m_ContainerType;  // TAG_Compound or TAG_List
		eTagType m_ListChildType;  // Child tag type when m_ContainerType == TAG_List
		int      m_Remaining;      // Remaining element count when m_ContainerType == TAG_List
	};

	std::vector<sParseFrame> Stack;
	Stack.reserve(16);
	Stack.push_back({ 0, -1, TAG_Compound, TAG_End, 0 });

	while (!Stack.empty())
	{
		eTagType TagType = TAG_End;
		int NewIdx = -1;

		{
			auto & Frame = Stack.back();
			if (Frame.m_ContainerType == TAG_Compound)
			{
				NEEDBYTES(1, eNBTParseError::npCompoundImbalancedTag);
				const auto TagTypeNum = m_Data[m_Pos];
				if ((TagTypeNum < std::byte(TAG_Min)) || (TagTypeNum > std::byte(TAG_Max)))
				{
					return eNBTParseError::npUnknownTag;
				}
				TagType = static_cast<eTagType>(TagTypeNum);
				m_Pos++;
				if (TagType == TAG_End)
				{
					m_Tags[Frame.m_ParentIdx].m_LastChild = Frame.m_PrevSibling;
					Stack.pop_back();
					continue;
				}

				if (m_Tags.size() >= MAX_PARSE_TAGS)
				{
					return eNBTParseError::npMaxTagsExceeded;
				}

				NewIdx = static_cast<int>(m_Tags.size());
				m_Tags.emplace_back(TagType, static_cast<int>(Frame.m_ParentIdx), Frame.m_PrevSibling);
				if (Frame.m_PrevSibling >= 0)
				{
					m_Tags[static_cast<size_t>(Frame.m_PrevSibling)].m_NextSibling = NewIdx;
				}
				else
				{
					m_Tags[Frame.m_ParentIdx].m_FirstChild = NewIdx;
				}
				Frame.m_PrevSibling = NewIdx;

				PROPAGATE_ERROR(ReadString(m_Tags.back().m_NameStart, m_Tags.back().m_NameLength));
			}
			else
			{
				// TAG_List:
				if (Frame.m_Remaining == 0)
				{
					m_Tags[Frame.m_ParentIdx].m_LastChild = Frame.m_PrevSibling;
					Stack.pop_back();
					continue;
				}
				--Frame.m_Remaining;

				if (m_Tags.size() >= MAX_PARSE_TAGS)
				{
					return eNBTParseError::npMaxTagsExceeded;
				}

				TagType = Frame.m_ListChildType;
				NewIdx = static_cast<int>(m_Tags.size());
				m_Tags.emplace_back(TagType, static_cast<int>(Frame.m_ParentIdx), Frame.m_PrevSibling);
				if (Frame.m_PrevSibling >= 0)
				{
					m_Tags[static_cast<size_t>(Frame.m_PrevSibling)].m_NextSibling = NewIdx;
				}
				else
				{
					m_Tags[Frame.m_ParentIdx].m_FirstChild = NewIdx;
				}
				Frame.m_PrevSibling = NewIdx;
			}
		}  // End Frame scope before any Stack.push_back()

		if (TagType == TAG_Compound)
		{
			if (Stack.size() >= MAX_PARSE_DEPTH)
			{
				return eNBTParseError::npMaxDepthExceeded;
			}
			Stack.push_back({ static_cast<size_t>(NewIdx), -1, TAG_Compound, TAG_End, 0 });
		}
		else if (TagType == TAG_List)
		{
			NEEDBYTES(1, eNBTParseError::npListMissingType);
			const auto ItemTypeNum = m_Data[m_Pos];
			if ((ItemTypeNum < std::byte(TAG_Min)) || (ItemTypeNum > std::byte(TAG_Max)))
			{
				return eNBTParseError::npUnknownTag;
			}
			const eTagType ItemType = static_cast<eTagType>(ItemTypeNum);
			m_Pos++;

			if (Stack.size() >= MAX_PARSE_DEPTH)
			{
				return eNBTParseError::npMaxDepthExceeded;
			}

			NEEDBYTES(4, eNBTParseError::npListMissingLength);
			const int Count = NetworkBufToHost<int>(m_Data.data() + m_Pos);
			m_Pos += 4;
			const auto MinChildSize = GetMinTagSize(ItemType);
			if ((Count < 0) || (static_cast<size_t>(Count) > (m_Data.size() - m_Pos) / MinChildSize))
			{
				return eNBTParseError::npListInvalidLength;
			}
			if (static_cast<size_t>(Count) > (MAX_PARSE_TAGS - m_Tags.size()))
			{
				return eNBTParseError::npMaxTagsExceeded;
			}
			if (Count > 0)
			{
				Stack.push_back({ static_cast<size_t>(NewIdx), -1, TAG_List, ItemType, Count });
			}
		}
		else
		{
			PROPAGATE_ERROR(ReadScalarTag());
		}
	}

	return eNBTParseError::npSuccess;
}





eNBTParseError cParsedNBT::ReadString(size_t & a_StringStart, size_t & a_StringLen)
{
	NEEDBYTES(2, eNBTParseError::npStringMissingLength);
	a_StringStart = m_Pos + 2;
	a_StringLen = static_cast<size_t>(NetworkBufToHost<UInt16>(m_Data.data() + m_Pos));
	NEEDBYTES(2 + a_StringLen, eNBTParseError::npStringInvalidLength);
	m_Pos += 2 + a_StringLen;
	return eNBTParseError::npSuccess;
}





#define CASE_SIMPLE_TAG(TAGTYPE, LEN) \
	case TAG_##TAGTYPE: \
	{ \
		NEEDBYTES(LEN, eNBTParseError::npSimpleMissing); \
		Tag.m_DataStart = m_Pos; \
		Tag.m_DataLength = LEN; \
		m_Pos += LEN; \
		return eNBTParseError::npSuccess; \
	}

eNBTParseError cParsedNBT::ReadScalarTag(void)
{
	cFastNBTTag & Tag = m_Tags.back();
	switch (Tag.m_Type)
	{
		CASE_SIMPLE_TAG(Byte,   1)
		CASE_SIMPLE_TAG(Short,  2)
		CASE_SIMPLE_TAG(Int,    4)
		CASE_SIMPLE_TAG(Long,   8)
		CASE_SIMPLE_TAG(Float,  4)
		CASE_SIMPLE_TAG(Double, 8)

		case TAG_String:
		{
			return ReadString(Tag.m_DataStart, Tag.m_DataLength);
		}

		case TAG_ByteArray:
		{
			NEEDBYTES(4, eNBTParseError::npArrayMissingLength);
			int len = NetworkBufToHost<int>(m_Data.data() + m_Pos);
			m_Pos += 4;
			size_t ByteLen = 0;
			if (!FormalKernels::CheckNbtArrayBounds(m_Pos, m_Data.size(), len, 1, ByteLen))
			{
				// Invalid length
				return eNBTParseError::npArrayInvalidLength;
			}
			Tag.m_DataLength = ByteLen;
			Tag.m_DataStart = m_Pos;
			m_Pos += ByteLen;
			return eNBTParseError::npSuccess;
		}

		case TAG_IntArray:
		{
			NEEDBYTES(4, eNBTParseError::npArrayMissingLength);
			int len = NetworkBufToHost<int>(m_Data.data() + m_Pos);
			m_Pos += 4;
			size_t ByteLen = 0;
			if (!FormalKernels::CheckNbtArrayBounds(m_Pos, m_Data.size(), len, 4, ByteLen))
			{
				// Invalid length
				return eNBTParseError::npArrayInvalidLength;
			}
			Tag.m_DataLength = ByteLen;
			Tag.m_DataStart = m_Pos;
			m_Pos += ByteLen;
			return eNBTParseError::npSuccess;
		}

		case TAG_Min:
		{
			return eNBTParseError::npUnknownTag;
		}

		case TAG_List:
		case TAG_Compound:
		{
			UNREACHABLE("Container tags are handled iteratively in Parse()");
		}
	}  // switch (iType)
	UNREACHABLE("Unsupported nbt tag type");
}

#undef CASE_SIMPLE_TAG





int cParsedNBT::FindChildByName(int a_Tag, const char * a_Name, size_t a_NameLength) const
{
	if (!IsValidTag(a_Tag))
	{
		return -1;
	}
	if (m_Tags[static_cast<size_t>(a_Tag)].m_Type != TAG_Compound)
	{
		return -1;
	}

	if (a_NameLength == 0)
	{
		a_NameLength = strlen(a_Name);
	}
	for (int Child = m_Tags[static_cast<size_t>(a_Tag)].m_FirstChild; Child != -1; Child = m_Tags[static_cast<size_t>(Child)].m_NextSibling)
	{
		if (
			(m_Tags[static_cast<size_t>(Child)].m_NameLength == a_NameLength) &&
			(memcmp(m_Data.data() + m_Tags[static_cast<size_t>(Child)].m_NameStart, a_Name, a_NameLength) == 0)
		)
		{
			return Child;
		}
	}  // for Child - children of a_Tag
	return -1;
}





int cParsedNBT::FindTagByPath(int a_Tag, const AString & a_Path) const
{
	if (!IsValidTag(a_Tag))
	{
		return -1;
	}
	size_t Begin = 0;
	size_t Length = a_Path.length();
	int Tag = a_Tag;
	for (size_t i = 0; i < Length; i++)
	{
		if (a_Path[i] != '\\')
		{
			continue;
		}
		Tag = FindChildByName(Tag, a_Path.c_str() + Begin, i - Begin);
		if (Tag < 0)
		{
			return -1;
		}
		Begin = i + 1;
	}  // for i - a_Path[]

	if (Begin < Length)
	{
		Tag = FindChildByName(Tag, a_Path.c_str() + Begin, Length - Begin);
	}
	return Tag;
}





size_t cParsedNBT::GetMinTagSize(eTagType a_TagType)
{
	switch (a_TagType)
	{
		case TAG_End:       return 1;
		case TAG_Byte:      return 1;
		case TAG_Short:     return 2;
		case TAG_Int:       return 4;
		case TAG_Long:      return 8;
		case TAG_Float:     return 4;
		case TAG_Double:    return 8;
		case TAG_String:    return 2;  // 2 bytes for the string length
		case TAG_ByteArray: return 4;  // 4 bytes for the count
		case TAG_List:      return 5;  // 1 byte list type + 4 bytes count
		case TAG_Compound:  return 1;  // Single TAG_End byte
		case TAG_IntArray:  return 4;  // 4 bytes for the count
	}
	UNREACHABLE("Unsupported nbt tag type");
}





////////////////////////////////////////////////////////////////////////////////
// cFastNBTWriter:

cFastNBTWriter::cFastNBTWriter(const AString & a_RootTagName) :
	m_CurrentStack(0)
{
	m_Stack[0].m_Type = TAG_Compound;
	m_Result.reserve(100 KiB);
	m_Result.push_back(std::byte(TAG_Compound));
	WriteString(a_RootTagName);
}





void cFastNBTWriter::BeginCompound(const AString & a_Name)
{
	if (m_CurrentStack >= MAX_STACK - 1)
	{
		ASSERT(!"Stack overflow");
		return;
	}

	TagCommon(a_Name, TAG_Compound);

	++m_CurrentStack;
	m_Stack[m_CurrentStack].m_Type = TAG_Compound;
}





void cFastNBTWriter::EndCompound(void)
{
	ASSERT(m_CurrentStack > 0);
	ASSERT(IsStackTopCompound());

	m_Result.push_back(std::byte(TAG_End));
	--m_CurrentStack;
}





void cFastNBTWriter::BeginList(const AString & a_Name, eTagType a_ChildrenType)
{
	if (m_CurrentStack >= MAX_STACK - 1)
	{
		ASSERT(!"Stack overflow");
		return;
	}

	TagCommon(a_Name, TAG_List);

	m_Result.push_back(std::byte(a_ChildrenType));
	m_Result.append(4, std::byte(0));

	++m_CurrentStack;
	m_Stack[m_CurrentStack].m_Type     = TAG_List;
	m_Stack[m_CurrentStack].m_Pos      = static_cast<int>(m_Result.size()) - 4;
	m_Stack[m_CurrentStack].m_Count    = 0;
	m_Stack[m_CurrentStack].m_ItemType = a_ChildrenType;
}





void cFastNBTWriter::EndList(void)
{
	ASSERT(m_CurrentStack > 0);
	ASSERT(m_Stack[m_CurrentStack].m_Type == TAG_List);

	// Update the list count:
	auto Value = HostToNetwork(m_Stack[m_CurrentStack].m_Count);
	std::copy(Value.begin(), Value.end(), m_Result.data() + m_Stack[m_CurrentStack].m_Pos);

	--m_CurrentStack;
}





void cFastNBTWriter::AddByte(const AString & a_Name, unsigned char a_Value)
{
	TagCommon(a_Name, TAG_Byte);
	m_Result.push_back(std::byte(a_Value));
}





void cFastNBTWriter::AddShort(const AString & a_Name, Int16 a_Value)
{
	TagCommon(a_Name, TAG_Short);
	auto Value = HostToNetwork(a_Value);
	m_Result.append(Value.begin(), Value.end());
}





void cFastNBTWriter::AddInt(const AString & a_Name, Int32 a_Value)
{
	TagCommon(a_Name, TAG_Int);
	auto Value = HostToNetwork(a_Value);
	m_Result.append(Value.begin(), Value.end());
}





void cFastNBTWriter::AddLong(const AString & a_Name, Int64 a_Value)
{
	TagCommon(a_Name, TAG_Long);
	auto Value = HostToNetwork(a_Value);
	m_Result.append(Value.begin(), Value.end());
}





void cFastNBTWriter::AddFloat(const AString & a_Name, float a_Value)
{
	TagCommon(a_Name, TAG_Float);
	auto Value = HostToNetwork(a_Value);
	m_Result.append(Value.begin(), Value.end());
}





void cFastNBTWriter::AddDouble(const AString & a_Name, double a_Value)
{
	TagCommon(a_Name, TAG_Double);
	auto Value = HostToNetwork(a_Value);
	m_Result.append(Value.begin(), Value.end());
}





void cFastNBTWriter::AddString(const AString & a_Name, const std::string_view a_Value)
{
	TagCommon(a_Name, TAG_String);
	const size_t ClampedLen = std::min<size_t>(a_Value.size(), std::numeric_limits<UInt16>::max());
	auto Length = HostToNetwork(static_cast<UInt16>(ClampedLen));
	m_Result.append(Length.begin(), Length.end());
	m_Result.append({ reinterpret_cast<const std::byte *>(a_Value.data()), ClampedLen });
}





void cFastNBTWriter::AddByteArray(const AString & a_Name, const char * a_Value, size_t a_NumElements)
{
	const size_t Clamped = std::min<size_t>(a_NumElements, static_cast<size_t>(std::numeric_limits<Int32>::max()));
	TagCommon(a_Name, TAG_ByteArray);
	auto Length = HostToNetwork(static_cast<UInt32>(Clamped));
	m_Result.append(Length.begin(), Length.end());
	m_Result.append(reinterpret_cast<const std::byte *>(a_Value), Clamped);
}





void cFastNBTWriter::AddByteArray(const AString & a_Name, size_t a_NumElements, unsigned char a_Value)
{
	const size_t Clamped = std::min<size_t>(a_NumElements, static_cast<size_t>(std::numeric_limits<Int32>::max()));
	TagCommon(a_Name, TAG_ByteArray);
	auto Length = HostToNetwork(static_cast<UInt32>(Clamped));
	m_Result.append(Length.begin(), Length.end());
	m_Result.append(Clamped, std::byte(a_Value));
}





void cFastNBTWriter::AddIntArray(const AString & a_Name, const Int32 * a_Value, size_t a_NumElements)
{
	static constexpr size_t MaxIntElems = static_cast<size_t>(std::numeric_limits<Int32>::max()) / 4U;
	const size_t Clamped = std::min<size_t>(a_NumElements, MaxIntElems);
	TagCommon(a_Name, TAG_IntArray);
	auto Length = HostToNetwork(static_cast<UInt32>(Clamped));
	const size_t BytesNeeded = 4U + (Clamped * 4U);
	size_t cap = m_Result.capacity();
	size_t size = m_Result.length();
	if ((cap - size) < BytesNeeded)
	{
		m_Result.reserve(size + BytesNeeded);
	}
	m_Result.append(Length.begin(), Length.end());
	for (size_t i = 0; i < Clamped; i++)
	{
		auto Element = HostToNetwork(a_Value[i]);
		m_Result.append(Element.begin(), Element.end());
	}
}





void cFastNBTWriter::Finish(void)
{
	ASSERT(m_CurrentStack == 0);
	m_Result.push_back(std::byte(TAG_End));
}





void cFastNBTWriter::WriteString(const std::string_view a_Data)
{
	const size_t ClampedLen = std::min<size_t>(a_Data.size(), std::numeric_limits<UInt16>::max());
	auto Length = HostToNetwork(static_cast<UInt16>(ClampedLen));
	m_Result.append(Length.begin(), Length.end());
	m_Result.append(reinterpret_cast<const std::byte *>(a_Data.data()), ClampedLen);
}
