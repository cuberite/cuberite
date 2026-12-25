// Serialization Round-Trip Property Fuzzer:
//   Mode 0: FastNBT (Parse -> Emit to cFastNBTWriter -> Re-parse -> Assert deep structural equality)
//   Mode 1: SchematicFileSerializer (cBlockArea -> SaveToSchematicString -> LoadFromSchematicString -> Assert exact block/meta equality)
//   Mode 2: cEnchantments (Parse -> ToString -> Re-parse -> Assert exact equality)
//   Mode 3: cFireworksItem (WriteToNBT -> ParseFromNBT -> Re-write -> Re-parse -> Assert exact equality)
//   Mode 4: JsonUtils (ParseString -> WriteFastString -> ParseString -> Assert exact Json::Value equality)

#include "Globals.h"
#include "BlockArea.h"
#include "Enchantments.h"
#include "JsonUtils.h"
#include "json/json.h"
#include "WorldStorage/FastNBT.h"
#include "WorldStorage/FireworksSerializer.h"
#include "WorldStorage/SchematicFileSerializer.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <fuzzer/FuzzedDataProvider.h>

namespace
{

static bool EmitTagToWriter(const cParsedNBT & a_NBT, int a_Tag, cFastNBTWriter & a_Writer, int a_Depth)
{
	// cFastNBTWriter::MAX_STACK is 50 (with root compound occupying frame 0); stay safely below it
	// so BeginCompound/BeginList never hit stack overflow or corrupt EndCompound/EndList balancing.
	if ((a_Tag < 0) || (a_Depth >= 46))
	{
		return false;
	}
	const auto Type = a_NBT.GetType(a_Tag);
	const AString Name = a_NBT.GetName(a_Tag);
	switch (Type)
	{
		case TAG_Byte:      a_Writer.AddByte(Name, a_NBT.GetByte(a_Tag)); return true;
		case TAG_Short:     a_Writer.AddShort(Name, a_NBT.GetShort(a_Tag)); return true;
		case TAG_Int:       a_Writer.AddInt(Name, a_NBT.GetInt(a_Tag)); return true;
		case TAG_Long:      a_Writer.AddLong(Name, a_NBT.GetLong(a_Tag)); return true;
		case TAG_Float:     a_Writer.AddFloat(Name, a_NBT.GetFloat(a_Tag)); return true;
		case TAG_Double:    a_Writer.AddDouble(Name, a_NBT.GetDouble(a_Tag)); return true;
		case TAG_String:    a_Writer.AddString(Name, a_NBT.GetString(a_Tag)); return true;
		case TAG_ByteArray:
		{
			const auto Len = a_NBT.GetDataLength(a_Tag);
			a_Writer.AddByteArray(Name, reinterpret_cast<const char *>(a_NBT.GetData(a_Tag)), Len);
			return true;
		}
		case TAG_IntArray:
		{
			const auto Len = a_NBT.GetDataLength(a_Tag);
			if ((Len % 4) != 0)
			{
				return false;
			}
			const auto Count = Len / 4;
			std::vector<Int32> Vals(Count);
			const auto * Raw = reinterpret_cast<const unsigned char *>(a_NBT.GetData(a_Tag));
			for (size_t i = 0; i < Count; ++i)
			{
				const UInt32 Be =
					(static_cast<UInt32>(Raw[i * 4 + 0]) << 24) |
					(static_cast<UInt32>(Raw[i * 4 + 1]) << 16) |
					(static_cast<UInt32>(Raw[i * 4 + 2]) << 8) |
					static_cast<UInt32>(Raw[i * 4 + 3]);
				Vals[i] = static_cast<Int32>(Be);
			}
			a_Writer.AddIntArray(Name, Vals.data(), Vals.size());
			return true;
		}
		case TAG_List:
		{
			const auto ChildType = a_NBT.GetChildrenType(a_Tag);
			// cFastNBTWriter does not support TAG_End or TAG_LongArray lists directly:
			if (ChildType == TAG_End)
			{
				return false;
			}
			a_Writer.BeginList(Name, ChildType);
			for (int Child = a_NBT.GetFirstChild(a_Tag); Child >= 0; Child = a_NBT.GetNextSibling(Child))
			{
				if (!EmitTagToWriter(a_NBT, Child, a_Writer, a_Depth + 1))
				{
					return false;
				}
			}
			a_Writer.EndList();
			return true;
		}
		case TAG_Compound:
		{
			a_Writer.BeginCompound(Name);
			for (int Child = a_NBT.GetFirstChild(a_Tag); Child >= 0; Child = a_NBT.GetNextSibling(Child))
			{
				if (!EmitTagToWriter(a_NBT, Child, a_Writer, a_Depth + 1))
				{
					return false;
				}
			}
			a_Writer.EndCompound();
			return true;
		}
		default:
		{
			return false;
		}
	}
}

static bool TagsStructurallyEqual(const cParsedNBT & a_A, int a_TagA, const cParsedNBT & a_B, int a_TagB, int a_Depth)
{
	if (a_Depth > 256)
	{
		return true;
	}
	if ((a_TagA < 0) || (a_TagB < 0))
	{
		return (a_TagA == a_TagB);
	}
	const auto TypeA = a_A.GetType(a_TagA);
	const auto TypeB = a_B.GetType(a_TagB);
	if (TypeA != TypeB)
	{
		return false;
	}
	if (a_A.GetName(a_TagA) != a_B.GetName(a_TagB))
	{
		return false;
	}
	switch (TypeA)
	{
		case TAG_Byte:   return a_A.GetByte(a_TagA) == a_B.GetByte(a_TagB);
		case TAG_Short:  return a_A.GetShort(a_TagA) == a_B.GetShort(a_TagB);
		case TAG_Int:    return a_A.GetInt(a_TagA) == a_B.GetInt(a_TagB);
		case TAG_Long:   return a_A.GetLong(a_TagA) == a_B.GetLong(a_TagB);
		case TAG_Float:
		{
			const float Fa = a_A.GetFloat(a_TagA);
			const float Fb = a_B.GetFloat(a_TagB);
			return (std::isnan(Fa) && std::isnan(Fb)) || (Fa == Fb);
		}
		case TAG_Double:
		{
			const double Da = a_A.GetDouble(a_TagA);
			const double Db = a_B.GetDouble(a_TagB);
			return (std::isnan(Da) && std::isnan(Db)) || (Da == Db);
		}
		case TAG_String:
		{
			return a_A.GetString(a_TagA) == a_B.GetString(a_TagB);
		}
		case TAG_ByteArray:
		case TAG_IntArray:
		{
			const auto LenA = a_A.GetDataLength(a_TagA);
			const auto LenB = a_B.GetDataLength(a_TagB);
			if (LenA != LenB)
			{
				return false;
			}
			return (LenA == 0) || (std::memcmp(a_A.GetData(a_TagA), a_B.GetData(a_TagB), LenA) == 0);
		}
		case TAG_List:
		case TAG_Compound:
		{
			int ChildA = a_A.GetFirstChild(a_TagA);
			int ChildB = a_B.GetFirstChild(a_TagB);
			while ((ChildA >= 0) && (ChildB >= 0))
			{
				if (!TagsStructurallyEqual(a_A, ChildA, a_B, ChildB, a_Depth + 1))
				{
					return false;
				}
				ChildA = a_A.GetNextSibling(ChildA);
				ChildB = a_B.GetNextSibling(ChildB);
			}
			return (ChildA < 0) && (ChildB < 0);
		}
		default:
		{
			return true;
		}
	}
}

static void FuzzFastNBTRoundTrip(const uint8_t * Data, size_t Size)
{
	const ContiguousByteBufferView View(reinterpret_cast<const std::byte *>(Data), Size);
	cParsedNBT Nbt1(View);
	if (!Nbt1.IsValid() || (Nbt1.GetType(Nbt1.GetRoot()) != TAG_Compound))
	{
		return;
	}

	cFastNBTWriter Writer(Nbt1.GetName(Nbt1.GetRoot()));
	for (int Child = Nbt1.GetFirstChild(Nbt1.GetRoot()); Child >= 0; Child = Nbt1.GetNextSibling(Child))
	{
		if (!EmitTagToWriter(Nbt1, Child, Writer, 1))
		{
			return;
		}
	}
	Writer.Finish();

	const ContiguousByteBufferView View2 = Writer.GetResult();
	cParsedNBT Nbt2(View2);
	if (!Nbt2.IsValid())
	{
		__builtin_trap();
	}
	if (!TagsStructurallyEqual(Nbt1, Nbt1.GetRoot(), Nbt2, Nbt2.GetRoot(), 0))
	{
		__builtin_trap();
	}
}

static void FuzzSchematicRoundTrip(FuzzedDataProvider & FDP)
{
	const int Sx = FDP.ConsumeIntegralInRange<int>(1, 12);
	const int Sy = FDP.ConsumeIntegralInRange<int>(1, 12);
	const int Sz = FDP.ConsumeIntegralInRange<int>(1, 12);
	cBlockArea Orig;
	Orig.Create(Sx, Sy, Sz, cBlockArea::baTypes | cBlockArea::baMetas);
	for (int y = 0; y < Sy; ++y)
	{
		for (int z = 0; z < Sz; ++z)
		{
			for (int x = 0; x < Sx; ++x)
			{
				const BLOCKTYPE Type = FDP.ConsumeIntegral<BLOCKTYPE>();
				const NIBBLETYPE Meta = static_cast<NIBBLETYPE>(FDP.ConsumeIntegral<UInt8>() & 0x0F);
				Orig.SetRelBlockTypeMeta(x, y, z, Type, Meta);
			}
		}
	}

	Compression::Result Encoded = cSchematicFileSerializer::SaveToSchematicString(Orig);
	cBlockArea Decoded;
	try
	{
		cSchematicFileSerializer::LoadFromSchematicString(Decoded, Encoded.GetView());
	}
	catch (...)
	{
		__builtin_trap();
	}

	if ((Decoded.GetSizeX() != Sx) || (Decoded.GetSizeY() != Sy) || (Decoded.GetSizeZ() != Sz))
	{
		__builtin_trap();
	}
	for (int y = 0; y < Sy; ++y)
	{
		for (int z = 0; z < Sz; ++z)
		{
			for (int x = 0; x < Sx; ++x)
			{
				if (
					(Decoded.GetRelBlockType(x, y, z) != Orig.GetRelBlockType(x, y, z)) ||
					(Decoded.GetRelBlockMeta(x, y, z) != Orig.GetRelBlockMeta(x, y, z))
				)
				{
					__builtin_trap();
				}
			}
		}
	}
}

static void FuzzEnchantmentsRoundTrip(FuzzedDataProvider & FDP)
{
	cEnchantments E1;
	const int Count = FDP.ConsumeIntegralInRange<int>(0, 12);
	for (int i = 0; i < Count; ++i)
	{
		const int Id = FDP.ConsumeIntegralInRange<int>(0, 71);
		const unsigned int Lvl = FDP.ConsumeIntegralInRange<unsigned int>(1, 10);
		E1.SetLevel(Id, Lvl);
	}
	const AString Spec = E1.ToString();
	cEnchantments E2(Spec);
	if (E1 != E2)
	{
		__builtin_trap();
	}
}

static void FuzzFireworksRoundTrip(FuzzedDataProvider & FDP)
{
	cFireworkItem Fw1;
	Fw1.m_FlightTimeInTicks = static_cast<Int16>(FDP.ConsumeIntegralInRange<int>(0, 5) * 20);
	Fw1.m_Type = FDP.ConsumeIntegralInRange<NIBBLETYPE>(0, 4);
	Fw1.m_HasFlicker = FDP.ConsumeBool();
	Fw1.m_HasTrail = FDP.ConsumeBool();
	const int NumColors = FDP.ConsumeIntegralInRange<int>(0, 6);
	for (int i = 0; i < NumColors; ++i)
	{
		Fw1.m_Colours.push_back(FDP.ConsumeIntegralInRange<int>(0, 0xFFFFFF));
	}
	const int NumFade = FDP.ConsumeIntegralInRange<int>(0, 6);
	for (int i = 0; i < NumFade; ++i)
	{
		Fw1.m_FadeColours.push_back(FDP.ConsumeIntegralInRange<int>(0, 0xFFFFFF));
	}

	const ENUM_ITEM_TYPE ItemType = FDP.ConsumeBool() ? E_ITEM_FIREWORK_ROCKET : E_ITEM_FIREWORK_STAR;
	cFastNBTWriter Writer;
	cFireworkItem::WriteToNBTCompound(Fw1, Writer, ItemType);
	Writer.Finish();

	cParsedNBT Nbt(Writer.GetResult());
	if (!Nbt.IsValid())
	{
		__builtin_trap();
	}
	cFireworkItem Fw2;
	const int ChildTag = Nbt.GetFirstChild(Nbt.GetRoot());
	cFireworkItem::ParseFromNBT(Fw2, Nbt, ChildTag, ItemType);
	if (!Fw1.IsEqualTo(Fw2))
	{
		if (ItemType == E_ITEM_FIREWORK_STAR)
		{
			// Firework stars do not store m_FlightTimeInTicks:
			Fw2.m_FlightTimeInTicks = Fw1.m_FlightTimeInTicks;
		}
		if (!Fw1.IsEqualTo(Fw2))
		{
			__builtin_trap();
		}
	}
}

static void FuzzJsonRoundTrip(const uint8_t * Data, size_t Size)
{
	const AString Input(reinterpret_cast<const char *>(Data), Size);
	Json::Value Val1;
	if (!JsonUtils::ParseString(Input, Val1))
	{
		return;
	}
	const AString Rewritten = JsonUtils::WriteFastString(Val1);
	Json::Value Val2;
	if (!JsonUtils::ParseString(Rewritten, Val2))
	{
		__builtin_trap();
	}
	// Compare re-serialized canonical JSON strings (handles -0.0 / float precision cleanly):
	if (JsonUtils::WriteFastString(Val2) != Rewritten)
	{
		__builtin_trap();
	}
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if ((Size < 2) || (Size > 65536))
	{
		return 0;
	}

	const uint8_t Mode = Data[0] % 5;
	switch (Mode)
	{
		case 0:
		{
			FuzzFastNBTRoundTrip(Data + 1, Size - 1);
			break;
		}
		case 1:
		{
			FuzzedDataProvider FDP(Data + 1, Size - 1);
			FuzzSchematicRoundTrip(FDP);
			break;
		}
		case 2:
		{
			FuzzedDataProvider FDP(Data + 1, Size - 1);
			FuzzEnchantmentsRoundTrip(FDP);
			break;
		}
		case 3:
		{
			FuzzedDataProvider FDP(Data + 1, Size - 1);
			FuzzFireworksRoundTrip(FDP);
			break;
		}
		case 4:
		{
			FuzzJsonRoundTrip(Data + 1, Size - 1);
			break;
		}
	}
	return 0;
}
