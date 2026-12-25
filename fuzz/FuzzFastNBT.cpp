// FuzzFastNBT.cpp
//
// libFuzzer target for Cuberite's cParsedNBT parser and tree accessors.

#include "Globals.h"
#include "WorldStorage/FastNBT.h"

#include <cstddef>
#include <cstdint>


namespace
{

void WalkNBTTag(const cParsedNBT & a_NBT, int a_Tag, size_t a_Depth, size_t & a_Visited)
{
	// Guard against runaway traversal in case of malformed cyclic links (not expected, but safe):
	if ((a_Tag < 0) || (a_Depth > 256) || (a_Visited > 100000))
	{
		return;
	}
	++a_Visited;

	const auto Name = a_NBT.GetName(a_Tag);
	if (!Name.empty())
	{
		// Exercise lookup helper on root/parent:
		(void)a_NBT.FindChildByName(a_NBT.GetRoot(), Name);
	}

	const auto Type = a_NBT.GetType(a_Tag);
	switch (Type)
	{
		case TAG_Byte:      (void)a_NBT.GetByte(a_Tag); break;
		case TAG_Short:     (void)a_NBT.GetShort(a_Tag); break;
		case TAG_Int:       (void)a_NBT.GetInt(a_Tag); break;
		case TAG_Long:      (void)a_NBT.GetLong(a_Tag); break;
		case TAG_Float:     (void)a_NBT.GetFloat(a_Tag); break;
		case TAG_Double:    (void)a_NBT.GetDouble(a_Tag); break;
		case TAG_String:    (void)a_NBT.GetStringView(a_Tag); break;
		case TAG_ByteArray:
		case TAG_IntArray:
		{
			const auto Len = a_NBT.GetDataLength(a_Tag);
			const auto * Ptr = a_NBT.GetData(a_Tag);
			if ((Len > 0) && (Ptr != nullptr))
			{
				volatile std::byte First = Ptr[0];
				volatile std::byte Last = Ptr[Len - 1];
				(void)First;
				(void)Last;
			}
			break;
		}
		case TAG_List:
		{
			(void)a_NBT.GetChildrenType(a_Tag);
			for (int Child = a_NBT.GetFirstChild(a_Tag); Child >= 0; Child = a_NBT.GetNextSibling(Child))
			{
				WalkNBTTag(a_NBT, Child, a_Depth + 1, a_Visited);
			}
			break;
		}
		case TAG_Compound:
		{
			for (int Child = a_NBT.GetFirstChild(a_Tag); Child >= 0; Child = a_NBT.GetNextSibling(Child))
			{
				WalkNBTTag(a_NBT, Child, a_Depth + 1, a_Visited);
			}
			break;
		}
		case TAG_End:
		{
			break;
		}
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	const ContiguousByteBufferView View(reinterpret_cast<const std::byte *>(a_Data), a_Size);
	cParsedNBT NBT(View);
	if (NBT.IsValid())
	{
		size_t Visited = 0;
		WalkNBTTag(NBT, NBT.GetRoot(), 0, Visited);
		(void)NBT.FindTagByPath(NBT.GetRoot(), "tag/display/Name");
		(void)NBT.FindTagByPath(NBT.GetRoot(), "ench");
		(void)NBT.FindTagByPath(NBT.GetRoot(), "Fireworks/Explosions");
	}
	else
	{
		(void)NBT.GetErrorCode().message();
		(void)NBT.GetErrorPos();
	}
	return 0;
}
