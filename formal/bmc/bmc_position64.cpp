// Bounded Model Checking harness (ESBMC / CBMC) for Minecraft 1.8-1.13 & 1.14+ Position64 kernels.
// Directly verifies FormalKernels::PackPosition64_1_8 / UnpackPosition64_1_8 and
// FormalKernels::PackPosition64_1_14 / UnpackPosition64_1_14 (used by src/ByteBuffer.cpp).

#include <cassert>
#include <cstdint>

#include "../../src/FormalKernels.h"

extern "C"
{
	int __VERIFIER_nondet_int();
	unsigned long long __VERIFIER_nondet_ulonglong();
	void __VERIFIER_assume(int);
}

int main()
{
	// 1. Exact bijection for ALL valid 26-bit X/Z and 12-bit Y coordinates in 1.8-1.13 (X:26, Y:12, Z:26):
	const int32_t X = __VERIFIER_nondet_int();
	const int32_t Y = __VERIFIER_nondet_int();
	const int32_t Z = __VERIFIER_nondet_int();
	__VERIFIER_assume((X >= FormalKernels::POS_MIN_XZ) && (X <= FormalKernels::POS_MAX_XZ));
	__VERIFIER_assume((Y >= FormalKernels::POS_MIN_Y)  && (Y <= FormalKernels::POS_MAX_Y));
	__VERIFIER_assume((Z >= FormalKernels::POS_MIN_XZ) && (Z <= FormalKernels::POS_MAX_XZ));

	const uint64_t Packed18 = FormalKernels::PackPosition64_1_8(X, Y, Z);
	int32_t OutX = 0, OutY = 0, OutZ = 0;
	FormalKernels::UnpackPosition64_1_8(Packed18, OutX, OutY, OutZ);
	assert((OutX == X) && (OutY == Y) && (OutZ == Z));

	// 2. Exact bijection for ALL valid coordinates in 1.14+ (X:26, Z:26, Y:12):
	const uint64_t Packed114 = FormalKernels::PackPosition64_1_14(X, Y, Z);
	FormalKernels::UnpackPosition64_1_14(Packed114, OutX, OutY, OutZ);
	assert((OutX == X) && (OutY == Y) && (OutZ == Z));

	// 3. Inverse bijection for ALL 64-bit wire values (no UB, outputs always in canonical range, repack is identity):
	const uint64_t Wire = __VERIFIER_nondet_ulonglong();
	FormalKernels::UnpackPosition64_1_8(Wire, OutX, OutY, OutZ);
	assert((OutX >= FormalKernels::POS_MIN_XZ) && (OutX <= FormalKernels::POS_MAX_XZ));
	assert((OutY >= FormalKernels::POS_MIN_Y)  && (OutY <= FormalKernels::POS_MAX_Y));
	assert((OutZ >= FormalKernels::POS_MIN_XZ) && (OutZ <= FormalKernels::POS_MAX_XZ));
	assert(FormalKernels::PackPosition64_1_8(OutX, OutY, OutZ) == Wire);

	FormalKernels::UnpackPosition64_1_14(Wire, OutX, OutY, OutZ);
	assert((OutX >= FormalKernels::POS_MIN_XZ) && (OutX <= FormalKernels::POS_MAX_XZ));
	assert((OutY >= FormalKernels::POS_MIN_Y)  && (OutY <= FormalKernels::POS_MAX_Y));
	assert((OutZ >= FormalKernels::POS_MIN_XZ) && (OutZ <= FormalKernels::POS_MAX_XZ));
	assert(FormalKernels::PackPosition64_1_14(OutX, OutY, OutZ) == Wire);

	return 0;
}
