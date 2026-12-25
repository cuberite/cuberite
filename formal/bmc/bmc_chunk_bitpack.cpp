// Bounded Model Checking harness (ESBMC / CBMC) for ChunkDataSerializer seamless 64-bit bit-packing.
// Directly verifies FormalKernels::PackChunkSectionStep & UnpackChunkSectionEntry across
// word-straddling boundaries for all valid Minecraft BitsPerEntry values (4..14).

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "../../src/FormalKernels.h"

extern "C"
{
	unsigned char __VERIFIER_nondet_uchar();
	unsigned int __VERIFIER_nondet_uint();
	void __VERIFIER_assume(int);
}

int main()
{
	const uint8_t BitsPerEntry = __VERIFIER_nondet_uchar();
	__VERIFIER_assume((BitsPerEntry >= 4U) && (BitsPerEntry <= 14U));

	// 1. Verify exact 4096-entry long array sizing (4096 is divisible by 64, so no trailing partial word):
	const size_t LongCount = FormalKernels::ChunkSectionLongCount(BitsPerEntry);
	assert((LongCount * 64U) == (4096U * static_cast<size_t>(BitsPerEntry)));
	assert((LongCount >= 256U) && (LongCount <= 896U));

	// 2. Pack a bounded window of 16 nondeterministic entries across multiple 64-bit word boundaries
	//    and prove exact round-trip recovery via UnpackChunkSectionEntry with zero shift UB:
	static constexpr size_t SampleCount = 16;
	const uint32_t Mask = (1U << BitsPerEntry) - 1U;
	uint32_t Inputs[SampleCount];
	uint64_t Words[4] = {};
	uint64_t Buffer = 0;
	unsigned char BitIndex = 0;
	size_t WordPos = 0;

	for (size_t i = 0; i < SampleCount; ++i)
	{
		Inputs[i] = __VERIFIER_nondet_uint() & Mask;
		uint64_t Flushed = 0;
		if (FormalKernels::PackChunkSectionStep(Inputs[i], BitsPerEntry, Buffer, BitIndex, Flushed))
		{
			assert(WordPos < 4U);
			Words[WordPos++] = Flushed;
		}
		assert(BitIndex < 64U);
	}
	if (BitIndex > 0U)
	{
		assert(WordPos < 4U);
		Words[WordPos++] = Buffer;
	}

	for (size_t i = 0; i < SampleCount; ++i)
	{
		const uint32_t Unpacked = FormalKernels::UnpackChunkSectionEntry(Words, WordPos, i, BitsPerEntry);
		assert(Unpacked == Inputs[i]);
	}

	return 0;
}
