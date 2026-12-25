// Bounded Model Checking harness (ESBMC / CBMC) for Cuberite VarInt32 & VarInt64 kernels
// Directly verifies FormalKernels::EncodeVarInt32/DecodeVarInt32 and EncodeVarInt64/DecodeVarInt64.

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "../../src/FormalKernels.h"

extern "C"
{
	unsigned char __VERIFIER_nondet_uchar();
	unsigned int __VERIFIER_nondet_uint();
	unsigned long long __VERIFIER_nondet_ulonglong();
}

int main()
{
	// 1. Prove EncodeVarInt32 -> DecodeVarInt32 exact round-trip for ALL 32-bit values:
	const uint32_t Orig32 = __VERIFIER_nondet_uint();
	uint8_t Buf32[5] = {};
	const size_t Written32 = FormalKernels::EncodeVarInt32(Orig32, Buf32);
	assert((Written32 >= 1U) && (Written32 <= 5U));
	uint32_t Decoded32 = 0;
	size_t Consumed32 = 0;
	const bool Ok32 = FormalKernels::DecodeVarInt32(Buf32, Written32, Decoded32, Consumed32);
	assert(Ok32);
	assert(Decoded32 == Orig32);
	assert(Consumed32 == Written32);

	// 2. Prove arbitrary 6-byte wire stream NEVER triggers shift UB or reads > 5 bytes:
	uint8_t Wire32[6];
	for (size_t i = 0; i < 6U; ++i)
	{
		Wire32[i] = __VERIFIER_nondet_uchar();
	}
	uint32_t Out32 = 0;
	size_t C32 = 0;
	if (FormalKernels::DecodeVarInt32(Wire32, 6U, Out32, C32))
	{
		assert((C32 >= 1U) && (C32 <= 5U));
	}
	if (
		((Wire32[0] & 0x80U) != 0U) && ((Wire32[1] & 0x80U) != 0U) &&
		((Wire32[2] & 0x80U) != 0U) && ((Wire32[3] & 0x80U) != 0U) &&
		((Wire32[4] & 0x80U) != 0U)
	)
	{
		assert(!FormalKernels::DecodeVarInt32(Wire32, 6U, Out32, C32));
	}

	// 3. Prove EncodeVarInt64 -> DecodeVarInt64 exact round-trip for ALL 64-bit values:
	const uint64_t Orig64 = __VERIFIER_nondet_ulonglong();
	uint8_t Buf64[10] = {};
	const size_t Written64 = FormalKernels::EncodeVarInt64(Orig64, Buf64);
	assert((Written64 >= 1U) && (Written64 <= 10U));
	uint64_t Decoded64 = 0;
	size_t Consumed64 = 0;
	const bool Ok64 = FormalKernels::DecodeVarInt64(Buf64, Written64, Decoded64, Consumed64);
	assert(Ok64);
	assert(Decoded64 == Orig64);
	assert(Consumed64 == Written64);

	// 4. Prove arbitrary 11-byte wire stream NEVER triggers shift UB or reads > 10 bytes:
	uint8_t Wire64[11];
	for (size_t i = 0; i < 11U; ++i)
	{
		Wire64[i] = __VERIFIER_nondet_uchar();
	}
	uint64_t Out64 = 0;
	size_t C64 = 0;
	if (FormalKernels::DecodeVarInt64(Wire64, 11U, Out64, C64))
	{
		assert((C64 >= 1U) && (C64 <= 10U));
	}
	return 0;
}
