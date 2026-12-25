// FuzzItemMetadata.cpp
//
// Dedicated libFuzzer target for Minecraft item NBT metadata & item deserialization:
//   - cProtocol_1_8_0::ParseItemMetadata & ReadItem
//   - cProtocol_1_9_0::ParseItemMetadata
//   - cProtocol_1_13::ReadItem & cProtocol_1_13_2::ReadItem
//   - EnchantmentSerializer::ParseFromNBT & cEnchantments::AddFromString
//   - cFireworkItem::ParseFromNBT & ColoursFromString / FadeColoursFromString
//   - cFastNBTWriter -> cParsedNBT -> ParseItemMetadata structured round-trips

#include "Globals.h"
#include "ProtocolStubs.h"
#include "ByteBuffer.h"
#include "ClientHandle.h"
#include "Enchantments.h"
#include "Item.h"
#include "Protocol/Protocol_1_8.h"
#include "Protocol/Protocol_1_9.h"
#include "Protocol/Protocol_1_13.h"
#include "WorldStorage/EnchantmentSerializer.h"
#include "WorldStorage/FastNBT.h"
#include "WorldStorage/FireworksSerializer.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

class cFuzzProto18 final : public cProtocol_1_8_0
{
public:
	using cProtocol_1_8_0::cProtocol_1_8_0;
	using cProtocol_1_8_0::ParseItemMetadata;
	using cProtocol_1_8_0::ReadItem;
};

class cFuzzProto19 final : public cProtocol_1_9_0
{
public:
	using cProtocol_1_9_0::cProtocol_1_9_0;
	using cProtocol_1_9_0::ParseItemMetadata;
};

class cFuzzProto113 final : public cProtocol_1_13
{
public:
	using cProtocol_1_13::cProtocol_1_13;
	using cProtocol_1_13::ReadItem;
};

class cFuzzProto1132 final : public cProtocol_1_13_2
{
public:
	using cProtocol_1_13_2::cProtocol_1_13_2;
	using cProtocol_1_13_2::ReadItem;
};

short PickItemType(FuzzedDataProvider & a_FDP)
{
	switch (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 6))
	{
		case 0: return E_ITEM_FIREWORK_ROCKET;
		case 1: return E_ITEM_FIREWORK_STAR;
		case 2: return E_ITEM_POTION;
		case 3: return E_ITEM_SPAWN_EGG;
		case 4: return E_ITEM_ENCHANTED_BOOK;
		case 5: return E_ITEM_DIAMOND_SWORD;
		default: return static_cast<short>(a_FDP.ConsumeIntegral<uint16_t>());
	}
}

ContiguousByteBuffer BuildStructuredItemNBT(FuzzedDataProvider & a_FDP)
{
	cFastNBTWriter Writer;
	const uint8_t NumTags = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 8);
	for (uint8_t i = 0; i < NumTags && a_FDP.remaining_bytes() > 0; ++i)
	{
		switch (a_FDP.ConsumeIntegralInRange<uint8_t>(0, 7))
		{
			case 0:
			{
				// ench / StoredEnchantments list (may be empty or have unexpected child type)
				const char * Name = a_FDP.ConsumeBool() ? "ench" : "StoredEnchantments";
				const eTagType ChildType = a_FDP.ConsumeBool()
					? TAG_Compound
					: static_cast<eTagType>(a_FDP.ConsumeIntegralInRange<int>(TAG_Byte, TAG_IntArray));
				Writer.BeginList(Name, ChildType);
				const uint8_t Count = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 4);
				for (uint8_t j = 0; j < Count && a_FDP.remaining_bytes() > 0; ++j)
				{
					if (ChildType == TAG_Compound)
					{
						Writer.BeginCompound("");
						if (a_FDP.ConsumeBool())
						{
							Writer.AddShort("id", static_cast<Int16>(a_FDP.ConsumeIntegral<uint16_t>()));
						}
						if (a_FDP.ConsumeBool())
						{
							Writer.AddShort("lvl", static_cast<Int16>(a_FDP.ConsumeIntegral<uint16_t>()));
						}
						if (a_FDP.ConsumeBool())
						{
							Writer.AddInt("id", static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>()));
						}
						Writer.EndCompound();
					}
					else if (ChildType == TAG_Int)
					{
						Writer.AddInt("", static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>()));
					}
					else if (ChildType == TAG_String)
					{
						Writer.AddString("", a_FDP.ConsumeRandomLengthString(32));
					}
					else
					{
						break;
					}
				}
				Writer.EndList();
				break;
			}
			case 1:
			{
				// display compound (Name, Lore, color)
				Writer.BeginCompound("display");
				if (a_FDP.ConsumeBool())
				{
					Writer.AddString("Name", a_FDP.ConsumeRandomLengthString(64));
				}
				if (a_FDP.ConsumeBool())
				{
					const eTagType LoreType = a_FDP.ConsumeBool() ? TAG_String : TAG_Int;
					Writer.BeginList("Lore", LoreType);
					const uint8_t Lines = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 4);
					for (uint8_t j = 0; j < Lines && a_FDP.remaining_bytes() > 0; ++j)
					{
						if (LoreType == TAG_String)
						{
							Writer.AddString("", a_FDP.ConsumeRandomLengthString(32));
						}
						else
						{
							Writer.AddInt("", static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>()));
						}
					}
					Writer.EndList();
				}
				if (a_FDP.ConsumeBool())
				{
					Writer.AddInt("color", static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>()));
				}
				Writer.EndCompound();
				break;
			}
			case 2:
			{
				// Fireworks compound
				Writer.BeginCompound("Fireworks");
				if (a_FDP.ConsumeBool())
				{
					Writer.AddByte("Flight", a_FDP.ConsumeIntegral<unsigned char>());
				}
				if (a_FDP.ConsumeBool())
				{
					const eTagType ExpType = a_FDP.ConsumeBool() ? TAG_Compound : TAG_Byte;
					Writer.BeginList("Explosions", ExpType);
					const uint8_t Count = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
					for (uint8_t j = 0; j < Count && a_FDP.remaining_bytes() > 0; ++j)
					{
						if (ExpType == TAG_Compound)
						{
							Writer.BeginCompound("");
							Writer.AddByte("Flicker", a_FDP.ConsumeIntegral<unsigned char>());
							Writer.AddByte("Trail", a_FDP.ConsumeIntegral<unsigned char>());
							Writer.AddByte("Type", a_FDP.ConsumeIntegral<unsigned char>());
							std::vector<Int32> Colors(a_FDP.ConsumeIntegralInRange<size_t>(0, 8));
							for (auto & C : Colors)
							{
								C = static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>());
							}
							if (!Colors.empty())
							{
								Writer.AddIntArray("Colors", Colors.data(), Colors.size());
								Writer.AddIntArray("FadeColors", Colors.data(), Colors.size());
							}
							Writer.EndCompound();
						}
						else
						{
							Writer.AddByte("", a_FDP.ConsumeIntegral<unsigned char>());
						}
					}
					Writer.EndList();
				}
				Writer.EndCompound();
				break;
			}
			case 3:
			{
				// Explosion compound
				Writer.BeginCompound("Explosion");
				Writer.AddByte("Flicker", a_FDP.ConsumeIntegral<unsigned char>());
				Writer.AddByte("Trail", a_FDP.ConsumeIntegral<unsigned char>());
				Writer.AddByte("Type", a_FDP.ConsumeIntegral<unsigned char>());
				std::vector<Int32> Colors(a_FDP.ConsumeIntegralInRange<size_t>(0, 8));
				for (auto & C : Colors)
				{
					C = static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>());
				}
				Writer.AddIntArray("Colors", Colors.data(), Colors.size());
				Writer.AddIntArray("FadeColors", Colors.data(), Colors.size());
				Writer.EndCompound();
				break;
			}
			case 4:
			{
				// EntityTag compound
				Writer.BeginCompound("EntityTag");
				Writer.AddString("id", a_FDP.ConsumeRandomLengthString(48));
				Writer.EndCompound();
				break;
			}
			case 5:
			{
				Writer.AddInt("RepairCost", static_cast<Int32>(a_FDP.ConsumeIntegral<uint32_t>()));
				break;
			}
			case 6:
			{
				Writer.AddString("Potion", a_FDP.ConsumeRandomLengthString(48));
				break;
			}
			default:
			{
				Writer.AddString(a_FDP.ConsumeRandomLengthString(16), a_FDP.ConsumeRandomLengthString(32));
				break;
			}
		}
	}
	Writer.Finish();
	return ContiguousByteBuffer(Writer.GetResult());
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 4);

	cClientHandle Client("127.0.0.1", 10);
	cFuzzProto18 Proto18(&Client, "localhost", cProtocol::State::Game);
	cFuzzProto19 Proto19(&Client, "localhost", cProtocol::State::Game);

	switch (Mode)
	{
		case 0:
		{
			// Raw NBT bytes -> ParseItemMetadata (1.8 and 1.9):
			cItem Item;
			Item.m_ItemType = PickItemType(FDP);
			const bool Use19 = FDP.ConsumeBool();
			const auto Rest = FDP.ConsumeRemainingBytes<std::byte>();
			const ContiguousByteBufferView View(Rest.data(), Rest.size());
			if (Use19)
			{
				Proto19.ParseItemMetadata(Item, View);
			}
			else
			{
				Proto18.ParseItemMetadata(Item, View);
			}
			break;
		}
		case 1:
		{
			// Structured NBT built with cFastNBTWriter -> ParseItemMetadata (1.8 & 1.9):
			cItem Item;
			Item.m_ItemType = PickItemType(FDP);
			const bool Use19 = FDP.ConsumeBool();
			const auto Buf = BuildStructuredItemNBT(FDP);
			if (Use19)
			{
				Proto19.ParseItemMetadata(Item, Buf);
			}
			else
			{
				Proto18.ParseItemMetadata(Item, Buf);
			}
			break;
		}
		case 2:
		{
			// Direct ReadItem across 1.8, 1.13, and 1.13.2:
			const uint8_t Ver = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			const size_t KeepBytes = FDP.ConsumeIntegralInRange<size_t>(0, 8);
			const auto Rest = FDP.ConsumeRemainingBytes<std::byte>();
			cByteBuffer BB(Rest.size() + 16);
			if (!Rest.empty())
			{
				BB.Write(Rest.data(), Rest.size());
			}
			cItem Item;
			if (Ver == 0)
			{
				(void)Proto18.ReadItem(BB, Item, KeepBytes);
			}
			else if (Ver == 1)
			{
				cFuzzProto113 Proto113(&Client, "localhost", cProtocol::State::Game);
				(void)Proto113.ReadItem(BB, Item, KeepBytes);
			}
			else
			{
				cFuzzProto1132 Proto1132(&Client, "localhost", cProtocol::State::Game);
				(void)Proto1132.ReadItem(BB, Item, KeepBytes);
			}
			break;
		}
		case 3:
		{
			// Direct EnchantmentSerializer & cFireworkItem::ParseFromNBT on raw NBT:
			const auto Rest = FDP.ConsumeRemainingBytes<std::byte>();
			const ContiguousByteBufferView View(Rest.data(), Rest.size());
			cParsedNBT NBT(View);
			if (NBT.IsValid())
			{
				cEnchantments Ench;
				cFireworkItem FW;
				for (int tag = NBT.GetFirstChild(NBT.GetRoot()); tag >= 0; tag = NBT.GetNextSibling(tag))
				{
					if (NBT.GetType(tag) == TAG_List)
					{
						EnchantmentSerializer::ParseFromNBT(Ench, NBT, tag);
					}
					else if (NBT.GetType(tag) == TAG_Compound)
					{
						cFireworkItem::ParseFromNBT(FW, NBT, tag, E_ITEM_FIREWORK_ROCKET);
						cFireworkItem::ParseFromNBT(FW, NBT, tag, E_ITEM_FIREWORK_STAR);
					}
				}
			}
			break;
		}
		case 4:
		{
			// String-based item metadata parsers:
			const auto Str = FDP.ConsumeRemainingBytesAsString();
			cEnchantments Ench(Str);
			(void)Ench.ToString();
			cFireworkItem FW;
			cFireworkItem::ColoursFromString(Str, FW);
			cFireworkItem::FadeColoursFromString(Str, FW);
			(void)cFireworkItem::ColoursToString(FW);
			(void)cFireworkItem::FadeColoursToString(FW);
			break;
		}
	}

	Client.Destroy();
	return 0;
}
