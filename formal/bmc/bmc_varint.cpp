// Bounded Model Checking harness (ESBMC / CBMC) for Cuberite VarInt32 & VarInt64 kernels
// Exact logic mirrored from src/ByteBuffer.cpp:460-508, 799-839

#include <cassert>
#include <cstddef>
#include <cstdint>

extern "C" {
	unsigned char __VERIFIER_nondet_uchar();
	unsigned int __VERIFIER_nondet_uint();
	unsigned long long __VERIFIER_nondet_ulonglong();
	void __VERIFIER_assume(int);
}

namespace VarInt
{
	static constexpr uint8_t SEGMENT_BITS = 0x7F;
	static constexpr uint8_t CONTINUE_BIT = 0x80;
	static constexpr size_t MOVE_BITS = 7;
	static constexpr size_t BYTE_COUNT = 5;
	static constexpr size_t BYTE_COUNT_LONG = 10;
}

static size_t WriteVarInt32(uint32_t a_Value, uint8_t a_Out[5])
{
	size_t Pos = 0;
	do
	{
		assert(Pos < VarInt::BYTE_COUNT);
		a_Out[Pos] = static_cast<uint8_t>((a_Value & VarInt::SEGMENT_BITS) | ((a_Value > VarInt::SEGMENT_BITS) ? VarInt::CONTINUE_BIT : 0x00));
		a_Value >>= VarInt::MOVE_BITS;
		Pos++;
	} while (a_Value > 0);
	return Pos;
}

static bool ReadVarInt32(const uint8_t * a_Buf, size_t a_Len, uint32_t & a_Value, size_t & a_Consumed)
{
	uint32_t Value = 0;
	size_t Shift = 0;
	size_t Idx = 0;
	uint8_t CurrentByte = 0;
	do
	{
		if (Shift >= 32)
		{
			return false;
		}
		if (Idx >= a_Len)
		{
			return false;
		}
		CurrentByte = a_Buf[Idx++];
		assert(Shift < 32);  // No shift UB
		Value |= (static_cast<uint32_t>(CurrentByte & VarInt::SEGMENT_BITS) << Shift);
		Shift += VarInt::MOVE_BITS;
	} while ((CurrentByte & VarInt::CONTINUE_BIT) != 0);
	a_Value = Value;
	a_Consumed = Idx;
	return true;
}

static size_t WriteVarInt64(uint64_t a_Value, uint8_t a_Out[10])
{
	size_t Pos = 0;
	do
	{
		assert(Pos < VarInt::BYTE_COUNT_LONG);
		a_Out[Pos] = static_cast<uint8_t>((a_Value & VarInt::SEGMENT_BITS) | ((a_Value > VarInt::SEGMENT_BITS) ? VarInt::CONTINUE_BIT : 0x00));
		a_Value >>= VarInt::MOVE_BITS;
		Pos++;
	} while (a_Value > 0);
	return Pos;
}

static bool ReadVarInt64(const uint8_t * a_Buf, size_t a_Len, uint64_t & a_Value, size_t & a_Consumed)
{
	uint64_t Value = 0;
	int Shift = 0;
	size_t Idx = 0;
	uint8_t b = 0;
	do
	{
		if (Shift >= 64)
		{
			return false;
		}
		if (Idx >= a_Len)
		{
			return false;
		}
		b = a_Buf[Idx++];
		assert(Shift >= 0 && Shift < 64);  // No shift UB
		Value |= (static_cast<uint64_t>(b & VarInt::SEGMENT_BITS) << Shift);
		Shift += 7;
	} while ((b & VarInt::CONTINUE_BIT) != 0);
	a_Value = Value;
	a_Consumed = Idx;
	return true;
}

int main()
{
	// 1. Prove WriteVarInt32 -> ReadVarInt32 exact round-trip for ALL 32-bit values:
	uint32_t orig32 = __VERIFIER_nondet_uint();
	uint8_t buf32[5] = {};
	size_t written32 = WriteVarInt32(orig32, buf32);
	assert(written32 >= 1 && written32 <= 5);
	uint32_t decoded32 = 0;
	size_t consumed32 = 0;
	bool ok32 = ReadVarInt32(buf32, written32, decoded32, consumed32);
	assert(ok32);
	assert(decoded32 == orig32);
	assert(consumed32 == written32);

	// 2. Prove arbitrary 6-byte wire stream NEVER triggers UB or reads > 5 bytes:
	uint8_t wire32[6];
	for (size_t i = 0; i < 6; ++i)
	{
		wire32[i] = __VERIFIER_nondet_uchar();
	}
	uint32_t out32 = 0;
	size_t c32 = 0;
	if (ReadVarInt32(wire32, 6, out32, c32))
	{
		assert(c32 >= 1 && c32 <= 5);
	}
	// If all 5 bytes have continuation bit set, ReadVarInt32 MUST reject:
	if ((wire32[0] & 0x80) && (wire32[1] & 0x80) && (wire32[2] & 0x80) &&
	    (wire32[3] & 0x80) && (wire32[4] & 0x80))
	{
		assert(!ReadVarInt32(wire32, 6, out32, c32));
	}

	// 3. Prove WriteVarInt64 -> ReadVarInt64 exact round-trip for ALL 64-bit values:
	uint64_t orig64 = __VERIFIER_nondet_ulonglong();
	uint8_t buf64[10] = {};
	size_t written64 = WriteVarInt64(orig64, buf64);
	assert(written64 >= 1 && written64 <= 10);
	uint64_t decoded64 = 0;
	size_t consumed64 = 0;
	bool ok64 = ReadVarInt64(buf64, written64, decoded64, consumed64);
	assert(ok64);
	assert(decoded64 == orig64);
	assert(consumed64 == written64);

	// 4. Prove arbitrary 11-byte wire stream NEVER triggers shift UB or reads > 10 bytes:
	uint8_t wire64[11];
	for (size_t i = 0; i < 11; ++i)
	{
		wire64[i] = __VERIFIER_nondet_uchar();
	}
	uint64_t out64 = 0;
	size_t c64 = 0;
	if (ReadVarInt64(wire64, 11, out64, c64))
	{
		assert(c64 >= 1 && c64 <= 10);
	}
	return 0;
}
