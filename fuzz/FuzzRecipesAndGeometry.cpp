// FuzzRecipesAndGeometry.cpp
// libFuzzer harness for previously un-fuzzed Cuberite parsers, registries, and geometry helpers:
//   - BlockTypePalette::loadFromString (TSV BlockTypePalette, UpgradeBlockTypePalette, blocks.json)
//   - PalettedBlockArea (createFilled, setBlock, paste, crop, palette transforms)
//   - cProbabDistrib (SetDefString, SetPoints, MapValue, Random)
//   - cBoundingBox (CalcLineIntersection, DoesIntersect, Intersect, Union, Expand, IsInside)
//   - cVoronoiMap (SetCellSize, SetJitterSize, SetOddRowOffset, GetValueAt, FindNearestSeeds)
//   - cItemGrid & cCraftingGrid (GetSlot/SetSlot/AddItem/RemoveItem/HowManyCanFit/ConsumeGrid)
//   - BlockType string parsers (StringToItem, ItemToString, ItemToFullString, BlockStringToType)
//   - cEnchantments::AddFromString / ToString

#include "Globals.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

#include "Bindings/BlockTypePalette.h"
#include "BlockType.h"
#include "BoundingBox.h"
#include "CraftingRecipes.h"
#include "Cuboid.h"
#include "Enchantments.h"
#include "FastRandom.h"
#include "Item.h"
#include "ItemGrid.h"
#include "PalettedBlockArea.h"
#include "ProbabDistrib.h"
#include "VoronoiMap.h"


namespace
{

struct ByteCursor
{
	const uint8_t * Data;
	size_t Size;
	size_t Pos = 0;

	bool Has(size_t N) const { return (Pos + N) <= Size; }

	template <typename T>
	T Read()
	{
		T Val{};
		if (Has(sizeof(T)))
		{
			std::memcpy(&Val, Data + Pos, sizeof(T));
			Pos += sizeof(T);
		}
		return Val;
	}

	AString ReadRemainingString()
	{
		if (Pos >= Size)
		{
			return {};
		}
		AString Res(reinterpret_cast<const char *>(Data + Pos), Size - Pos);
		Pos = Size;
		return Res;
	}
};

double SafeDouble(double V)
{
	return std::isfinite(V) ? V : 0.0;
}

}  // namespace


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2)
	{
		return 0;
	}

	ByteCursor C{ Data, Size, 0 };
	const uint8_t Mode = C.Read<uint8_t>() % 7;

	switch (Mode)
	{
		case 0:
		{
			// BlockTypePalette::loadFromString (TSV + JSON auto-detection)
			AString Input = C.ReadRemainingString();
			BlockTypePalette Palette;
			try
			{
				Palette.loadFromString(Input);
			}
			catch (const std::exception &)
			{
			}
			const UInt32 Count = Palette.count();
			if (Count > 0)
			{
				try
				{
					(void)Palette.entry(0);
					(void)Palette.entry(Count - 1);
					(void)Palette.entry(Count);  // expects NoSuchIndexException
				}
				catch (const std::exception &)
				{
				}
			}
			BlockTypePalette Other;
			Other.index("minecraft:stone", BlockState());
			(void)Other.createTransformMapAddMissing(Palette);
			(void)Other.createTransformMapWithFallback(Palette, 0);
			break;
		}

		case 1:
		{
			// PalettedBlockArea operations (createFilled, setBlock, paste, crop)
			int Sx = (C.Read<uint8_t>() % 8) + 1;
			int Sy = (C.Read<uint8_t>() % 8) + 1;
			int Sz = (C.Read<uint8_t>() % 8) + 1;
			int Dx = (C.Read<uint8_t>() % 8) + 1;
			int Dy = (C.Read<uint8_t>() % 8) + 1;
			int Dz = (C.Read<uint8_t>() % 8) + 1;

			try
			{
				auto AreaA = PalettedBlockArea::createFilled({ Sx, Sy, Sz }, "minecraft:air", BlockState());
				auto AreaB = PalettedBlockArea::createFilled({ Dx, Dy, Dz }, "minecraft:stone", BlockState());

				for (int i = 0; i < 8 && C.Has(4); ++i)
				{
					int X = C.Read<uint8_t>() % Sx;
					int Y = C.Read<uint8_t>() % Sy;
					int Z = C.Read<uint8_t>() % Sz;
					uint8_t Kind = C.Read<uint8_t>() % 4;
					static const char * Names[] = { "minecraft:air", "minecraft:stone", "minecraft:oak_planks", "minecraft:water" };
					AreaA.setBlock({ X, Y, Z }, Names[Kind], BlockState());
				}

				int Ox = static_cast<int>(C.Read<int8_t>());
				int Oy = static_cast<int>(C.Read<int8_t>());
				int Oz = static_cast<int>(C.Read<int8_t>());
				AreaB.paste(AreaA, Vector3i{ Ox, Oy, Oz });

				int Cx1 = static_cast<int>(C.Read<int8_t>());
				int Cy1 = static_cast<int>(C.Read<int8_t>());
				int Cz1 = static_cast<int>(C.Read<int8_t>());
				int Cx2 = static_cast<int>(C.Read<int8_t>());
				int Cy2 = static_cast<int>(C.Read<int8_t>());
				int Cz2 = static_cast<int>(C.Read<int8_t>());
				cCuboid CropBox({ Cx1, Cy1, Cz1 }, { Cx2, Cy2, Cz2 });
				CropBox.Sort();
				if (CropBox.IsSorted())
				{
					AreaB.crop(CropBox);
				}
			}
			catch (const std::exception &)
			{
			}
			break;
		}

		case 2:
		{
			// cProbabDistrib::SetDefString & Random/MapValue
			int MaxVal = static_cast<int>(C.Read<uint16_t>()) % 1024;
			int Query = static_cast<int>(C.Read<int16_t>());
			AString Def = C.ReadRemainingString();
			cProbabDistrib Distrib(MaxVal);
			if (Distrib.SetDefString(Def) && (Distrib.GetSum() > 0))
			{
				MTRand Rand;
				(void)Distrib.Random(Rand);
				int ClampedQuery = (Query < 0) ? 0 : (Query % Distrib.GetSum());
				(void)Distrib.MapValue(ClampedQuery);
			}
			break;
		}

		case 3:
		{
			// cBoundingBox geometry & line intersection
			double MinX = SafeDouble(C.Read<float>());
			double MaxX = SafeDouble(C.Read<float>());
			double MinY = SafeDouble(C.Read<float>());
			double MaxY = SafeDouble(C.Read<float>());
			double MinZ = SafeDouble(C.Read<float>());
			double MaxZ = SafeDouble(C.Read<float>());
			if (MinX > MaxX) std::swap(MinX, MaxX);
			if (MinY > MaxY) std::swap(MinY, MaxY);
			if (MinZ > MaxZ) std::swap(MinZ, MaxZ);

			cBoundingBox BoxA(MinX, MaxX, MinY, MaxY, MinZ, MaxZ);
			cBoundingBox BoxB(
				Vector3d(SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>())),
				std::abs(SafeDouble(C.Read<float>())),
				std::abs(SafeDouble(C.Read<float>()))
			);

			(void)BoxA.DoesIntersect(BoxB);
			cBoundingBox Inter(0, 0, 0, 0, 0, 0);
			(void)BoxA.Intersect(BoxB, Inter);
			(void)BoxA.Union(BoxB);
			(void)BoxA.IsInside(BoxB);

			double Coeff = 0.0;
			eBlockFace Face = BLOCK_FACE_NONE;
			Vector3d P1(SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>()));
			Vector3d P2(SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>()), SafeDouble(C.Read<float>()));
			(void)BoxA.CalcLineIntersection(P1, P2, Coeff, Face);
			break;
		}

		case 4:
		{
			// cVoronoiMap fuzzing (cell sizes, jitter, odd row offset, extreme coordinates)
			int Seed = C.Read<int32_t>();
			int CellSize = (C.Read<uint8_t>() % 64) + 2;
			int Jitter = (C.Read<uint8_t>() % CellSize) + 1;
			int OddOff = static_cast<int>(C.Read<int8_t>());

			cVoronoiMap Voronoi(Seed, CellSize, Jitter);
			Voronoi.SetOddRowOffset(OddOff);
			for (int i = 0; i < 8 && C.Has(8); ++i)
			{
				int X = C.Read<int32_t>() % 10000000;
				int Y = C.Read<int32_t>() % 10000000;
				int MinDist = 0;
				int NX = 0, NY = 0, MinDist2 = 0;
				int SX = 0, SY = 0;
				(void)Voronoi.GetValueAt(X, Y);
				(void)Voronoi.GetValueAt(X, Y, MinDist);
				(void)Voronoi.GetValueAt(X, Y, NX, NY, MinDist2);
				Voronoi.FindNearestSeeds(X, Y, NX, NY, SX, SY);
			}
			break;
		}

		case 5:
		{
			// cItemGrid & cCraftingGrid operations with edge/OOB indices
			int W = (C.Read<uint8_t>() % 9) + 1;
			int H = (C.Read<uint8_t>() % 6) + 1;
			cItemGrid Grid(W, H);
			cCraftingGrid Craft(3, 3);

			for (int i = 0; i < 16 && C.Has(6); ++i)
			{
				uint8_t Op = C.Read<uint8_t>() % 7;
				int Slot = static_cast<int>(C.Read<int8_t>());
				short Type = C.Read<int16_t>();
				char Count = C.Read<int8_t>();
				short Dmg = static_cast<short>(C.Read<int8_t>());
				cItem Item(Type, Count, Dmg);

				switch (Op)
				{
					case 0: Grid.SetSlot(Slot, Item); break;
					case 1: (void)Grid.GetSlot(Slot); break;
					case 2: Grid.EmptySlot(Slot); break;
					case 3: (void)Grid.AddItem(Item, (Count & 1) != 0, Slot); break;
					case 4: (void)Grid.HowManyCanFit(Item, (Count & 1) != 0); break;
					case 5: Craft.SetItem(Slot, Count, Item); break;
					case 6: (void)Craft.GetItem(Slot, Count); break;
				}
			}
			cCraftingGrid CraftCopy(Craft);
			Craft.ConsumeGrid(CraftCopy);
			break;
		}

		case 6:
		{
			// BlockType & Enchantments string parsers
			AString Str = C.ReadRemainingString();
			cItem Item;
			(void)StringToItem(Str, Item);
			(void)ItemToString(Item);
			(void)ItemToFullString(Item);
			(void)BlockStringToType(Str);

			cEnchantments Ench;
			Ench.AddFromString(Str);
			(void)Ench.ToString();
			break;
		}
	}

	return 0;
}
