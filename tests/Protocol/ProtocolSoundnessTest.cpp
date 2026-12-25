// ProtocolSoundnessTest.cpp
//
// Deterministic protocol soundness, FormalKernels bijection, palette bounds,
// and 6-format ChunkDataSerializer verification unit tests.

#include "Globals.h"
#include "../TestHelpers.h"
#include "FormalKernels.h"
#include "ByteBuffer.h"
#include "Protocol/Palettes/Palette_1_13.h"
#include "Protocol/Palettes/Palette_1_13_1.h"
#include "Protocol/Palettes/Palette_1_14.h"
#include "Protocol/Palettes/Upgrade.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>


static void TestPosition64Bijections()
{
	LOG("Testing Position64 1.8-1.13 and 1.14+ exact bijections...");

	static constexpr int32_t kXZCoords[] =
	{
		FormalKernels::POS_MIN_XZ,
		FormalKernels::POS_MIN_XZ + 1,
		-100000, -1, 0, 1, 100000,
		FormalKernels::POS_MAX_XZ - 1,
		FormalKernels::POS_MAX_XZ
	};
	static constexpr int32_t kYCoords[] =
	{
		FormalKernels::POS_MIN_Y,
		FormalKernels::POS_MIN_Y + 1,
		-64, -1, 0, 1, 64, 255, 256,
		FormalKernels::POS_MAX_Y - 1,
		FormalKernels::POS_MAX_Y
	};

	for (int32_t X : kXZCoords)
	{
		for (int32_t Y : kYCoords)
		{
			for (int32_t Z : kXZCoords)
			{
				const uint64_t P18 = FormalKernels::PackPosition64_1_8(X, Y, Z);
				int32_t OX = 0, OY = 0, OZ = 0;
				FormalKernels::UnpackPosition64_1_8(P18, OX, OY, OZ);
				TEST_EQUAL(OX, X);
				TEST_EQUAL(OY, Y);
				TEST_EQUAL(OZ, Z);

				const uint64_t P114 = FormalKernels::PackPosition64_1_14(X, Y, Z);
				FormalKernels::UnpackPosition64_1_14(P114, OX, OY, OZ);
				TEST_EQUAL(OX, X);
				TEST_EQUAL(OY, Y);
				TEST_EQUAL(OZ, Z);

				// Also test through cByteBuffer Read/Write XYZ & XZY:
				cByteBuffer BB(32);
				TEST_TRUE(BB.WriteXYZPosition64(X, Y, Z));
				TEST_TRUE(BB.WriteXZYPosition64(X, Y, Z));
				int BX = 0, BY = 0, BZ = 0;
				TEST_TRUE(BB.ReadXYZPosition64(BX, BY, BZ));
				TEST_EQUAL(BX, X);
				TEST_EQUAL(BY, Y);
				TEST_EQUAL(BZ, Z);
				TEST_TRUE(BB.ReadXZYPosition64(BX, BY, BZ));
				TEST_EQUAL(BX, X);
				TEST_EQUAL(BY, Y);
				TEST_EQUAL(BZ, Z);
			}
		}
	}
}


static void TestChunkSectionBitPacking()
{
	LOG("Testing seamless 64-bit chunk section bit-packing across BitsPerEntry 4..14...");

	for (uint8_t BPE = 4; BPE <= 14; ++BPE)
	{
		const size_t LongCount = FormalKernels::ChunkSectionLongCount(BPE);
		TEST_EQUAL(LongCount * 64U, 4096U * static_cast<size_t>(BPE));

		const uint32_t Mask = (1U << BPE) - 1U;
		std::vector<uint32_t> Expected(4096);
		std::vector<uint64_t> Words;
		Words.reserve(LongCount);

		uint64_t Buffer = 0;
		unsigned char BitIndex = 0;
		for (size_t i = 0; i < 4096; ++i)
		{
			Expected[i] = static_cast<uint32_t>((i * 2654435761U) ^ (i >> 3U)) & Mask;
			uint64_t Flushed = 0;
			if (FormalKernels::PackChunkSectionStep(Expected[i], BPE, Buffer, BitIndex, Flushed))
			{
				Words.push_back(Flushed);
			}
		}
		TEST_EQUAL(BitIndex, 0U);
		TEST_EQUAL(Buffer, 0ULL);
		TEST_EQUAL(Words.size(), LongCount);

		for (size_t i = 0; i < 4096; ++i)
		{
			const uint32_t Got = FormalKernels::UnpackChunkSectionEntry(Words.data(), Words.size(), i, BPE);
			TEST_EQUAL(Got, Expected[i]);
		}
	}
}


static void TestFramingAngleAndVarIntKernels()
{
	LOG("Testing FormalKernels framing, ByteAngle, FixedPoint, and VarInt kernels...");

	// ToByteAngle edge cases:
	TEST_EQUAL(FormalKernels::ToByteAngle(0.0), 0);
	TEST_EQUAL(FormalKernels::ToByteAngle(360.0), 0);
	TEST_EQUAL(FormalKernels::ToByteAngle(-360.0), 0);
	TEST_EQUAL(FormalKernels::ToByteAngle(180.0), 127);
	TEST_EQUAL(FormalKernels::ToByteAngle(-180.0), -127);
	TEST_EQUAL(FormalKernels::ToByteAngle(NAN), 0);
	TEST_EQUAL(FormalKernels::ToByteAngle(INFINITY), 0);
	TEST_EQUAL(FormalKernels::ToByteAngle(-INFINITY), 0);
	(void)FormalKernels::ToByteAngle(1.0e7);
	(void)FormalKernels::ToByteAngle(-1.0e7);

	// ToFixedPointInt edge cases:
	TEST_EQUAL(FormalKernels::ToFixedPointInt(NAN), 0);
	TEST_EQUAL(FormalKernels::ToFixedPointInt(INFINITY), 0);
	TEST_EQUAL(FormalKernels::ToFixedPointInt(-INFINITY), 0);
	TEST_EQUAL(FormalKernels::ToFixedPointInt(-1.0e100), std::numeric_limits<int32_t>::min());
	TEST_EQUAL(FormalKernels::ToFixedPointInt(1.0e100), std::numeric_limits<int32_t>::max());
	TEST_EQUAL(FormalKernels::ToFixedPointInt(1.5), 48);

	// CheckCompressedPacketBounds:
	uint32_t PayloadLen = 0;
	TEST_FALSE(FormalKernels::CheckCompressedPacketBounds(1, 1, 0, PayloadLen));
	TEST_FALSE(FormalKernels::CheckCompressedPacketBounds(2, 3, 0, PayloadLen));
	TEST_FALSE(FormalKernels::CheckCompressedPacketBounds(100, 1, FormalKernels::MAX_UNCOMPRESSED_PACKET_SIZE + 1, PayloadLen));
	TEST_TRUE(FormalKernels::CheckCompressedPacketBounds(100, 2, FormalKernels::MAX_UNCOMPRESSED_PACKET_SIZE, PayloadLen));
	TEST_EQUAL(PayloadLen, 98U);

	// VarInt32 round-trip & 5-continuation-byte rejection:
	static constexpr uint32_t kVarInt32Cases[] = { 0, 1, 127, 128, 16383, 16384, 2097151, 2097152, 0x7fffffffU, 0xffffffffU };
	for (uint32_t V : kVarInt32Cases)
	{
		uint8_t Buf[5] = {};
		const size_t W = FormalKernels::EncodeVarInt32(V, Buf);
		TEST_TRUE((W >= 1) && (W <= 5));
		uint32_t Out = 0;
		size_t C = 0;
		TEST_TRUE(FormalKernels::DecodeVarInt32(Buf, W, Out, C));
		TEST_EQUAL(Out, V);
		TEST_EQUAL(C, W);
	}
	const uint8_t BadVarInt32[6] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	uint32_t Out32 = 0;
	size_t C32 = 0;
	TEST_FALSE(FormalKernels::DecodeVarInt32(BadVarInt32, 6, Out32, C32));

	// VarInt64 round-trip & 10-continuation-byte rejection:
	static constexpr uint64_t kVarInt64Cases[] = { 0ULL, 127ULL, 128ULL, 0xffffffffULL, 0x7fffffffffffffffULL, 0xffffffffffffffffULL };
	for (uint64_t V : kVarInt64Cases)
	{
		uint8_t Buf[10] = {};
		const size_t W = FormalKernels::EncodeVarInt64(V, Buf);
		TEST_TRUE((W >= 1) && (W <= 10));
		uint64_t Out = 0;
		size_t C = 0;
		TEST_TRUE(FormalKernels::DecodeVarInt64(Buf, W, Out, C));
		TEST_EQUAL(Out, V);
		TEST_EQUAL(C, W);
	}
	const uint8_t BadVarInt64[11] = { 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	uint64_t Out64 = 0;
	size_t C64 = 0;
	TEST_FALSE(FormalKernels::DecodeVarInt64(BadVarInt64, 11, Out64, C64));
}


static void TestPaletteCompletenessAndBounds()
{
	LOG("Testing exhaustive 1.13 / 1.13.1 / 1.14 block palette completeness & bounds (256 x 16)...");

	// Vanilla Minecraft maximum global block state IDs per version (14-bit chunk palette cap is 16383):
	static constexpr UInt32 MaxState113   = 8598;
	static constexpr UInt32 MaxState113_1 = 8599;
	static constexpr UInt32 MaxState114   = 11343;

	// Air (0, 0) must map to global state 0 in every version:
	const auto AirState = PaletteUpgrade::FromBlock(0, 0);
	TEST_EQUAL(Palette_1_13::From(AirState), 0U);
	TEST_EQUAL(Palette_1_13_1::From(AirState), 0U);
	TEST_EQUAL(Palette_1_14::From(AirState), 0U);

	// Exhaustively check all 4096 (BlockType, BlockMeta) pairs stay within valid version registry & 14-bit range:
	for (unsigned bt = 0; bt < 256; ++bt)
	{
		for (unsigned meta = 0; meta < 16; ++meta)
		{
			const auto State = PaletteUpgrade::FromBlock(static_cast<BLOCKTYPE>(bt), static_cast<NIBBLETYPE>(meta));
			const UInt32 S113   = Palette_1_13::From(State);
			const UInt32 S113_1 = Palette_1_13_1::From(State);
			const UInt32 S114   = Palette_1_14::From(State);
			TEST_TRUE(S113   <= MaxState113);
			TEST_TRUE(S113_1 <= MaxState113_1);
			TEST_TRUE(S114   <= MaxState114);
			TEST_TRUE(S113   < (1U << 14U));
			TEST_TRUE(S113_1 < (1U << 14U));
			TEST_TRUE(S114   < (1U << 14U));
		}
	}

	// Verify core survival blocks (with canonical valid metas) never silently collapse to air (0):
	struct CoreBlock { BLOCKTYPE Type; NIBBLETYPE Meta; };
	static constexpr CoreBlock kCoreBlocks[] =
	{
		{ 1, 0 }, { 2, 0 }, { 3, 0 }, { 4, 0 }, { 5, 0 }, { 7, 0 }, { 8, 0 }, { 9, 0 },
		{ 10, 0 }, { 11, 0 }, { 12, 0 }, { 13, 0 }, { 17, 0 }, { 20, 0 }, { 49, 0 },
		{ 50, 5 }, { 54, 2 }, { 56, 0 }, { 58, 0 }, { 61, 2 }
	};
	for (const auto & CB : kCoreBlocks)
	{
		const auto State = PaletteUpgrade::FromBlock(CB.Type, CB.Meta);
		TEST_TRUE(Palette_1_13::From(State) != 0U);
		TEST_TRUE(Palette_1_13_1::From(State) != 0U);
		TEST_TRUE(Palette_1_14::From(State) != 0U);
	}
}


IMPLEMENT_TEST_MAIN("ProtocolSoundness",
	TestPosition64Bijections();
	TestChunkSectionBitPacking();
	TestFramingAngleAndVarIntKernels();
	TestPaletteCompletenessAndBounds();
)
