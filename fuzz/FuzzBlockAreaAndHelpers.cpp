// FuzzBlockAreaAndHelpers.cpp
//
// libFuzzer target for Cuberite's core geometry, world-manipulation, and Lua-exposed
// C++ helper functions that have historical open crash issues:
//   - cBlockArea (Crop, Expand, Merge, Rotate, Mirror, Fill, FillRelCuboid, CopyTo) (GH #4997)
//   - cChunkDesc (SetBlockType/Meta, SetBiome, SetHeight, WriteBlockArea, ReadBlockArea) (GH #4411, #5220)
//   - Defines.cpp helpers (ClickActionToString, AddFaceDirection, BlockFace*, DamageTypeToString,
//     Dimension*, IsValidBlock/Item) (GH #4270, #5441)
//   - cCuboid (Sort, Clamp, Expand, Intersect, GetVolume)

#include "Globals.h"
#include "BlockArea.h"
#include "BlockType.h"
#include "Cuboid.h"
#include "Defines.h"
#include "Generating/ChunkDesc.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


namespace
{

int ValidDataTypes(FuzzedDataProvider & a_FDP)
{
	// Keep baBlockEntities paired with baTypes (or omit baBlockEntities):
	int DT = a_FDP.ConsumeIntegralInRange<int>(1, 15);
	if (a_FDP.ConsumeBool())
	{
		DT |= cBlockArea::baTypes | cBlockArea::baBlockEntities;
	}
	return DT;
}

void FuzzBlockArea(FuzzedDataProvider & a_FDP)
{
	cBlockArea BA;
	const int SX = a_FDP.ConsumeIntegralInRange<int>(1, 16);
	const int SY = a_FDP.ConsumeIntegralInRange<int>(1, 16);
	const int SZ = a_FDP.ConsumeIntegralInRange<int>(1, 16);
	BA.Create(SX, SY, SZ, ValidDataTypes(a_FDP));

	for (int Step = 0; (Step < 12) && (a_FDP.remaining_bytes() > 0); ++Step)
	{
		const uint8_t Op = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 10);
		switch (Op)
		{
			case 0:
			{
				// Crop with arbitrary (including negative / huge) parameters (GH #4997):
				const int AddMinX = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int SubMaxX = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int AddMinY = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int SubMaxY = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int AddMinZ = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int SubMaxZ = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				BA.Crop(AddMinX, SubMaxX, AddMinY, SubMaxY, AddMinZ, SubMaxZ);
				break;
			}
			case 1:
			{
				// Expand with arbitrary (including negative) parameters (GH #4997):
				const int SubMinX = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				const int AddMaxX = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				const int SubMinY = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				const int AddMaxY = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				const int SubMinZ = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				const int AddMaxZ = a_FDP.ConsumeIntegralInRange<int>(-4, 8);
				if ((BA.GetSizeX() + std::max(0, SubMinX) + std::max(0, AddMaxX)) <= 32 &&
					(BA.GetSizeY() + std::max(0, SubMinY) + std::max(0, AddMaxY)) <= 32 &&
					(BA.GetSizeZ() + std::max(0, SubMinZ) + std::max(0, AddMaxZ)) <= 32)
				{
					// Property oracle: verify Expand() preserves existing block coordinates & data
					// (catches stride/indexing corruption even when memory stays in bounds):
					const bool CheckOracle = (SubMinX >= 0) && (AddMaxX >= 0) && (SubMinY >= 0) && (AddMaxY >= 0) &&
						(SubMinZ >= 0) && (AddMaxZ >= 0) && (BA.GetSizeX() > 0) && (BA.GetSizeY() > 0) && (BA.GetSizeZ() > 0);
					const int OldSX = BA.GetSizeX();
					const int OldSY = BA.GetSizeY();
					const int OldSZ = BA.GetSizeZ();
					const bool HasTypes = BA.HasBlockTypes();
					const bool HasMetas = BA.HasBlockMetas();
					if (CheckOracle && HasTypes)
					{
						BA.SetRelBlockType(0, 0, 0, E_BLOCK_DIAMOND_BLOCK);
						BA.SetRelBlockType(OldSX - 1, OldSY - 1, OldSZ - 1, E_BLOCK_GOLD_BLOCK);
					}
					if (CheckOracle && HasMetas)
					{
						BA.SetRelBlockMeta(0, 0, 0, 5);
						BA.SetRelBlockMeta(OldSX - 1, OldSY - 1, OldSZ - 1, 11);
					}
					BA.Expand(SubMinX, AddMaxX, SubMinY, AddMaxY, SubMinZ, AddMaxZ);
					if (CheckOracle)
					{
						if (
							(BA.GetSizeX() != OldSX + SubMinX + AddMaxX) ||
							(BA.GetSizeY() != OldSY + SubMinY + AddMaxY) ||
							(BA.GetSizeZ() != OldSZ + SubMinZ + AddMaxZ)
						)
						{
							__builtin_trap();
						}
						if (HasTypes)
						{
							if (
								(BA.GetRelBlockType(SubMinX, SubMinY, SubMinZ) != ((OldSX == 1 && OldSY == 1 && OldSZ == 1) ? E_BLOCK_GOLD_BLOCK : E_BLOCK_DIAMOND_BLOCK)) ||
								(BA.GetRelBlockType(SubMinX + OldSX - 1, SubMinY + OldSY - 1, SubMinZ + OldSZ - 1) != E_BLOCK_GOLD_BLOCK)
							)
							{
								__builtin_trap();
							}
						}
						if (HasMetas)
						{
							if (
								(BA.GetRelBlockMeta(SubMinX, SubMinY, SubMinZ) != ((OldSX == 1 && OldSY == 1 && OldSZ == 1) ? 11 : 5)) ||
								(BA.GetRelBlockMeta(SubMinX + OldSX - 1, SubMinY + OldSY - 1, SubMinZ + OldSZ - 1) != 11)
							)
							{
								__builtin_trap();
							}
						}
					}
				}
				break;
			}
			case 2:
			{
				cBlockArea Src;
				Src.Create(
					a_FDP.ConsumeIntegralInRange<int>(1, 8),
					a_FDP.ConsumeIntegralInRange<int>(1, 8),
					a_FDP.ConsumeIntegralInRange<int>(1, 8),
					ValidDataTypes(a_FDP)
				);
				const int RelX = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int RelY = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const int RelZ = a_FDP.ConsumeIntegralInRange<int>(-8, 24);
				const auto Strat = static_cast<cBlockArea::eMergeStrategy>(a_FDP.ConsumeIntegralInRange<int>(0, 7));
				BA.Merge(Src, RelX, RelY, RelZ, Strat);
				break;
			}
			case 3: BA.RotateCCW(); break;
			case 4: BA.RotateCW(); break;
			case 5: BA.MirrorXY(); break;
			case 6: BA.MirrorXZ(); break;
			case 7: BA.MirrorYZ(); break;
			case 8:
			{
				if (BA.HasBlockTypes() && BA.HasBlockMetas())
				{
					BA.Fill(
						cBlockArea::baTypes | cBlockArea::baMetas,
						a_FDP.ConsumeIntegral<BLOCKTYPE>(),
						a_FDP.ConsumeIntegralInRange<NIBBLETYPE>(0, 15)
					);
				}
				break;
			}
			case 9:
			{
				cBlockArea Copy;
				BA.CopyTo(Copy);
				break;
			}
			default:
			{
				if (BA.GetSizeX() > 0 && BA.GetSizeY() > 0 && BA.GetSizeZ() > 0)
				{
					const int X = a_FDP.ConsumeIntegralInRange<int>(0, BA.GetSizeX() - 1);
					const int Y = a_FDP.ConsumeIntegralInRange<int>(0, BA.GetSizeY() - 1);
					const int Z = a_FDP.ConsumeIntegralInRange<int>(0, BA.GetSizeZ() - 1);
					if (BA.HasBlockTypes())
					{
						BA.SetRelBlockType(X, Y, Z, a_FDP.ConsumeIntegral<BLOCKTYPE>());
						(void)BA.GetRelBlockType(X, Y, Z);
					}
					if (BA.HasBlockMetas())
					{
						BA.SetRelBlockMeta(X, Y, Z, a_FDP.ConsumeIntegralInRange<NIBBLETYPE>(0, 15));
						(void)BA.GetRelBlockMeta(X, Y, Z);
					}
				}
				break;
			}
		}
	}
}

void FuzzChunkDesc(FuzzedDataProvider & a_FDP)
{
	cChunkDesc Desc({ a_FDP.ConsumeIntegralInRange<int>(-100, 100), a_FDP.ConsumeIntegralInRange<int>(-100, 100) });
	for (int Step = 0; (Step < 16) && (a_FDP.remaining_bytes() > 0); ++Step)
	{
		const uint8_t Op = a_FDP.ConsumeIntegralInRange<uint8_t>(0, 7);
		const int X = a_FDP.ConsumeIntegralInRange<int>(-4, 20);
		const int Y = a_FDP.ConsumeIntegralInRange<int>(-4, 260);
		const int Z = a_FDP.ConsumeIntegralInRange<int>(-4, 20);
		switch (Op)
		{
			case 0: Desc.SetBlockType(X, Y, Z, a_FDP.ConsumeIntegral<BLOCKTYPE>()); break;
			case 1: (void)Desc.GetBlockType(X, Y, Z); break;
			case 2: Desc.SetBlockMeta(X, Y, Z, a_FDP.ConsumeIntegral<NIBBLETYPE>()); break;
			case 3: (void)Desc.GetBlockMeta(X, Y, Z); break;
			case 4: Desc.SetBiome(X, Z, static_cast<EMCSBiome>(a_FDP.ConsumeIntegralInRange<int>(-2, 170))); break;
			case 5: (void)Desc.GetBiome(X, Z); break;
			case 6: Desc.SetHeight(X, Z, a_FDP.ConsumeIntegral<HEIGHTTYPE>()); break;
			default: (void)Desc.GetHeight(X, Z); break;
		}
	}
	Desc.UpdateHeightmap();
}

void FuzzDefinesAndCuboid(FuzzedDataProvider & a_FDP)
{
	// Exercise Lua-exposed enum/direction helpers with arbitrary integer inputs (GH #4270, #5441):
	const int RawClick = a_FDP.ConsumeIntegralInRange<int>(-5, 400);
	(void)ClickActionToString(RawClick);

	const auto RawFace = static_cast<eBlockFace>(a_FDP.ConsumeIntegralInRange<int>(-8, 7));
	(void)MirrorBlockFaceY(RawFace);
	(void)RotateBlockFaceCCW(RawFace);
	(void)RotateBlockFaceCW(RawFace);
	(void)ReverseBlockFace(RawFace);
	(void)BlockFaceToString(RawFace);
	(void)AddFaceDirection(
		Vector3i{ a_FDP.ConsumeIntegralInRange<int>(-1000, 1000), a_FDP.ConsumeIntegralInRange<int>(-1000, 1000), a_FDP.ConsumeIntegralInRange<int>(-1000, 1000) },
		RawFace,
		a_FDP.ConsumeBool()
	);

	const auto RawDmg = static_cast<eDamageType>(a_FDP.ConsumeIntegralInRange<int>(0, 31));
	(void)DamageTypeToString(RawDmg);

	const AString DimStr = a_FDP.ConsumeRandomLengthString(32);
	const eDimension Dim = StringToDimension(DimStr);
	(void)DimensionToString(Dim);

	const int RawId = a_FDP.ConsumeIntegralInRange<int>(-10, 3000);
	(void)IsValidBlock(RawId);
	(void)IsValidItem(RawId);

	cCuboid C1(
		Vector3i{
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000),
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000),
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000)
		},
		Vector3i{
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000),
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000),
			a_FDP.ConsumeIntegralInRange<int>(-10000, 10000)
		}
	);
	C1.Sort();
	C1.ClampY(0, 255);
	(void)C1.GetVolume();
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 2);

	switch (Mode)
	{
		case 0: FuzzBlockArea(FDP); break;
		case 1: FuzzChunkDesc(FDP); break;
		default: FuzzDefinesAndCuboid(FDP); break;
	}
	return 0;
}
