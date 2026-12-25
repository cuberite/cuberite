// FuzzChunkSerializerAndStats.cpp
// libFuzzer harness for:
//   - cChunkDataSerializer across all 6 protocol wire formats (v47 1.8, v107 1.9, v110 1.9.4, v393 1.13, v401 1.13.2, v477 1.14.4)
//   - StatisticsSerializer::Load (JSON player statistics)
//   - cIDCountSerializer::Load (GZip + NBT idcounts.dat)
//   - cScoreboardSerializer::Load / Save (GZip + NBT scoreboard.dat)
//   - cFurnaceRecipe, cBrewingRecipes, cCraftingRecipes text file parsers

#include "Globals.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <unistd.h>
#include <fuzzer/FuzzedDataProvider.h>

#include "BrewingRecipes.h"
#include "ChunkData.h"
#include "ClientHandle.h"
#include "CraftingRecipes.h"
#include "FurnaceRecipe.h"
#include "Map.h"
#include "OSSupport/File.h"
#include "OSSupport/GZipFile.h"
#include "Protocol/ChunkDataSerializer.h"
#include "Protocol/Protocol.h"
#include "ProtocolStubs.h"
#include "Scoreboard.h"
#include "StatisticsManager.h"
#include "World.h"
#include "WorldStorage/FastNBT.h"
#include "WorldStorage/MapSerializer.h"
#include "WorldStorage/ScoreboardSerializer.h"
#include "WorldStorage/StatisticsSerializer.h"


namespace
{

const AString & GetTempWorldDir()
{
	static AString Dir = []()
	{
		AString D = fmt::format(FMT_STRING("/tmp/cuberite_fuzz_world_{}"), static_cast<long>(getpid()));
		cFile::CreateFolder(D);
		cFile::CreateFolder(D + "/stats");
		cFile::CreateFolder(D + "/data");
		// Switch cwd to this isolated temp directory so recipe loaders read/write only inside /tmp:
		(void)chdir(D.c_str());
		return D;
	}();
	return Dir;
}

cWorld * GetDummyWorld()
{
	alignas(alignof(cWorld)) static unsigned char DummyWorldBuf[sizeof(cWorld)]{};
	return reinterpret_cast<cWorld *>(DummyWorldBuf);
}

void WriteRawOrGzipped(const AString & a_Path, const uint8_t * a_Payload, size_t a_Size)
{
	if ((a_Size > 0) && ((a_Payload[0] & 1) != 0))
	{
		// GZip-wrap raw NBT bytes so libFuzzer exercises the NBT parser directly at full speed:
		std::string_view View(reinterpret_cast<const char *>(a_Payload + 1), a_Size - 1);
		try
		{
			GZipFile::Write(a_Path, ContiguousByteBufferView(reinterpret_cast<const std::byte *>(View.data()), View.size()));
		}
		catch (const std::exception &)
		{
		}
	}
	else
	{
		// Write raw fuzzed bytes to exercise GZipFile error handling too:
		std::ofstream Out(a_Path, std::ios::binary | std::ios::trunc);
		Out.write(reinterpret_cast<const char *>(a_Payload), static_cast<std::streamsize>(a_Size));
	}
}

}  // namespace


// Minimal stubs for MapSerializer.cpp & Scoreboard.cpp:
unsigned int cMap::GetNumPixels(void) const { return m_Width * m_Height; }
eDimension cMap::GetDimension(void) const { return dimOverworld; }
void cClientHandle::SendScoreboardObjective(const AString &, const AString &, Byte) {}
void cClientHandle::SendScoreUpdate(const AString &, const AString &, cObjective::Score, Byte) {}
void cClientHandle::SendDisplayObjective(const AString &, cScoreboard::eDisplaySlot) {}


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2)
	{
		return 0;
	}

	const uint8_t Mode = Data[0] % 9;
	const uint8_t * Payload = Data + 1;
	const size_t PayloadSize = Size - 1;

	switch (Mode)
	{
		case 0:
		{
			// cChunkDataSerializer across all supported wire formats & dimensions
			if (PayloadSize < 4)
			{
				return 0;
			}
			static const eDimension Dims[] = { dimOverworld, dimNether, dimEnd };
			const eDimension Dim = Dims[Payload[0] % 3];

			ChunkBlockData BlockData;
			ChunkLightData LightData;
			unsigned char BiomeMap[cChunkDef::Width * cChunkDef::Width];
			std::memset(BiomeMap, Payload[1], sizeof(BiomeMap));

			// Populate a few sections from fuzzed bytes:
			size_t Pos = 2;
			ChunkLightData::SectionType BlockLightSec{};
			ChunkLightData::SectionType SkyLightSec{};
			std::memset(BlockLightSec, Payload[1], sizeof(BlockLightSec));
			std::memset(SkyLightSec, Payload[0], sizeof(SkyLightSec));
			LightData.SetSection(BlockLightSec, SkyLightSec, Payload[0] % cChunkDef::NumSections);

			for (int i = 0; i < 48 && (Pos + 4) <= PayloadSize; ++i)
			{
				int X = Payload[Pos] & 0x0F;
				int Y = Payload[Pos + 1];
				int Z = (Payload[Pos] >> 4) & 0x0F;
				BLOCKTYPE Type = Payload[Pos + 2];
				NIBBLETYPE Meta = Payload[Pos + 3] & 0x0F;
				BlockData.SetBlock({ X, Y, Z }, Type);
				BlockData.SetMeta({ X, Y, Z }, Meta);
				Pos += 4;
			}

			// Create dummy clients for each cached protocol version:
			static const UInt32 Versions[] = { 47, 107, 110, 393, 401, 477 };
			std::vector<std::shared_ptr<cClientHandle>> Clients;
			Clients.reserve(6);
			for (UInt32 V : Versions)
			{
				auto Client = std::make_shared<cClientHandle>("127.0.0.1", 4);
				Client->SetProtocolVersion(V);
				Clients.push_back(std::move(Client));
			}

			cChunkDataSerializer Serializer(Dim);
			Serializer.SendToClients(0, 0, BlockData, LightData, BiomeMap, Clients);
			break;
		}

		case 1:
		{
			// StatisticsSerializer::Load (JSON stats file)
			const auto & WorldDir = GetTempWorldDir();
			const AString StatPath = WorldDir + "/stats/fuzz_player.json";
			{
				std::ofstream Out(StatPath, std::ios::binary | std::ios::trunc);
				Out.write(reinterpret_cast<const char *>(Payload), static_cast<std::streamsize>(PayloadSize));
			}
			StatisticsManager Manager;
			try
			{
				StatisticsSerializer::Load(Manager, WorldDir, "fuzz_player");
			}
			catch (const std::exception &)
			{
			}
			break;
		}

		case 2:
		{
			// cIDCountSerializer::Load (GZip NBT idcounts.dat)
			const auto & WorldDir = GetTempWorldDir();
			WriteRawOrGzipped(WorldDir + "/data/idcounts.dat", Payload, PayloadSize);
			cIDCountSerializer Ser(WorldDir);
			try
			{
				(void)Ser.Load();
			}
			catch (const std::exception &)
			{
			}
			break;
		}

		case 3:
		{
			// cScoreboardSerializer::Load + Save (GZip NBT scoreboard.dat)
			const auto & WorldDir = GetTempWorldDir();
			WriteRawOrGzipped(WorldDir + "/data/scoreboard.dat", Payload, PayloadSize);
			cScoreboard Scoreboard(GetDummyWorld());
			cScoreboardSerializer Ser(WorldDir, &Scoreboard);
			try
			{
				if (Ser.Load())
				{
					(void)Scoreboard.GetNumObjectives();
					(void)Scoreboard.GetNumTeams();
					(void)Scoreboard.GetTeamNames();
					(void)Ser.Save();
				}
			}
			catch (const std::exception &)
			{
			}
			break;
		}

		case 4:
		{
			// cFurnaceRecipe file parser (furnace.txt)
			const auto & WorldDir = GetTempWorldDir();
			{
				std::ofstream Out(WorldDir + "/furnace.txt", std::ios::binary | std::ios::trunc);
				Out.write(reinterpret_cast<const char *>(Payload), static_cast<std::streamsize>(PayloadSize));
			}
			cFurnaceRecipe Recipes;
			cItem Probe(E_BLOCK_COBBLESTONE, 1, 0);
			(void)Recipes.GetRecipeFrom(Probe);
			(void)Recipes.IsFuel(Probe);
			(void)Recipes.GetBurnTime(Probe);
			break;
		}

		case 5:
		{
			// cBrewingRecipes file parser (brewing.txt)
			const auto & WorldDir = GetTempWorldDir();
			{
				std::ofstream Out(WorldDir + "/brewing.txt", std::ios::binary | std::ios::trunc);
				Out.write(reinterpret_cast<const char *>(Payload), static_cast<std::streamsize>(PayloadSize));
			}
			cBrewingRecipes Recipes;
			cItem Potion(E_ITEM_POTION, 1, static_cast<short>(PayloadSize & 0x7FFF));
			cItem Gunpowder(E_ITEM_GUNPOWDER, 1, 0);
			(void)Recipes.GetRecipeFrom(Potion, Gunpowder);
			(void)Recipes.IsIngredient(Gunpowder);
			(void)Recipes.IsBottle(Potion);
			(void)Recipes.IsFuel(Gunpowder);
			break;
		}

		case 6:
		{
			// cCraftingRecipes file parser (crafting.txt)
			const auto & WorldDir = GetTempWorldDir();
			{
				std::ofstream Out(WorldDir + "/crafting.txt", std::ios::binary | std::ios::trunc);
				Out.write(reinterpret_cast<const char *>(Payload), static_cast<std::streamsize>(PayloadSize));
			}
			cCraftingRecipes Recipes;
			(void)Recipes.GetRecipeNameMap();
			(void)Recipes.GetRecipeById(0);
			(void)Recipes.GetRecipeById(999999);
			std::set<cItem, cItem::sItemCompare> Known;
			cItem Wood(E_BLOCK_PLANKS, 1, 0);
			Known.insert(Wood);
			(void)Recipes.FindNewRecipesForItem(Wood, Known);
			break;
		}

		case 7:
		{
			// Structured cScoreboardSerializer + cScoreboard lifecycle (NBT Objectives, PlayerScores, Teams, DisplaySlots):
			FuzzedDataProvider FDP(Payload, PayloadSize);
			cFastNBTWriter Writer;
			Writer.BeginCompound("data");

			Writer.BeginList("Objectives", TAG_Compound);
			const int NumObj = FDP.ConsumeIntegralInRange<int>(0, 4);
			std::vector<AString> ObjNames;
			for (int i = 0; i < NumObj; ++i)
			{
				AString Name = FDP.ConsumeRandomLengthString(16);
				AString Disp = FDP.ConsumeRandomLengthString(16);
				AString Crit = FDP.ConsumeRandomLengthString(24);
				ObjNames.push_back(Name);
				Writer.BeginCompound("");
				Writer.AddString("Name", Name);
				Writer.AddString("DisplayName", Disp);
				Writer.AddString("CriteriaName", Crit);
				Writer.EndCompound();
			}
			Writer.EndList();

			Writer.BeginList("PlayerScores", TAG_Compound);
			const int NumScores = FDP.ConsumeIntegralInRange<int>(0, 4);
			for (int i = 0; i < NumScores; ++i)
			{
				Writer.BeginCompound("");
				Writer.AddInt("Score", FDP.ConsumeIntegral<int>());
				Writer.AddString("Name", FDP.ConsumeRandomLengthString(16));
				AString Obj = (!ObjNames.empty() && FDP.ConsumeBool())
					? ObjNames[FDP.ConsumeIntegralInRange<size_t>(0, ObjNames.size() - 1)]
					: FDP.ConsumeRandomLengthString(16);
				Writer.AddString("Objective", Obj);
				Writer.EndCompound();
			}
			Writer.EndList();

			Writer.BeginList("Teams", TAG_Compound);
			const int NumTeams = FDP.ConsumeIntegralInRange<int>(0, 3);
			for (int i = 0; i < NumTeams; ++i)
			{
				Writer.BeginCompound("");
				Writer.AddString("Name", FDP.ConsumeRandomLengthString(16));
				Writer.AddString("DisplayName", FDP.ConsumeRandomLengthString(16));
				Writer.AddString("Prefix", FDP.ConsumeRandomLengthString(8));
				Writer.AddString("Suffix", FDP.ConsumeRandomLengthString(8));
				Writer.AddByte("AllowFriendlyFire", FDP.ConsumeBool() ? 1 : 0);
				Writer.AddByte("SeeFriendlyInvisibles", FDP.ConsumeBool() ? 1 : 0);
				Writer.BeginList("Players", TAG_String);
				const int NumP = FDP.ConsumeIntegralInRange<int>(0, 3);
				for (int p = 0; p < NumP; ++p)
				{
					Writer.AddString("", FDP.ConsumeRandomLengthString(16));
				}
				Writer.EndList();
				Writer.EndCompound();
			}
			Writer.EndList();

			Writer.BeginCompound("DisplaySlots");
			AString SlotObj = (!ObjNames.empty()) ? ObjNames[0] : FDP.ConsumeRandomLengthString(16);
			Writer.AddString("slot_0", SlotObj);
			Writer.AddString("slot_1", FDP.ConsumeRandomLengthString(16));
			Writer.AddString("slot_2", SlotObj);
			Writer.EndCompound();

			Writer.EndCompound();
			Writer.Finish();

			const auto & WorldDir = GetTempWorldDir();
			try
			{
				GZipFile::Write(WorldDir + "/data/scoreboard.dat", Writer.GetResult());
				cScoreboard Scoreboard(GetDummyWorld());
				cScoreboardSerializer Ser(WorldDir, &Scoreboard);
				if (Ser.Load())
				{
					auto Client = std::make_shared<cClientHandle>("127.0.0.1", 4);
					Scoreboard.SendTo(*Client);
					Scoreboard.AddPlayerScore("fuzz_player", cObjective::otDummy, FDP.ConsumeIntegralInRange<int>(-100, 100));
					// Exercise valid + boundary enum slot values (0..dsCount):
					Scoreboard.SetDisplay(SlotObj, static_cast<cScoreboard::eDisplaySlot>(FDP.ConsumeIntegralInRange<int>(0, static_cast<int>(cScoreboard::dsCount))));
					(void)Scoreboard.GetObjectiveIn(static_cast<cScoreboard::eDisplaySlot>(FDP.ConsumeIntegralInRange<int>(0, static_cast<int>(cScoreboard::dsCount))));
					(void)Ser.Save();
					if (!ObjNames.empty())
					{
						Scoreboard.RemoveObjective(ObjNames[0]);
					}
				}
			}
			catch (const std::exception &)
			{
			}
			break;
		}

		case 8:
		{
			// Structured cIDCountSerializer NBT round-trip:
			FuzzedDataProvider FDP(Payload, PayloadSize);
			cFastNBTWriter Writer;
			if (FDP.ConsumeBool())
			{
				Writer.AddShort("map", FDP.ConsumeIntegral<Int16>());
			}
			else
			{
				Writer.AddInt("map", FDP.ConsumeIntegral<Int32>());
			}
			Writer.Finish();
			const auto & WorldDir = GetTempWorldDir();
			try
			{
				GZipFile::Write(WorldDir + "/data/idcounts.dat", Writer.GetResult());
				cIDCountSerializer Ser(WorldDir);
				(void)Ser.Load();
				(void)Ser.Save();
			}
			catch (const std::exception &)
			{
			}
			break;
		}
	}

	return 0;
}
