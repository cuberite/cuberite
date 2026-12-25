// FuzzCubesetAndGenerators.cpp
// libFuzzer harness for Cuberite's cubeset loader, BFS piece generator, biome/height generators,
// and cave/ravine structure generators:
//   - cPrefabPiecePool::LoadFromString (raw + GZip-compressed Lua cubesets)
//   - cPieceGeneratorBFSTree::PlacePieces + cPrefab::Draw onto cChunkDesc
//   - cBiomeGen::CreateBiomeGen (Constant, CheckerBoard, DistortedVoronoi, MultiStepMap, TwoLevel, Grown, ...)
//   - cTerrainHeightGen::CreateHeightGen (Flat, Classic, Mountains, Biomal, ...) + caches
//   - cStructGenMarbleCaves, cStructGenDualRidgeCaves, cStructGenWormNestCaves, cStructGenRavines

#include "Globals.h"
extern "C"
{
	#include "lua/src/lua.h"
}
#include "tolua++/include/tolua++.h"
#include "Bindings/Bindings.h"
#include "Bindings/DeprecatedBindings.h"
#include "Bindings/LuaJson.h"
#include "Bindings/LuaState.h"
#include "Bindings/ManualBindings.h"
#include "DeadlockDetect.h"
#include "Entities/Entity.h"
#include "Generating/BioGen.h"
#include "Generating/Caves.h"
#include "Generating/ChunkDesc.h"
#include "Generating/ComposableGenerator.h"
#include "Generating/HeiGen.h"
#include "Generating/PieceGeneratorBFSTree.h"
#include "Generating/Prefab.h"
#include "Generating/PrefabPiecePool.h"
#include "Generating/Ravines.h"
#include "IniFile.h"
#include "StringCompression.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <fuzzer/FuzzedDataProvider.h>


// Minimal stubs required by LuaState.cpp & Prefab.cpp in standalone fuzzer:
TOLUA_API int tolua_AllToLua_open(lua_State *) { return 0; }
void cManualBindings::Bind(lua_State *) {}
void DeprecatedBindings::Bind(lua_State *) {}
void cLuaJson::Bind(cLuaState &) {}
extern "C" int luaopen_lsqlite3(lua_State *) { return 0; }
int luaopen_lxp(lua_State *) { return 0; }
void cDeadlockDetect::TrackCriticalSection(cCriticalSection &, const AString &) {}
void cDeadlockDetect::UntrackCriticalSection(cCriticalSection &) {}
const char * cEntity::GetClass(void) const { return "cEntity"; }
bool cLuaState::GetStackValue(int, cUUID *&) { return false; }

int BlockStringToType(const AString & a_BlockTypeString)
{
	int Val = 0;
	if (StringToInteger(a_BlockTypeString, Val) && (Val >= 0) && (Val <= 255))
	{
		return Val;
	}
	return E_BLOCK_STONE;
}


namespace
{

// Sanitizes a string for safe inclusion inside a double-quoted Lua string literal (no code execution / escapes):
std::string EscapeLuaLiteral(const std::string & a_In)
{
	std::string Out;
	Out.reserve(a_In.size());
	for (unsigned char Ch : a_In)
	{
		if ((Ch >= 0x20) && (Ch <= 0x7e) && (Ch != '"') && (Ch != '\\'))
		{
			Out.push_back(static_cast<char>(Ch));
		}
	}
	return Out;
}

class cFuzzConstBiomeGen final : public cBiomeGen
{
public:
	explicit cFuzzConstBiomeGen(EMCSBiome a_Biome) : m_Biome(a_Biome) {}
	virtual void GenBiomes(cChunkCoords, cChunkDef::BiomeMap & a_BiomeMap) override
	{
		for (auto & B : a_BiomeMap)
		{
			B = m_Biome;
		}
	}
private:
	EMCSBiome m_Biome;
};

class cFuzzConstHeightGen final : public cTerrainHeightGen
{
public:
	explicit cFuzzConstHeightGen(HEIGHTTYPE a_Height) : m_Height(a_Height) {}
	virtual void GenHeightMap(cChunkCoords, cChunkDef::HeightMap & a_HeightMap) override
	{
		for (auto & H : a_HeightMap)
		{
			H = m_Height;
		}
	}
	virtual HEIGHTTYPE GetHeightAt(int, int) override { return m_Height; }
private:
	HEIGHTTYPE m_Height;
};

void FuzzCubesetAndBFS(FuzzedDataProvider & a_FDP)
{
	cPrefabPiecePool Pool;

	// 25% of inputs test malformed GZip decompression safely (NEVER passing arbitrary decompressed
	// bytes into unsandboxed cLuaState::Create() inside LoadFromCubeset):
	if (a_FDP.ConsumeIntegralInRange<int>(0, 3) == 0)
	{
		std::string Gz = "\x1f\x8b\x08";
		Gz += a_FDP.ConsumeRemainingBytesAsString();
		try
		{
			Compression::Extractor Extractor;
			ContiguousByteBufferView View(reinterpret_cast<const std::byte *>(Gz.data()), Gz.size());
			(void)Extractor.ExtractGZip(View);
		}
		catch (const std::exception &)
		{
		}
		return;
	}

	const bool UseGzip = a_FDP.ConsumeBool();
	const int FormatVer = a_FDP.ConsumeIntegralInRange<int>(0, 2);
	const std::string AllowedBiomes = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(64));
	const int MinDensity = a_FDP.ConsumeIntegralInRange<int>(-10, 200);
	const int MaxDensity = a_FDP.ConsumeIntegralInRange<int>(-10, 200);

	std::string Lua = "Cubeset = {\n";
	Lua += "  Metadata = {\n";
	Lua += "    CubesetFormatVersion = " + std::to_string(FormatVer) + ",\n";
	Lua += "    AllowedBiomes = \"" + AllowedBiomes + "\",\n";
	Lua += "    MinDensity = " + std::to_string(MinDensity) + ",\n";
	Lua += "    MaxDensity = " + std::to_string(MaxDensity) + ",\n";
	Lua += "  },\n";
	Lua += "  Pieces = {\n";

	const int NumPieces = a_FDP.ConsumeIntegralInRange<int>(0, 4);
	for (int p = 0; p < NumPieces; ++p)
	{
		const int SizeX = a_FDP.ConsumeIntegralInRange<int>(-2, 5);
		const int SizeY = a_FDP.ConsumeIntegralInRange<int>(-2, 5);
		const int SizeZ = a_FDP.ConsumeIntegralInRange<int>(-2, 5);
		const int DataLen = a_FDP.ConsumeIntegralInRange<int>(0, 128);
		std::string BlockData;
		BlockData.reserve(static_cast<size_t>(DataLen));
		for (int i = 0; i < DataLen; ++i)
		{
			BlockData.push_back(a_FDP.ConsumeBool() ? 'a' : '.');
		}
		const std::string BlockDef = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(64));
		const std::string MergeStrat = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(24));
		const std::string VertLim = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(48));
		const std::string VertStrat = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(48));
		const std::string Modifiers = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(48));
		const std::string ExpandFloor = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(32));
		const std::string DepthWeight = EscapeLuaLiteral(a_FDP.ConsumeRandomLengthString(32));
		const int IsStarting = (p == 0) ? 1 : a_FDP.ConsumeIntegralInRange<int>(0, 1);
		const int DefaultWeight = a_FDP.ConsumeIntegralInRange<int>(-100, 10000);
		const int AllowedRot = a_FDP.ConsumeIntegralInRange<int>(0, 7);

		Lua += "    {\n";
		Lua += "      OriginData = { ExportName = \"p" + std::to_string(p) + "\" },\n";
		Lua += "      Size = { x = " + std::to_string(SizeX) + ", y = " + std::to_string(SizeY) + ", z = " + std::to_string(SizeZ) + " },\n";
		Lua += "      Hitbox = { MinX = 0, MinY = 0, MinZ = 0, MaxX = " + std::to_string(std::max(0, SizeX - 1))
			+ ", MaxY = " + std::to_string(std::max(0, SizeY - 1))
			+ ", MaxZ = " + std::to_string(std::max(0, SizeZ - 1)) + " },\n";
		Lua += "      BlockDefinitions = { \"a: 1: 0\", \"" + BlockDef + "\" },\n";
		Lua += "      BlockData = { \"" + BlockData + "\" },\n";
		Lua += "      Connectors = {\n";
		const int NumConns = a_FDP.ConsumeIntegralInRange<int>(0, 3);
		static constexpr const char * kDirs[] = { "X+", "X-", "Y+", "Y-", "Z+", "Z-", "invalid" };
		const bool CompatiblePair = a_FDP.ConsumeBool();
		for (int c = 0; c < NumConns; ++c)
		{
			const int ConnType = CompatiblePair ? ((p == 0) ? 1 : -1) : a_FDP.ConsumeIntegralInRange<int>(-3, 3);
			const int RX = a_FDP.ConsumeIntegralInRange<int>(-1, 4);
			const int RY = a_FDP.ConsumeIntegralInRange<int>(-1, 4);
			const int RZ = a_FDP.ConsumeIntegralInRange<int>(-1, 4);
			const char * Dir = CompatiblePair
				? ((p == 0) ? "X+" : "X-")
				: kDirs[a_FDP.ConsumeIntegralInRange<size_t>(0, std::size(kDirs) - 1)];
			Lua += "        { Type = " + std::to_string(ConnType)
				+ ", RelX = " + std::to_string(RX)
				+ ", RelY = " + std::to_string(RY)
				+ ", RelZ = " + std::to_string(RZ)
				+ ", Direction = \"" + Dir + "\" },\n";
		}
		Lua += "      },\n";
		Lua += "      Metadata = {\n";
		Lua += "        IsStarting = " + std::to_string(IsStarting) + ",\n";
		Lua += "        DefaultWeight = " + std::to_string(DefaultWeight) + ",\n";
		Lua += "        AllowedRotations = " + std::to_string(AllowedRot) + ",\n";
		Lua += "        DepthWeight = \"" + DepthWeight + "\",\n";
		Lua += "        MergeStrategy = \"" + MergeStrat + "\",\n";
		Lua += "        VerticalLimit = \"" + VertLim + "\",\n";
		Lua += "        VerticalStrategy = \"" + VertStrat + "\",\n";
		Lua += "        ExpandFloorStrategy = \"" + ExpandFloor + "\",\n";
		Lua += "        Modifiers = \"" + Modifiers + "\",\n";
		Lua += "      },\n";
		Lua += "    },\n";
	}
	Lua += "  },\n";
	Lua += "}\n";

	std::string Payload = Lua;
	if (UseGzip)
	{
		try
		{
			const auto Compressed = Compression::Compressor().CompressGZip(
				{ reinterpret_cast<const std::byte *>(Lua.data()), Lua.size() }
			);
			Payload.assign(Compressed.GetStringView());
		}
		catch (const std::exception &)
		{
			return;
		}
	}

	if (Pool.LoadFromString(Payload, "fuzz.cubeset", false))
	{
		cFuzzConstBiomeGen BioGen(biPlains);
		cFuzzConstHeightGen HeiGen(64);
		const int Seed = a_FDP.ConsumeIntegral<int>();
		Pool.AssignGens(Seed, BioGen, HeiGen, 62);

		cPieceGeneratorBFSTree Gen(Pool, Seed);
		cPlacedPieces Placed;
		const int BX = a_FDP.ConsumeIntegralInRange<int>(-1000, 1000);
		const int BZ = a_FDP.ConsumeIntegralInRange<int>(-1000, 1000);
		const int MaxDepth = a_FDP.ConsumeIntegralInRange<int>(0, 3);
		Gen.PlacePieces(BX, BZ, MaxDepth, Placed);

		cChunkDesc Desc(cChunkCoords{ BX >> 4, BZ >> 4 });
		for (size_t i = 0; (i < Placed.size()) && (i < 8); ++i)
		{
			if (Placed[i] != nullptr)
			{
				const auto & Prefab = static_cast<const cPrefab &>(Placed[i]->GetPiece());
				Prefab.Draw(Desc, Placed[i].get());
			}
		}
	}
}

void FuzzBiomeGens(FuzzedDataProvider & a_FDP)
{
	static constexpr const char * kBioGens[] = {
		"Constant", "CheckerBoard", "DistortedVoronoi", "MultiStepMap",
		"TwoLevel", "Grown", "GrownProt", "Voronoi"
	};
	const char * Name = kBioGens[a_FDP.ConsumeIntegralInRange<size_t>(0, std::size(kBioGens) - 1)];
	const int Seed = a_FDP.ConsumeIntegral<int>();

	cIniFile Ini;
	Ini.SetValue("Generator", "BiomeGen", Name);
	Ini.SetValue("Generator", "ConstantBiome", a_FDP.ConsumeRandomLengthString(24));
	Ini.SetValueI("Generator", "CheckerBoardBiomesSize", a_FDP.ConsumeIntegralInRange<int>(-8, 64));
	Ini.SetValueI("Generator", "DistortedVoronoiCellSize", a_FDP.ConsumeIntegralInRange<int>(-8, 128));
	Ini.SetValueI("Generator", "DistortedVoronoiBiomesJitter", a_FDP.ConsumeIntegralInRange<int>(-8, 64));
	Ini.SetValueI("Generator", "MultiStepMapOceanCellSize",
		a_FDP.ConsumeProbability<double>() < 0.25
			? a_FDP.ConsumeIntegral<int>()
			: a_FDP.ConsumeIntegralInRange<int>(-4, 64));
	Ini.SetValueI("Generator", "MultiStepMapMushroomIslandSize",
		a_FDP.ConsumeProbability<double>() < 0.25
			? a_FDP.ConsumeIntegral<int>()
			: a_FDP.ConsumeIntegralInRange<int>(-4, 64));
	Ini.SetValueI("Generator", "TwoLevelLargeSize", a_FDP.ConsumeIntegralInRange<int>(-4, 64));
	Ini.SetValueI("Generator", "TwoLevelSmallSize", a_FDP.ConsumeIntegralInRange<int>(-4, 64));
	Ini.SetValueI("Generator", "GrownBiomeSize", a_FDP.ConsumeIntegralInRange<int>(-4, 32));
	Ini.SetValueI("Generator", "VoronoiCellSize",
		a_FDP.ConsumeProbability<double>() < 0.25
			? a_FDP.ConsumeIntegral<int>()
			: a_FDP.ConsumeIntegralInRange<int>(-4, 128));

	bool CacheOff = false;
	auto Gen = cBiomeGen::CreateBiomeGen(Ini, Seed, CacheOff);
	if (Gen == nullptr)
	{
		return;
	}

	cChunkDef::BiomeMap Map{};
	const int CX = a_FDP.ConsumeIntegralInRange<int>(-100000, 100000);
	const int CZ = a_FDP.ConsumeIntegralInRange<int>(-100000, 100000);
	Gen->GenBiomes(cChunkCoords{ CX, CZ }, Map);

	if (a_FDP.ConsumeBool())
	{
		const size_t CacheSize = a_FDP.ConsumeIntegralInRange<size_t>(1, 8);
		cBioGenCache Cached(*Gen, CacheSize);
		cBiomeGen & CachedRef = Cached;
		CachedRef.GenBiomes(cChunkCoords{ CX, CZ }, Map);
		CachedRef.GenBiomes(cChunkCoords{ CX, CZ }, Map);  // cache hit path
		CachedRef.GenBiomes(cChunkCoords{ CX + 1, CZ }, Map);
	}
}

void FuzzHeightGens(FuzzedDataProvider & a_FDP)
{
	static constexpr const char * kHeiGens[] = {
		"Flat", "Classic", "Mountains", "Biomal", "Steppy", "MinMax"
	};
	const char * Name = kHeiGens[a_FDP.ConsumeIntegralInRange<size_t>(0, std::size(kHeiGens) - 1)];
	const int Seed = a_FDP.ConsumeIntegral<int>();

	cIniFile Ini;
	Ini.SetValue("Generator", "HeightGen", Name);
	Ini.SetValueI("Generator", "FlatHeight", a_FDP.ConsumeIntegralInRange<int>(-16, 300));
	Ini.SetValueF("Generator", "ClassicHeightFreq1", a_FDP.ConsumeFloatingPointInRange<double>(-1.0, 2.0));
	Ini.SetValueF("Generator", "ClassicHeightAmp1", a_FDP.ConsumeFloatingPointInRange<double>(-50.0, 50.0));
	Ini.SetValueF("Generator", "MountainsHeightFreq1", a_FDP.ConsumeFloatingPointInRange<double>(-1.0, 2.0));
	Ini.SetValueF("Generator", "MinMaxFrequency", a_FDP.ConsumeFloatingPointInRange<double>(0.01, 4.0));

	cFuzzConstBiomeGen BioGen(static_cast<EMCSBiome>(a_FDP.ConsumeIntegralInRange<int>(biFirstBiome, biMaxBiome)));
	bool CacheOff = false;
	auto Gen = cTerrainHeightGen::CreateHeightGen(Ini, BioGen, Seed, CacheOff);
	if (Gen == nullptr)
	{
		return;
	}

	cChunkDef::HeightMap Map{};
	const int CX = a_FDP.ConsumeIntegralInRange<int>(-100000, 100000);
	const int CZ = a_FDP.ConsumeIntegralInRange<int>(-100000, 100000);
	Gen->GenHeightMap(cChunkCoords{ CX, CZ }, Map);
	(void)Gen->GetHeightAt(CX * 16 + a_FDP.ConsumeIntegralInRange<int>(0, 15), CZ * 16 + a_FDP.ConsumeIntegralInRange<int>(0, 15));

	if (a_FDP.ConsumeBool())
	{
		const size_t CacheSize = a_FDP.ConsumeIntegralInRange<size_t>(1, 8);
		cHeiGenCache Cached(*Gen, CacheSize);
		Cached.GenHeightMap(cChunkCoords{ CX, CZ }, Map);
		Cached.GenHeightMap(cChunkCoords{ CX, CZ }, Map);
	}
	else
	{
		cHeiGenMultiCache Multi(std::move(Gen), 2, 2);
		Multi.GenHeightMap(cChunkCoords{ CX, CZ }, Map);
		Multi.GenHeightMap(cChunkCoords{ CX, CZ }, Map);
	}
}

void FuzzCavesAndRavines(FuzzedDataProvider & a_FDP)
{
	const int Seed = a_FDP.ConsumeIntegral<int>();
	const int CX = a_FDP.ConsumeIntegralInRange<int>(-1000, 1000);
	const int CZ = a_FDP.ConsumeIntegralInRange<int>(-1000, 1000);

	cChunkDesc Desc(cChunkCoords{ CX, CZ });
	Desc.FillBlocks(E_BLOCK_STONE, 0);
	for (int x = 0; x < 16; ++x)
	{
		for (int z = 0; z < 16; ++z)
		{
			Desc.SetHeight(x, z, 64);
		}
	}

	const uint8_t Sub = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 3);
	switch (Sub)
	{
		case 0:
		{
			cStructGenMarbleCaves Gen(Seed);
			static_cast<cFinishGen &>(Gen).GenFinish(Desc);
			break;
		}
		case 1:
		{
			const float Thresh = a_FDP.ConsumeFloatingPointInRange<float>(-2.0f, 2.0f);
			cStructGenDualRidgeCaves Gen(Seed, Thresh);
			static_cast<cFinishGen &>(Gen).GenFinish(Desc);
			break;
		}
		case 2:
		{
			const int Size = a_FDP.ConsumeIntegralInRange<int>(4, 32);
			const int Grid = a_FDP.ConsumeIntegralInRange<int>(16, 64);
			const int MaxOff = a_FDP.ConsumeIntegralInRange<int>(4, 32);
			cStructGenWormNestCaves Gen(Seed, Size, Grid, MaxOff);
			static_cast<cFinishGen &>(Gen).GenFinish(Desc);
			break;
		}
		case 3:
		{
			const int Size = a_FDP.ConsumeIntegralInRange<int>(4, 48);
			cStructGenRavines Gen(Seed, Size);
			static_cast<cFinishGen &>(Gen).GenFinish(Desc);
			break;
		}
	}
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 4)
	{
		return 0;
	}

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 3);

	switch (Mode)
	{
		case 0: FuzzCubesetAndBFS(FDP); break;
		case 1: FuzzBiomeGens(FDP); break;
		case 2: FuzzHeightGens(FDP); break;
		case 3: FuzzCavesAndRavines(FDP); break;
	}

	return 0;
}
