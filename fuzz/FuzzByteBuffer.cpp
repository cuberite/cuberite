// FuzzByteBuffer.cpp
//
// libFuzzer target for Cuberite's cByteBuffer ring-buffer and VarInt/protocol readers.

#include "Globals.h"
#include "ByteBuffer.h"
#include "UUID.h"

#include <cstddef>
#include <cstdint>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const size_t BufSize = FDP.ConsumeIntegralInRange<size_t>(1, 4096);
	cByteBuffer Buffer(BufSize);

	for (int Step = 0; (Step < 256) && (FDP.remaining_bytes() > 0); ++Step)
	{
		const uint8_t Op = FDP.ConsumeIntegralInRange<uint8_t>(0, 21);
		switch (Op)
		{
			case 0:
			{
				const auto Chunk = FDP.ConsumeBytes<uint8_t>(FDP.ConsumeIntegralInRange<size_t>(0, 256));
				(void)Buffer.Write(Chunk.data(), Chunk.size());
				break;
			}
			case 1:  { Int8 v = 0; (void)Buffer.ReadBEInt8(v); break; }
			case 2:  { Int16 v = 0; (void)Buffer.ReadBEInt16(v); break; }
			case 3:  { Int32 v = 0; (void)Buffer.ReadBEInt32(v); break; }
			case 4:  { Int64 v = 0; (void)Buffer.ReadBEInt64(v); break; }
			case 5:  { UInt8 v = 0; (void)Buffer.ReadBEUInt8(v); break; }
			case 6:  { UInt16 v = 0; (void)Buffer.ReadBEUInt16(v); break; }
			case 7:  { UInt32 v = 0; (void)Buffer.ReadBEUInt32(v); break; }
			case 8:  { UInt64 v = 0; (void)Buffer.ReadBEUInt64(v); break; }
			case 9:  { float v = 0; (void)Buffer.ReadBEFloat(v); break; }
			case 10: { double v = 0; (void)Buffer.ReadBEDouble(v); break; }
			case 11: { bool v = false; (void)Buffer.ReadBool(v); break; }
			case 12: { UInt32 v = 0; (void)Buffer.ReadVarInt32(v); break; }
			case 13: { UInt64 v = 0; (void)Buffer.ReadVarInt64(v); break; }
			case 14: { AString s; (void)Buffer.ReadVarUTF8String(s); break; }
			case 15: { int v = 0; (void)Buffer.ReadLEInt(v); break; }
			case 16: { Vector3i p; (void)Buffer.ReadXYZPosition64(p); break; }
			case 17: { Vector3i p; (void)Buffer.ReadXZYPosition64(p); break; }
			case 18: { cUUID u; (void)Buffer.ReadUUID(u); break; }
			case 19:
			{
				const size_t Count = FDP.ConsumeIntegralInRange<size_t>(0, 512);
				(void)Buffer.SkipRead(Count);
				break;
			}
			case 20:
			{
				const size_t DstSize = FDP.ConsumeIntegralInRange<size_t>(1, 512);
				const size_t Count = FDP.ConsumeIntegralInRange<size_t>(0, 512);
				cByteBuffer Dst(DstSize);
				(void)Buffer.ReadToByteBuffer(Dst, Count);
				Dst.CheckValid();
				break;
			}
			case 21:
			{
				if (FDP.ConsumeBool())
				{
					Buffer.CommitRead();
				}
				else
				{
					ContiguousByteBuffer Again;
					Buffer.ReadAgain(Again);
					Buffer.ResetRead();
				}
				break;
			}
		}

		Buffer.CheckValid();
	}

	return 0;
}
