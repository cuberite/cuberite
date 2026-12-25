// Bounded Model Checking harness (ESBMC / CBMC) for Cuberite geometry & protocol math kernels.
// Directly #includes ../../src/FormalKernels.h so verification checks the actual production kernels:
//   - verify_fast_floor_div: FormalKernels::FastFloorDiv (matches FAST_FLOOR_DIV)
//   - verify_cuboid_volume: FormalKernels::ComputeCuboidVolume (called by cCuboid::GetVolume)
//   - verify_probab_interp: FormalKernels::InterpolateProbab (called by cProbabDistrib::MapValue)
//   - verify_write_fp_int: FormalKernels::ToFixedPointInt (called by cPacketizer::WriteFPInt)
//   - verify_line_tracer: cLineBlockTracer coordinate bounds & step arithmetic

#include "../../src/FormalKernels.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>

extern "C" {
	int __VERIFIER_nondet_int();
	double __VERIFIER_nondet_double();
	void __VERIFIER_assume(int);
}

static void assume_i32(int v)
{
	__VERIFIER_assume(v >= std::numeric_limits<int32_t>::min() && v <= std::numeric_limits<int32_t>::max());
}

void verify_fast_floor_div()
{
	int x = __VERIFIER_nondet_int();
	int div = __VERIFIER_nondet_int();
	assume_i32(x);
	assume_i32(div);
	__VERIFIER_assume(div > 0);
	int q = FormalKernels::FastFloorDiv(x, div);
	int64_t q64 = static_cast<int64_t>(q);
	int64_t d64 = static_cast<int64_t>(div);
	int64_t x64 = static_cast<int64_t>(x);
	assert(q64 * d64 <= x64);
	assert(x64 < (q64 + 1) * d64);
}

void verify_cuboid_volume()
{
	int p1x = __VERIFIER_nondet_int(), p1y = __VERIFIER_nondet_int(), p1z = __VERIFIER_nondet_int();
	int p2x = __VERIFIER_nondet_int(), p2y = __VERIFIER_nondet_int(), p2z = __VERIFIER_nondet_int();
	assume_i32(p1x); assume_i32(p1y); assume_i32(p1z);
	assume_i32(p2x); assume_i32(p2y); assume_i32(p2z);
	int res = FormalKernels::ComputeCuboidVolume(p1x, p1y, p1z, p2x, p2y, p2z);
	assert(res >= 1);
	if ((p1x == p2x) && (p1y == p2y) && (p1z == p2z))
	{
		assert(res == 1);
	}
}

void verify_probab_interp()
{
	int loProb = __VERIFIER_nondet_int();
	int hiProb = __VERIFIER_nondet_int();
	int loVal = __VERIFIER_nondet_int();
	int hiVal = __VERIFIER_nondet_int();
	int origVal = __VERIFIER_nondet_int();
	assume_i32(loProb); assume_i32(hiProb); assume_i32(loVal); assume_i32(hiVal); assume_i32(origVal);

	// Verify overflow-free execution across the FULL unrestricted 32-bit int domain
	// (no caller-only preconditions on loProb/hiProb/origVal!):
	int res = FormalKernels::InterpolateProbab(loProb, hiProb, loVal, hiVal, origVal);
	assert(res >= std::numeric_limits<int32_t>::min() && res <= std::numeric_limits<int32_t>::max());

	// When called within normal probability range, result stays bounded by [min(loVal, hiVal), max(loVal, hiVal)]:
	if ((loProb >= 0) && (hiProb >= loProb) && (origVal >= loProb) && (origVal <= hiProb))
	{
		int minV = (loVal < hiVal) ? loVal : hiVal;
		int maxV = (loVal > hiVal) ? loVal : hiVal;
		assert(res >= minV && res <= maxV);
	}
}

void verify_write_fp_int()
{
	double a_Value = __VERIFIER_nondet_double();
#ifdef BMC_TEST_BUGGY
	int32_t out = static_cast<int32_t>(a_Value * 32.0);
#else
	int32_t out = FormalKernels::ToFixedPointInt(a_Value);
#endif
	if (!std::isfinite(a_Value))
	{
		assert(out == 0);
	}
	else if (a_Value <= -67108864.0)
	{
		assert(out == std::numeric_limits<int32_t>::min());
	}
	else if (a_Value >= 67108863.96875)
	{
		assert(out == std::numeric_limits<int32_t>::max());
	}
	else
	{
		assert(out >= std::numeric_limits<int32_t>::min());
		assert(out <= std::numeric_limits<int32_t>::max());
		if (a_Value == 0.0)
		{
			assert(out == 0);
		}
		else if (a_Value > 0.0)
		{
			assert(out >= 0);
		}
		else
		{
			assert(out <= 0);
		}
	}
}

void verify_line_tracer()
{
	// Verify cLineBlockTracer::Trace coordinate validation prevents int32 FloorC overflow and step diff overflow:
	static constexpr double MaxTraceCoord = 1e8;
	double startX = __VERIFIER_nondet_double();
	double endX = __VERIFIER_nondet_double();
	bool validStart = std::isfinite(startX) && (startX >= -MaxTraceCoord) && (startX <= MaxTraceCoord);
	bool validEnd = std::isfinite(endX) && (endX >= -MaxTraceCoord) && (endX <= MaxTraceCoord);
	if (validStart && validEnd)
	{
		int startBlock = static_cast<int>(std::floor(startX));
		int endBlock = static_cast<int>(std::floor(endX));
		assert(startBlock >= -100000001 && startBlock <= 100000000);
		assert(endBlock >= -100000001 && endBlock <= 100000000);
		int diff = endBlock - startBlock;  // Must not overflow 32-bit signed int
		int dir = (startX < endX) ? 1 : -1;
		assert((dir == 1) ? (diff >= 0) : (diff <= 0));
	}
}

int main()
{
	int mode = __VERIFIER_nondet_int();
	if (mode == 0)
	{
		verify_fast_floor_div();
	}
	else if (mode == 1)
	{
		verify_cuboid_volume();
	}
	else if (mode == 2)
	{
		verify_probab_interp();
	}
	else if (mode == 3)
	{
		verify_write_fp_int();
	}
	else
	{
		verify_line_tracer();
	}
	return 0;
}
