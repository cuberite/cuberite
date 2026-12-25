#include "Globals.h"
#include "PalettedBlockArea.h"
#include "FormalKernels.h"





PalettedBlockArea::PalettedBlockArea()
{
	// Nothing needed yet
}





PalettedBlockArea PalettedBlockArea::createFilled(Vector3i aSize, const AString & aBlockTypeName, const BlockState & aBlockState)
{
	ASSERT(aSize.x > 0);
	ASSERT(aSize.y > 0);
	ASSERT(aSize.z > 0);
	if ((aSize.x <= 0) || (aSize.y <= 0) || (aSize.z <= 0))
	{
		throw std::invalid_argument("PalettedBlockArea size must be positive");
	}

	size_t numBlocks = 0;
	if (!FormalKernels::CheckBlockAreaDimensions(aSize.x, aSize.y, aSize.z, numBlocks))
	{
		// Enforce the same 64M block volume cap as cBlockArea to prevent OOM and integer overflow
		throw std::runtime_error("Size is too large");
	}

	PalettedBlockArea res;
	res.mSize = aSize;
	res.mBlocks.resize(numBlocks);
	res.fill(aBlockTypeName, aBlockState);
	return res;
}





cCuboid PalettedBlockArea::whole() const
{
	return cCuboid(Vector3i(), mSize);
}





void PalettedBlockArea::setBlock(Vector3i aPos, const AString & aBlockTypeName, const BlockState & aBlockState)
{
	setBlock(aPos, paletteIndex(aBlockTypeName, aBlockState));
}





void PalettedBlockArea::setBlock(Vector3i aPos, UInt32 aPaletteIndex)
{
	ASSERT(isPositionValid(aPos));
	ASSERT(aPaletteIndex < mPalette.count());

	auto idx = positionToIndex(aPos);
	mBlocks[idx] = aPaletteIndex;
}





UInt32 PalettedBlockArea::paletteIndex(const AString & aBlockTypeName, const BlockState & aBlockState)
{
	return mPalette.index(aBlockTypeName, aBlockState);
}





std::pair<UInt32, bool> PalettedBlockArea::maybePaletteIndex(const AString & aBlockTypeName, const BlockState & aBlockState) const
{
	return mPalette.maybeIndex(aBlockTypeName, aBlockState);
}





UInt32 PalettedBlockArea::blockPaletteIndex(Vector3i aPos) const
{
	auto idx = positionToIndex(aPos);
	return mBlocks[idx];
}





const std::pair<AString, BlockState> & PalettedBlockArea::block(Vector3i aPos) const
{
	return paletteEntry(blockPaletteIndex(aPos));
}





const std::pair<AString, BlockState> & PalettedBlockArea::paletteEntry(UInt32 aPaletteIndex) const
{
	return mPalette.entry(aPaletteIndex);
}





bool PalettedBlockArea::isPositionValid(Vector3i aPos) const
{
	return (
		(aPos.x >= 0) && (aPos.y >= 0) && (aPos.z >= 0) &&              // Non-negative coords
		(aPos.x < mSize.x) && (aPos.y < mSize.y) && (aPos.z < mSize.z)  // Fit into size
	);
}





void PalettedBlockArea::fill(const AString & aBlockTypeName, const BlockState & aBlockState)
{
	BlockTypePalette btp;
	auto idx = btp.index(aBlockTypeName, aBlockState);
	std::swap(mPalette, btp);
	std::fill(mBlocks.begin(), mBlocks.end(), idx);
}





void PalettedBlockArea::paste(const PalettedBlockArea & aSrc, const cCuboid & aSrcCuboid, Vector3i aDstOrigin)
{
	// Clamp the src cuboid to src's valid [0, aSrc.mSize) range:
	cCuboid srcCuboid(aSrcCuboid);
	srcCuboid.Sort();
	srcCuboid.Clamp(aSrc.whole());
	Vector3i dstOrigin(aDstOrigin);

	// If any aDstOrigin coord is lower than 0, adjust the coord and src cuboid start:
	if (dstOrigin.x < 0)
	{
		Int64 newP1 = static_cast<Int64>(srcCuboid.p1.x) - static_cast<Int64>(dstOrigin.x);
		if (newP1 >= srcCuboid.p2.x)
		{
			return;
		}
		srcCuboid.p1.x = static_cast<int>(newP1);
		dstOrigin.x = 0;
	}
	if (dstOrigin.y < 0)
	{
		Int64 newP1 = static_cast<Int64>(srcCuboid.p1.y) - static_cast<Int64>(dstOrigin.y);
		if (newP1 >= srcCuboid.p2.y)
		{
			return;
		}
		srcCuboid.p1.y = static_cast<int>(newP1);
		dstOrigin.y = 0;
	}
	if (dstOrigin.z < 0)
	{
		Int64 newP1 = static_cast<Int64>(srcCuboid.p1.z) - static_cast<Int64>(dstOrigin.z);
		if (newP1 >= srcCuboid.p2.z)
		{
			return;
		}
		srcCuboid.p1.z = static_cast<int>(newP1);
		dstOrigin.z = 0;
	}

	// If dstOrigin is outside our bounds, nothing overlaps:
	if ((dstOrigin.x >= mSize.x) || (dstOrigin.y >= mSize.y) || (dstOrigin.z >= mSize.z))
	{
		return;
	}

	// Clamp srcCuboid end so dstOrigin + (p2 - p1) <= mSize (use Int64 to avoid signed overflow):
	srcCuboid.p2.x = static_cast<int>(std::min<Int64>(srcCuboid.p2.x, static_cast<Int64>(srcCuboid.p1.x) + (static_cast<Int64>(mSize.x) - dstOrigin.x)));
	srcCuboid.p2.y = static_cast<int>(std::min<Int64>(srcCuboid.p2.y, static_cast<Int64>(srcCuboid.p1.y) + (static_cast<Int64>(mSize.y) - dstOrigin.y)));
	srcCuboid.p2.z = static_cast<int>(std::min<Int64>(srcCuboid.p2.z, static_cast<Int64>(srcCuboid.p1.z) + (static_cast<Int64>(mSize.z) - dstOrigin.z)));

	if ((srcCuboid.p1.x >= srcCuboid.p2.x) || (srcCuboid.p1.y >= srcCuboid.p2.y) || (srcCuboid.p1.z >= srcCuboid.p2.z))
	{
		return;
	}

	// Create a transform map from aSrc's palette to our palette:
	auto paletteTransform = mPalette.createTransformMapAddMissing(aSrc.mPalette);

	// Copy the data:
	const size_t srcStrideZ = static_cast<size_t>(aSrc.size().x);
	const size_t srcStrideY = srcStrideZ * static_cast<size_t>(aSrc.size().z);
	const size_t dstStrideZ = static_cast<size_t>(mSize.x);
	const size_t dstStrideY = dstStrideZ * static_cast<size_t>(mSize.z);
	const size_t minX = static_cast<size_t>(srcCuboid.p1.x);
	const size_t maxX = static_cast<size_t>(srcCuboid.p2.x);
	const size_t minY = static_cast<size_t>(srcCuboid.p1.y);
	const size_t maxY = static_cast<size_t>(srcCuboid.p2.y);
	const size_t minZ = static_cast<size_t>(srcCuboid.p1.z);
	const size_t maxZ = static_cast<size_t>(srcCuboid.p2.z);
	const size_t dstX = static_cast<size_t>(dstOrigin.x);
	const size_t dstY = static_cast<size_t>(dstOrigin.y);
	const size_t dstZ = static_cast<size_t>(dstOrigin.z);
	for (size_t y = minY; y < maxY; ++y)
	{
		const size_t srcOfsY = y * srcStrideY;
		const size_t dstOfsY = (y - minY + dstY) * dstStrideY;
		for (size_t z = minZ; z < maxZ; ++z)
		{
			size_t srcOfs = srcOfsY + z * srcStrideZ + minX;
			size_t dstOfs = dstOfsY + (z - minZ + dstZ) * dstStrideZ + dstX;
			for (size_t x = minX; x < maxX; ++x)
			{
				mBlocks[dstOfs] = paletteTransform[aSrc.mBlocks[srcOfs]];
				srcOfs += 1;
				dstOfs += 1;
			}
		}
	}
}





void PalettedBlockArea::crop(const cCuboid & aArea)
{
	cCuboid area(aArea);
	area.Sort();
	area.Clamp(whole());

	if ((area.p1.x >= area.p2.x) || (area.p1.y >= area.p2.y) || (area.p1.z >= area.p2.z))
	{
		mSize = Vector3i(0, 0, 0);
		mBlocks.clear();
		return;
	}

	// Copy the data in-place (dstOfs <= srcOfs holds because dst strides <= src strides and minX, minY, minZ >= 0):
	const size_t srcStrideZ = static_cast<size_t>(size().x);
	const size_t srcStrideY = srcStrideZ * static_cast<size_t>(size().z);
	const size_t newSizeX = static_cast<size_t>(area.DifX());
	const size_t newSizeY = static_cast<size_t>(area.DifY());
	const size_t newSizeZ = static_cast<size_t>(area.DifZ());
	const size_t dstStrideZ = newSizeX;
	const size_t dstStrideY = newSizeX * newSizeZ;
	const size_t minX = static_cast<size_t>(area.p1.x);
	const size_t maxX = static_cast<size_t>(area.p2.x);
	const size_t minY = static_cast<size_t>(area.p1.y);
	const size_t maxY = static_cast<size_t>(area.p2.y);
	const size_t minZ = static_cast<size_t>(area.p1.z);
	const size_t maxZ = static_cast<size_t>(area.p2.z);
	for (size_t y = minY; y < maxY; ++y)
	{
		const size_t srcOfsY = y * srcStrideY;
		const size_t dstOfsY = (y - minY) * dstStrideY;
		for (size_t z = minZ; z < maxZ; ++z)
		{
			size_t srcOfs = srcOfsY + z * srcStrideZ + minX;
			size_t dstOfs = dstOfsY + (z - minZ) * dstStrideZ;
			for (size_t x = minX; x < maxX; ++x)
			{
				mBlocks[dstOfs] = mBlocks[srcOfs];
				srcOfs += 1;
				dstOfs += 1;
			}
		}
	}

	mSize = Vector3i(static_cast<int>(newSizeX), static_cast<int>(newSizeY), static_cast<int>(newSizeZ));
	mBlocks.resize(dstStrideY * newSizeY);
}





size_t PalettedBlockArea::positionToIndex(Vector3i aPos) const
{
	ASSERT(isPositionValid(aPos));
	const size_t x = static_cast<size_t>(aPos.x);
	const size_t y = static_cast<size_t>(aPos.y);
	const size_t z = static_cast<size_t>(aPos.z);
	const size_t sizeX = static_cast<size_t>(mSize.x);
	const size_t sizeZ = static_cast<size_t>(mSize.z);
	return x + (z * sizeX) + (y * sizeX * sizeZ);
}
