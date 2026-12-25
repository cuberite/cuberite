// Bounded Model Checking harness (ESBMC / CBMC) for Minecraft compressed packet framing bounds.
// Directly verifies FormalKernels::CheckCompressedPacketBounds (used by src/Protocol/Protocol_1_8.cpp).

#include <cassert>
#include <cstdint>

#include "../../src/FormalKernels.h"

extern "C"
{
	unsigned int __VERIFIER_nondet_uint();
	void __VERIFIER_assume(int);
}

int main()
{
	const uint32_t PacketLen = __VERIFIER_nondet_uint();
	const uint32_t NumBytesRead = __VERIFIER_nondet_uint();
	const uint32_t UncompressedSize = __VERIFIER_nondet_uint();

	// NumBytesRead is the length of a successfully decoded 32-bit VarInt (1..5 bytes):
	__VERIFIER_assume((NumBytesRead >= 1U) && (NumBytesRead <= 5U));

	uint32_t PayloadLen = 0;
	const bool Ok = FormalKernels::CheckCompressedPacketBounds(PacketLen, NumBytesRead, UncompressedSize, PayloadLen);
	if (Ok)
	{
		assert(PacketLen > NumBytesRead);
		assert(PayloadLen == (PacketLen - NumBytesRead));
		assert(PayloadLen >= 1U);
		assert(PayloadLen < PacketLen);
		assert(UncompressedSize <= FormalKernels::MAX_UNCOMPRESSED_PACKET_SIZE);
	}
	else
	{
		assert((PacketLen <= NumBytesRead) || (UncompressedSize > FormalKernels::MAX_UNCOMPRESSED_PACKET_SIZE));
	}

	return 0;
}
