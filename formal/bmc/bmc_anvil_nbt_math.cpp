// Bounded Model Checking harness (ESBMC / CBMC) for cWSSAnvil & cFastNBT arithmetic bounds.
// Directly #includes ../../src/FormalKernels.h so verification checks the exact production kernels.

#include "../../src/FormalKernels.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>

extern "C" {
	int __VERIFIER_nondet_int();
	uint32_t __VERIFIER_nondet_uint();
	size_t __VERIFIER_nondet_ulong();
	void __VERIFIER_assume(int);
}

int main()
{
	// 1. WSSAnvil local chunk coordinate modulo arithmetic:
	//    Verify ComputeAnvilLocalIndex is ALWAYS in [0, 1023] for ALL 32-bit signed ChunkX/ChunkZ (incl. INT_MIN)!
	int chunkX = __VERIFIER_nondet_int();
	int chunkZ = __VERIFIER_nondet_int();
	int headerIdx = FormalKernels::ComputeAnvilLocalIndex(chunkX, chunkZ);
	assert(headerIdx >= 0 && headerIdx < 1024);

	// 2. WSSAnvil header decode & seek offset arithmetic:
	uint32_t chunkLocation = __VERIFIER_nondet_uint();
	uint32_t chunkOffset = chunkLocation >> 8;
	uint32_t sectorCount = chunkLocation & 0xFFU;
	if ((chunkOffset >= 2) && (sectorCount > 0))
	{
		int64_t seekOffset = static_cast<int64_t>(chunkOffset) * 4096LL;
		assert(seekOffset >= 8192LL);
		assert(seekOffset <= static_cast<int64_t>(0x00FFFFFFULL) * 4096LL);

		uint32_t chunkSize = __VERIFIER_nondet_uint();
		static constexpr uint32_t MaxAnvilChunkSize = 16U * 1024U * 1024U;
		uint64_t maxSectorPayload = static_cast<uint64_t>(sectorCount) * 4096ULL - 4ULL;
		assert(maxSectorPayload >= 4092ULL);
		if ((chunkSize >= 1) && (chunkSize <= MaxAnvilChunkSize) && (chunkSize <= maxSectorPayload))
		{
			uint32_t payloadSize = chunkSize - 1;
			assert(payloadSize < MaxAnvilChunkSize);
			assert(payloadSize <= maxSectorPayload - 1);
		}
	}

	// 3. WSSAnvil SaveChunk sector count computation over ALL size_t values (including SIZE_MAX!):
	//    No pre-assumption on dataSize: ComputeAnvilSaveSectors itself must reject sizes that would wrap or exceed 255 sectors!
	size_t dataSize = __VERIFIER_nondet_ulong();
	size_t saveSectors = 0;
	if (FormalKernels::ComputeAnvilSaveSectors(dataSize, saveSectors))
	{
		assert(saveSectors >= 1 && saveSectors <= 255);
		assert(dataSize <= FormalKernels::MCA_MAX_SAVE_DATA_SIZE);
		assert(saveSectors * 4096U >= dataSize + FormalKernels::MCA_CHUNK_HEADER_LENGTH);
	}
	else
	{
		assert(dataSize > FormalKernels::MCA_MAX_SAVE_DATA_SIZE);
	}

	// 4. FastNBT tag array length & byte-offset bounds check (real Cuberite TAG_ByteArray=1 and TAG_IntArray=4):
	size_t bufSize = __VERIFIER_nondet_ulong();
	size_t pos = __VERIFIER_nondet_ulong();
	int32_t rawCount = __VERIFIER_nondet_int();
	size_t elemSize = (__VERIFIER_nondet_int() & 1) ? 4U : 1U;  // TAG_IntArray (4) or TAG_ByteArray (1)
	size_t byteLen = 0;
	if (FormalKernels::CheckNbtArrayBounds(pos, bufSize, rawCount, elemSize, byteLen))
	{
		assert(pos <= bufSize);
		assert(rawCount >= 0);
		assert(byteLen <= bufSize - pos);
		assert(pos + byteLen <= bufSize);
		assert(pos + byteLen >= pos);
	}

	return 0;
}
