
// ByteBufferTest.cpp

// Implements the main app entrypoint for the cByteBuffer class test

#include "Globals.h"
#include "../TestHelpers.h"
#include "ByteBuffer.h"
#include "FormalKernels.h"
#include <cmath>
#include <limits>





static void TestRead(void)
{
	cByteBuffer buf(50);
	buf.Write("\x05\xac\x02\x00", 4);
	UInt32 v1;
	TEST_TRUE(buf.ReadVarInt(v1));
	TEST_EQUAL(v1, 5);
	UInt32 v2;
	TEST_TRUE(buf.ReadVarInt(v2));
	TEST_EQUAL(v2, 300);
	UInt32 v3;
	TEST_TRUE(buf.ReadVarInt(v3));
	TEST_EQUAL(v3, 0);
}





static void TestWrite(void)
{
	cByteBuffer buf(50);
	buf.WriteVarInt32(5);
	buf.WriteVarInt32(300);
	buf.WriteVarInt32(0);
	ContiguousByteBuffer All;
	buf.ReadAll(All);
	TEST_EQUAL(All.size(), 4);
	TEST_EQUAL(memcmp(All.data(), "\x05\xac\x02\x00", All.size()), 0);
}





static void TestWrap(void)
{
	cByteBuffer buf(3);
	for (int i = 0; i < 1000; i++)
	{
		size_t FreeSpace = buf.GetFreeSpace();
		TEST_EQUAL(buf.GetReadableSpace(), 0);
		TEST_GREATER_THAN_OR_EQUAL(FreeSpace, 1);
		TEST_TRUE(buf.Write("a", 1));
		TEST_TRUE(buf.CanReadBytes(1));
		TEST_EQUAL(buf.GetReadableSpace(), 1);
		UInt8 v = 0;
		TEST_TRUE(buf.ReadBEUInt8(v));
		TEST_EQUAL(v, 'a');
		TEST_EQUAL(buf.GetReadableSpace(), 0);
		buf.CommitRead();
		TEST_EQUAL(buf.GetFreeSpace(), FreeSpace);  // We're back to normal
	}
}





static void TestXYZPositionRoundtrip(void)
{
	cByteBuffer buf(50);
	buf.WriteXYZPosition64(-33554432, -2048, -33554432); // Testing the minimun values
	int x, y, z;
	TEST_TRUE(buf.ReadXYZPosition64(x, y, z));
	TEST_EQUAL(x, -33554432);
	TEST_EQUAL(y, -2048);
	TEST_EQUAL(z, -33554432);
}





static void TestXZYPositionRoundtrip(void)
{
	cByteBuffer buf(50);
	buf.WriteXZYPosition64(-33554432, -2048, -33554432); // Testing the minimun values
	int x, y, z;
	TEST_TRUE(buf.ReadXZYPosition64(x, y, z));
	TEST_EQUAL(x, -33554432);
	TEST_EQUAL(y, -2048);
	TEST_EQUAL(z, -33554432);
}





static void TestFiniteMathSafety(void)
{
	// Ensure -fno-finite-math-only is active so std::isfinite() is NOT optimized away
	// to constant true in optimized builds when validating untrusted network floats/doubles:
	cByteBuffer buf(64);
	// Big-endian IEEE-754 float NaN (0x7fc00000), +Inf (0x7f800000), -Inf (0xff800000), 1.5f (0x3fc00000):
	buf.Write("\x7f\xc0\x00\x00\x7f\x80\x00\x00\xff\x80\x00\x00\x3f\xc0\x00\x00", 16);
	// Big-endian IEEE-754 double NaN, +Inf, -Inf, 42.0:
	buf.Write(
		"\x7f\xf8\x00\x00\x00\x00\x00\x00"
		"\x7f\xf0\x00\x00\x00\x00\x00\x00"
		"\xff\xf0\x00\x00\x00\x00\x00\x00"
		"\x40\x45\x00\x00\x00\x00\x00\x00",
		32
	);

	float fNan = 0, fPosInf = 0, fNegInf = 0, fOk = 0;
	TEST_TRUE(buf.ReadBEFloat(fNan));
	TEST_TRUE(buf.ReadBEFloat(fPosInf));
	TEST_TRUE(buf.ReadBEFloat(fNegInf));
	TEST_TRUE(buf.ReadBEFloat(fOk));
	volatile float vfNan = fNan;
	volatile float vfPosInf = fPosInf;
	volatile float vfNegInf = fNegInf;
	volatile float vfOk = fOk;
	TEST_FALSE(std::isfinite(static_cast<float>(vfNan)));
	TEST_FALSE(std::isfinite(static_cast<float>(vfPosInf)));
	TEST_FALSE(std::isfinite(static_cast<float>(vfNegInf)));
	TEST_TRUE(std::isfinite(static_cast<float>(vfOk)));

	double dNan = 0, dPosInf = 0, dNegInf = 0, dOk = 0;
	TEST_TRUE(buf.ReadBEDouble(dNan));
	TEST_TRUE(buf.ReadBEDouble(dPosInf));
	TEST_TRUE(buf.ReadBEDouble(dNegInf));
	TEST_TRUE(buf.ReadBEDouble(dOk));
	volatile double vdNan = dNan;
	volatile double vdPosInf = dPosInf;
	volatile double vdNegInf = dNegInf;
	volatile double vdOk = dOk;
	TEST_FALSE(std::isfinite(static_cast<double>(vdNan)));
	TEST_FALSE(std::isfinite(static_cast<double>(vdPosInf)));
	TEST_FALSE(std::isfinite(static_cast<double>(vdNegInf)));
	TEST_TRUE(std::isfinite(static_cast<double>(vdOk)));
}





static void TestFormalKernels(void)
{
	constexpr int MinI = std::numeric_limits<int>::min();
	constexpr int MaxI = std::numeric_limits<int>::max();

	// Unrestricted 32-bit int domain must never overflow or UB, and must match truncating integer division
	// across GCC, Clang, and MSVC (including decreasing segments like (0, 2, 10, 9, 1) -> 10):
	TEST_EQUAL(FormalKernels::InterpolateProbab(0, 100, 10, 20, 50), 15);
	TEST_EQUAL(FormalKernels::InterpolateProbab(0, 2, 10, 9, 1), 10);
	TEST_EQUAL(FormalKernels::InterpolateProbab(0, 2, 10, 7, 1), 9);
	TEST_EQUAL(FormalKernels::InterpolateProbab(MinI, MaxI, MinI, MaxI, MaxI), MaxI);
	TEST_EQUAL(FormalKernels::InterpolateProbab(MinI, MaxI, MinI, MaxI, MinI), MinI);
	TEST_EQUAL(FormalKernels::InterpolateProbab(0, 1, MinI, MaxI, MaxI), MaxI);
	TEST_EQUAL(FormalKernels::InterpolateProbab(0, 1, MaxI, MinI, MaxI), MinI);

	// RFC 9112 section 7.1.1 chunk extension body allows quoted-string chars and BWS, rejects CTLs:
	TEST_TRUE(FormalKernels::IsHttpChunkExtChar('"'));
	TEST_TRUE(FormalKernels::IsHttpChunkExtChar('\\'));
	TEST_TRUE(FormalKernels::IsHttpChunkExtChar(' '));
	TEST_TRUE(FormalKernels::IsHttpChunkExtChar('\t'));
	TEST_FALSE(FormalKernels::IsHttpChunkExtChar('\0'));
	TEST_FALSE(FormalKernels::IsHttpChunkExtChar('\r'));
	TEST_FALSE(FormalKernels::IsHttpChunkExtChar('\n'));
	TEST_FALSE(FormalKernels::IsHttpChunkExtChar(0x7FU));
}





IMPLEMENT_TEST_MAIN("ByteBuffer",
	TestRead();
	TestWrite();
	TestWrap();
	TestXYZPositionRoundtrip();
	TestXZYPositionRoundtrip();
	TestFiniteMathSafety();
	TestFormalKernels();
)
