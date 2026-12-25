// FuzzCompression.cpp
//
// libFuzzer target for Cuberite's StringCompression and CircularBufferCompressor/Extractor.

#include "Globals.h"
#include "ByteBuffer.h"
#include "StringCompression.h"
#include "CircularBufferCompressor.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <fuzzer/FuzzedDataProvider.h>


extern "C" int LLVMFuzzerTestOneInput(const uint8_t * a_Data, size_t a_Size)
{
	FuzzedDataProvider FDP(a_Data, a_Size);
	const uint8_t Mode = FDP.ConsumeIntegralInRange<uint8_t>(0, 4);

	try
	{
		switch (Mode)
		{
			case 0:
			{
				// ExtractZLib with explicit uncompressed size (as used in Minecraft protocol packets):
				const size_t UncompressedSize = FDP.ConsumeIntegralInRange<size_t>(0, 4 MiB);
				const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
				Compression::Extractor Extractor;
				const auto Res = Extractor.ExtractZLib({ Payload.data(), Payload.size() }, UncompressedSize);
				(void)Res.GetView();
				break;
			}
			case 1:
			{
				// ExtractZLib with auto-growing buffer:
				const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
				Compression::Extractor Extractor;
				const auto Res = Extractor.ExtractZLib({ Payload.data(), Payload.size() });
				(void)Res.GetView();
				break;
			}
			case 2:
			{
				// ExtractGZip with auto-growing buffer:
				const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
				Compression::Extractor Extractor;
				const auto Res = Extractor.ExtractGZip({ Payload.data(), Payload.size() });
				(void)Res.GetView();
				break;
			}
			case 3:
			{
				// CircularBufferExtractor fed via cByteBuffer (matching Protocol_1_8::AddReceivedData):
				const size_t UncompressedSize = FDP.ConsumeIntegralInRange<size_t>(0, 2 MiB);
				const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
				cByteBuffer Buffer(Payload.size() + 16);
				if (Buffer.Write(Payload.data(), Payload.size()))
				{
					CircularBufferExtractor Extractor;
					Extractor.ReadFrom(Buffer, Payload.size());
					const auto Res = Extractor.Extract(UncompressedSize);
					(void)Res.GetView();
				}
				break;
			}
			case 4:
			{
				// Compress -> Extract roundtrip verification:
				const int Level = FDP.ConsumeIntegralInRange<int>(0, 12);
				const auto Payload = FDP.ConsumeRemainingBytes<std::byte>();
				Compression::Compressor Compressor(Level);
				Compression::Extractor Extractor;

				const auto Compressed = Compressor.CompressZLib({ Payload.data(), Payload.size() });
				const auto Roundtrip = Extractor.ExtractZLib(Compressed.GetView(), Payload.size());
				if ((Roundtrip.GetView().size() != Payload.size()) ||
					((Payload.size() > 0) && (std::memcmp(Roundtrip.GetView().data(), Payload.data(), Payload.size()) != 0)))
				{
					std::abort();
				}
				break;
			}
		}
	}
	catch (const std::exception &)
	{
		// Expected for malformed compressed streams.
	}

	return 0;
}
