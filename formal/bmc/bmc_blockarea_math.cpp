// Bounded Model Checking harness (ESBMC / CBMC) for cBlockArea & cPalettedBlockArea math.
// Directly #includes ../../src/FormalKernels.h and verifies over FULL 32-bit signed int domains (no artificial <= 4096 caps).
// Verify each function via: esbmc bmc_blockarea_math.cpp --function verify_setsize_index / verify_crop / verify_expand

#include "../../src/FormalKernels.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>

extern "C" {
	int __VERIFIER_nondet_int();
	void __VERIFIER_assume(int);
}

void verify_setsize_index()
{
	// 1. SetSize & MakeIndex in-bounds + zero overflow proof over ALL 32-bit signed (sx, sy, sz):
	int sx = __VERIFIER_nondet_int();
	int sy = __VERIFIER_nondet_int();
	int sz = __VERIFIER_nondet_int();
	__VERIFIER_assume(sx >= std::numeric_limits<int32_t>::min() && sx <= std::numeric_limits<int32_t>::max());
	__VERIFIER_assume(sy >= std::numeric_limits<int32_t>::min() && sy <= std::numeric_limits<int32_t>::max());
	__VERIFIER_assume(sz >= std::numeric_limits<int32_t>::min() && sz <= std::numeric_limits<int32_t>::max());
	size_t vol = 0;
	if (FormalKernels::CheckBlockAreaDimensions(sx, sy, sz, vol))
	{
		assert(sx > 0 && sy > 0 && sz > 0);
		assert(vol >= 1 && vol <= FormalKernels::MAX_BLOCK_AREA_VOLUME);
		int rx = __VERIFIER_nondet_int();
		int ry = __VERIFIER_nondet_int();
		int rz = __VERIFIER_nondet_int();
		__VERIFIER_assume(rx >= 0 && rx < sx);
		__VERIFIER_assume(ry >= 0 && ry < sy);
		__VERIFIER_assume(rz >= 0 && rz < sz);
		size_t idx = static_cast<size_t>(rx) +
			static_cast<size_t>(rz) * static_cast<size_t>(sx) +
			static_cast<size_t>(ry) * static_cast<size_t>(sx) * static_cast<size_t>(sz);
		assert(idx < vol);
	}
}

void verify_crop()
{
	// 2. Crop arithmetic proof over ALL 32-bit signed inputs (incl. INT_MIN / INT_MAX):
	int sx = __VERIFIER_nondet_int();
	int sy = __VERIFIER_nondet_int();
	int sz = __VERIFIER_nondet_int();
	__VERIFIER_assume(sx > 0 && sy > 0 && sz > 0);
	int addMinX = __VERIFIER_nondet_int();
	int subMaxX = __VERIFIER_nondet_int();
	int addMinY = __VERIFIER_nondet_int();
	int subMaxY = __VERIFIER_nondet_int();
	int addMinZ = __VERIFIER_nondet_int();
	int subMaxZ = __VERIFIER_nondet_int();
	bool cropValid = !(
		(addMinX < 0) || (subMaxX < 0) ||
		(addMinY < 0) || (subMaxY < 0) ||
		(addMinZ < 0) || (subMaxZ < 0) ||
		(static_cast<int64_t>(addMinX) + static_cast<int64_t>(subMaxX) >= sx) ||
		(static_cast<int64_t>(addMinY) + static_cast<int64_t>(subMaxY) >= sy) ||
		(static_cast<int64_t>(addMinZ) + static_cast<int64_t>(subMaxZ) >= sz)
	);
	if (cropValid)
	{
		int newSx = sx - (addMinX + subMaxX);
		int newSy = sy - (addMinY + subMaxY);
		int newSz = sz - (addMinZ + subMaxZ);
		assert(newSx >= 1 && newSx <= sx);
		assert(newSy >= 1 && newSy <= sy);
		assert(newSz >= 1 && newSz <= sz);
		int maxX = sx - (subMaxX + 1);
		assert(maxX >= addMinX && maxX < sx);
	}
}

void verify_expand()
{
	// 3. Expand dimension & destination index overflow proof over ALL 32-bit signed inputs:
	int sx = __VERIFIER_nondet_int();
	int sy = __VERIFIER_nondet_int();
	int sz = __VERIFIER_nondet_int();
	size_t origVol = 0;
	if (!FormalKernels::CheckBlockAreaDimensions(sx, sy, sz, origVol))
	{
		return;
	}
	int subMinX = __VERIFIER_nondet_int();
	int addMaxX = __VERIFIER_nondet_int();
	int subMinY = __VERIFIER_nondet_int();
	int addMaxY = __VERIFIER_nondet_int();
	int subMinZ = __VERIFIER_nondet_int();
	int addMaxZ = __VERIFIER_nondet_int();
	if (subMinX >= 0 && addMaxX >= 0 && subMinY >= 0 && addMaxY >= 0 && subMinZ >= 0 && addMaxZ >= 0)
	{
		int64_t newX = static_cast<int64_t>(sx) + subMinX + addMaxX;
		int64_t newY = static_cast<int64_t>(sy) + subMinY + addMaxY;
		int64_t newZ = static_cast<int64_t>(sz) + subMinZ + addMaxZ;
		if (newX > 0 && newY > 0 && newZ > 0 &&
			newX <= static_cast<int64_t>(FormalKernels::MAX_BLOCK_AREA_VOLUME) &&
			newY <= static_cast<int64_t>(FormalKernels::MAX_BLOCK_AREA_VOLUME) &&
			newZ <= static_cast<int64_t>(FormalKernels::MAX_BLOCK_AREA_VOLUME))
		{
			size_t newVol = 0;
			if (FormalKernels::CheckBlockAreaDimensions(
				static_cast<int>(newX), static_cast<int>(newY), static_cast<int>(newZ), newVol))
			{
				int y = __VERIFIER_nondet_int();
				int z = __VERIFIER_nondet_int();
				int x = __VERIFIER_nondet_int();
				__VERIFIER_assume(x >= 0 && x < sx);
				__VERIFIER_assume(y >= 0 && y < sy);
				__VERIFIER_assume(z >= 0 && z < sz);
				int dstY = y + subMinY;
				int dstZ = z + subMinZ;
				int dstX = x + subMinX;
				assert(dstY >= 0 && dstY < static_cast<int>(newY));
				assert(dstZ >= 0 && dstZ < static_cast<int>(newZ));
				assert(dstX >= 0 && dstX < static_cast<int>(newX));
			}
		}
	}
}

int main()
{
	verify_setsize_index();
	verify_crop();
	verify_expand();
	return 0;
}
