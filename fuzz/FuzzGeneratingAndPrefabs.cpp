// FuzzGeneratingAndPrefabs.cpp
// libFuzzer harness for Cuberite's world generation & prefab parsers:
//   - cPrefab (ParseCharMap, ParseBlockImage, ParseConnectors, ParseDepthWeight, rotations, Draw onto cChunkDesc)
//   - CreateVerticalStrategyFromString / GetVerticalPlacement
//   - CreateVerticalLimitFromString / CanBeAtHeight
//   - cPiece::cConnector::StringToDirection
//   - cNoise / cCubicNoise / cPerlinNoise / cRidgedMultiNoise
//   - cStringAccumCommandOutputCallback (src/CommandOutput.cpp)

#include "Globals.h"
#include "CommandOutput.h"
#include "Generating/ChunkDesc.h"
#include "Generating/ChunkGenerator.h"
#include "Generating/PieceModifier.h"
#include "Generating/PiecePool.h"
#include "Generating/Prefab.h"
#include "Generating/VerticalLimit.h"
#include "Generating/VerticalStrategy.h"
#include "Noise/Noise.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <fuzzer/FuzzedDataProvider.h>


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

class cFuzzBiomeGen final : public cBiomeGen
{
public:
	virtual void GenBiomes(cChunkCoords, cChunkDef::BiomeMap & a_BiomeMap) override
	{
		for (auto & B : a_BiomeMap)
		{
			B = biPlains;
		}
	}
};

class cFuzzHeightGen final : public cTerrainHeightGen
{
public:
	explicit cFuzzHeightGen(HEIGHTTYPE a_Height) : m_Height(a_Height) {}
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

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	if (a_Size < 4)
	{
		return 0;
	}

	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 5);

	switch (Mode)
	{
		case 0:
		{
			// cPrefab::sDef parsing (CharMap, Image, Connectors, DepthWeight) + rotations + Draw onto cChunkDesc:
			const int SizeX = FDP.ConsumeIntegralInRange<int>(1, 8);
			const int SizeY = FDP.ConsumeIntegralInRange<int>(1, 8);
			const int SizeZ = FDP.ConsumeIntegralInRange<int>(1, 8);

			const std::string CharMap = FDP.ConsumeRandomLengthString(256);
			const std::string Image = FDP.ConsumeRandomLengthString(512);
			const std::string Connectors = FDP.ConsumeRandomLengthString(256);
			const std::string DepthWeight = FDP.ConsumeRandomLengthString(128);

			cPrefab::sDef Def{};
			Def.m_SizeX = SizeX;
			Def.m_SizeY = SizeY;
			Def.m_SizeZ = SizeZ;
			Def.m_HitboxMinX = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_HitboxMinY = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_HitboxMinZ = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_HitboxMaxX = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_HitboxMaxY = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_HitboxMaxZ = FDP.ConsumeIntegralInRange<int>(-4, 8);
			Def.m_CharMap = CharMap.c_str();
			Def.m_Image = Image.c_str();
			Def.m_Connectors = Connectors.c_str();
			Def.m_AllowedRotations = FDP.ConsumeIntegralInRange<int>(0, 7);
			static constexpr cBlockArea::eMergeStrategy kStrategies[] = {
				cBlockArea::msOverwrite,
				cBlockArea::msFillAir,
				cBlockArea::msImprint,
				cBlockArea::msLake,
				cBlockArea::msSpongePrint,
				cBlockArea::msDifference,
				cBlockArea::msSimpleCompare,
				cBlockArea::msMask,
			};
			Def.m_MergeStrategy = kStrategies[FDP.ConsumeIntegralInRange<size_t>(0, 7)];
			Def.m_ExtendFloorStrategy = static_cast<cPrefab::eExtendFloorStrategy>(FDP.ConsumeIntegralInRange<int>(0, 2));
			Def.m_DefaultWeight = FDP.ConsumeIntegralInRange<int>(-10, 100);
			Def.m_DepthWeight = FDP.ConsumeBool() ? DepthWeight.c_str() : nullptr;
			Def.m_AddWeightIfSame = FDP.ConsumeIntegralInRange<int>(-10, 10);
			Def.m_MoveToGround = FDP.ConsumeBool();

			cPrefab Prefab(Def);
			if (FDP.ConsumeBool())
			{
				auto ModStr = FDP.ConsumeRandomLengthString(128);
				(void)Prefab.SetPieceModifiersFromString(ModStr, false);
			}
			const cPiece & Piece = Prefab;
			(void)Piece.GetConnectors();
			(void)Piece.GetSize();
			(void)Piece.GetHitBox();
			for (int Rot = 0; Rot < 4; ++Rot)
			{
				(void)Piece.CanRotateCCW(Rot);
			}

			cChunkDesc Desc({ 0, 0 });
			const int DrawRot = FDP.ConsumeIntegralInRange<int>(0, 3);
			if (Piece.CanRotateCCW(DrawRot))
			{
				const Vector3i Pos(
					FDP.ConsumeIntegralInRange<int>(-16, 32),
					FDP.ConsumeIntegralInRange<int>(-8, 260),
					FDP.ConsumeIntegralInRange<int>(-16, 32)
				);
				Prefab.Draw(Desc, Pos, DrawRot);
			}
			break;
		}

		case 1:
		{
			// CreateVerticalStrategyFromString + GetVerticalPlacement:
			const std::string Desc = FDP.ConsumeRandomLengthString(128);
			auto Strategy = CreateVerticalStrategyFromString(Desc, false);
			if (Strategy != nullptr)
			{
				cFuzzBiomeGen BiomeGen;
				cFuzzHeightGen HeightGen(FDP.ConsumeIntegralInRange<HEIGHTTYPE>(0, 255));
				Strategy->AssignGens(
					FDP.ConsumeIntegral<int>(),
					BiomeGen,
					HeightGen,
					FDP.ConsumeIntegralInRange<int>(0, 255)
				);
				for (int i = 0; (i < 4) && (FDP.remaining_bytes() >= 8); ++i)
				{
					int X = FDP.ConsumeIntegral<int>();
					int Z = FDP.ConsumeIntegral<int>();
					(void)Strategy->GetVerticalPlacement(X, Z);
				}
			}
			break;
		}

		case 2:
		{
			// CreateVerticalLimitFromString + CanBeAtHeight:
			const std::string Desc = FDP.ConsumeRandomLengthString(128);
			auto Limit = CreateVerticalLimitFromString(Desc, false);
			if (Limit != nullptr)
			{
				cFuzzBiomeGen BiomeGen;
				cFuzzHeightGen HeightGen(FDP.ConsumeIntegralInRange<HEIGHTTYPE>(0, 255));
				Limit->AssignGens(
					FDP.ConsumeIntegral<int>(),
					BiomeGen,
					HeightGen,
					FDP.ConsumeIntegralInRange<int>(0, 255)
				);
				for (int i = 0; (i < 4) && (FDP.remaining_bytes() >= 12); ++i)
				{
					int X = FDP.ConsumeIntegral<int>();
					int Z = FDP.ConsumeIntegral<int>();
					int H = FDP.ConsumeIntegral<int>();
					(void)Limit->CanBeAtHeight(X, Z, H);
				}
			}
			break;
		}

		case 3:
		{
			// cNoise / cCubicNoise / cPerlinNoise / cRidgedMultiNoise with fuzzed seeds & coords:
			const int Seed = FDP.ConsumeIntegral<int>();
			cNoise Noise(Seed);
			for (int i = 0; (i < 4) && (FDP.remaining_bytes() >= 12); ++i)
			{
				int X = FDP.ConsumeIntegral<int>();
				int Y = FDP.ConsumeIntegral<int>();
				int Z = FDP.ConsumeIntegral<int>();
				(void)Noise.IntNoise1DInt(X);
				(void)Noise.IntNoise2DInt(X, Z);
				(void)Noise.IntNoise3DInt(X, Y, Z);
			}

			cPerlinNoise Perlin(Seed);
			Perlin.AddOctave(FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.01f, 16.0f), FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.01f, 16.0f));
			std::array<NOISE_DATATYPE, 16 * 16> Grid2D{};
			const auto StartX1 = FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(-1000.0f, 1000.0f);
			const auto EndX1 = StartX1 + FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.1f, 1000.0f);
			const auto StartY1 = FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(-1000.0f, 1000.0f);
			const auto EndY1 = StartY1 + FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.1f, 1000.0f);
			Perlin.Generate2D(Grid2D.data(), 16, 16, StartX1, EndX1, StartY1, EndY1);

			cRidgedMultiNoise Ridged(Seed);
			Ridged.AddOctave(FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.01f, 16.0f), FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.01f, 16.0f));
			const auto StartX2 = FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(-1000.0f, 1000.0f);
			const auto EndX2 = StartX2 + FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.1f, 1000.0f);
			const auto StartY2 = FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(-1000.0f, 1000.0f);
			const auto EndY2 = StartY2 + FDP.ConsumeFloatingPointInRange<NOISE_DATATYPE>(0.1f, 1000.0f);
			Ridged.Generate2D(Grid2D.data(), 16, 16, StartX2, EndX2, StartY2, EndY2);
			break;
		}

		case 4:
		{
			// cStringAccumCommandOutputCallback (Out / Finished):
			cStringAccumCommandOutputCallback CB;
			while (FDP.remaining_bytes() > 0)
			{
				auto S = FDP.ConsumeRandomLengthString(128);
				CB.Out(S);
			}
			CB.Finished();
			(void)CB.GetAccum().size();
			break;
		}

		case 5:
		{
			// CreatePieceModifierFromString + Modify() (raw, structured, and extreme Min/MaxNoiseMeta):
			std::string Def;
			const uint8_t SubKind = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);
			if (SubKind == 0)
			{
				Def = FDP.ConsumeRandomLengthString(256);
			}
			else if (SubKind == 1)
			{
				Def = "{RandomizeBlocks|" + FDP.ConsumeRandomLengthString(64) + "|" + FDP.ConsumeRandomLengthString(128) + "}";
			}
			else
			{
				const int MinMeta = FDP.ConsumeIntegral<int>();
				const int MaxMeta = FDP.ConsumeIntegral<int>();
				Def = "{RandomizeBlocks|Noise|1:" + std::to_string(MinMeta) + ":" + std::to_string(MaxMeta) + "}";
			}
			auto Mods = std::make_shared<cPiece::cPieceModifiers>();
			if (CreatePieceModifierFromString(Def, Mods, false))
			{
				cBlockArea BA;
				BA.Create(4, 4, 4, FDP.ConsumeBool() ? (cBlockArea::baTypes | cBlockArea::baMetas) : cBlockArea::baTypes);
				BA.Fill(cBlockArea::baTypes, E_BLOCK_STONE, 0);
				const int Seed = FDP.ConsumeIntegral<int>();
				const Vector3i Pos{
					FDP.ConsumeIntegralInRange<int>(-1000, 1000),
					FDP.ConsumeIntegralInRange<int>(0, 255),
					FDP.ConsumeIntegralInRange<int>(-1000, 1000)
				};
				const int Rot = FDP.ConsumeIntegralInRange<int>(0, 3);
				for (auto & Mod : *Mods)
				{
					Mod->AssignSeed(Seed);
					Mod->Modify(BA, Pos, Rot);
				}
			}
			break;
		}
	}

	return 0;
}
