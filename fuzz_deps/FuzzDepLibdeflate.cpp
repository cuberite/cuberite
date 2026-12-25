// FuzzDepLibdeflate.cpp
// libFuzzer harness for vendored lib/libdeflate (v1.27) + Cuberite's StringCompression:
// Tests raw deflate, zlib, and gzip decompression on untrusted inputs,
// compression+decompression roundtrips across levels 0-12, and Cuberite's
// Compression::Compressor / Compression::Extractor wrappers.

#include "Globals.h"
#include "StringCompression.h"
#include <libdeflate.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * Data, size_t Size)
{
	if (Size < 2 || Size > 65536)
	{
		return 0;
	}

	static thread_local libdeflate_decompressor * decomp = libdeflate_alloc_decompressor();
	if (decomp == nullptr)
	{
		return 0;
	}

	const uint8_t mode = Data[0] % 4;
	const uint8_t opt = Data[1];
	const uint8_t * payload = Data + 2;
	const size_t payloadSize = Size - 2;

	if (mode == 0)
	{
		// Direct decompression of raw deflate, zlib, and gzip into bounded output buffer:
		const size_t outCap = 1 + (static_cast<size_t>(opt) * 256);  // 1..65281 bytes
		std::vector<uint8_t> out(outCap);
		size_t actualIn = 0;
		size_t actualOut = 0;

		(void)libdeflate_deflate_decompress_ex(decomp, payload, payloadSize, out.data(), out.size(), &actualIn, &actualOut);
		(void)libdeflate_zlib_decompress_ex(decomp, payload, payloadSize, out.data(), out.size(), &actualIn, &actualOut);
		(void)libdeflate_gzip_decompress_ex(decomp, payload, payloadSize, out.data(), out.size(), &actualIn, &actualOut);
	}
	else if (mode == 1)
	{
		// Compression + decompression roundtrip across levels 0..12:
		const int level = opt % 13;
		libdeflate_compressor * comp = libdeflate_alloc_compressor(level);
		if (comp == nullptr)
		{
			return 0;
		}

		const uint8_t fmt = (opt >> 4) % 3;
		size_t bound = 0;
		if (fmt == 0)
		{
			bound = libdeflate_deflate_compress_bound(comp, payloadSize);
		}
		else if (fmt == 1)
		{
			bound = libdeflate_zlib_compress_bound(comp, payloadSize);
		}
		else
		{
			bound = libdeflate_gzip_compress_bound(comp, payloadSize);
		}

		std::vector<uint8_t> compressed(bound);
		size_t compSize = 0;
		if (fmt == 0)
		{
			compSize = libdeflate_deflate_compress(comp, payload, payloadSize, compressed.data(), compressed.size());
		}
		else if (fmt == 1)
		{
			compSize = libdeflate_zlib_compress(comp, payload, payloadSize, compressed.data(), compressed.size());
		}
		else
		{
			compSize = libdeflate_gzip_compress(comp, payload, payloadSize, compressed.data(), compressed.size());
		}

		if (compSize == 0)
		{
			libdeflate_free_compressor(comp);
			__builtin_trap();
		}

		std::vector<uint8_t> roundtrip(payloadSize > 0 ? payloadSize : 1);
		size_t actualOut = 0;
		libdeflate_result res = LIBDEFLATE_BAD_DATA;
		if (fmt == 0)
		{
			res = libdeflate_deflate_decompress(decomp, compressed.data(), compSize, roundtrip.data(), payloadSize, &actualOut);
		}
		else if (fmt == 1)
		{
			res = libdeflate_zlib_decompress(decomp, compressed.data(), compSize, roundtrip.data(), payloadSize, &actualOut);
		}
		else
		{
			res = libdeflate_gzip_decompress(decomp, compressed.data(), compSize, roundtrip.data(), payloadSize, &actualOut);
		}

		libdeflate_free_compressor(comp);

		if ((res != LIBDEFLATE_SUCCESS) || (actualOut != payloadSize))
		{
			__builtin_trap();
		}
		if ((payloadSize > 0) && (std::memcmp(roundtrip.data(), payload, payloadSize) != 0))
		{
			__builtin_trap();
		}
	}
	else if (mode == 2)
	{
		// Cuberite's Compression::Extractor on untrusted zlib/gzip inputs:
		ContiguousByteBufferView view(reinterpret_cast<const std::byte *>(payload), payloadSize);
		Compression::Extractor extractor;
		try
		{
			if ((opt & 0x03) == 0)
			{
				(void)extractor.ExtractZLib(view);
			}
			else if ((opt & 0x03) == 1)
			{
				(void)extractor.ExtractGZip(view);
			}
			else
			{
				const size_t expectedSize = static_cast<size_t>(opt) * 64;
				(void)extractor.ExtractZLib(view, expectedSize);
			}
		}
		catch (const std::runtime_error &)
		{
			// Expected on malformed compressed streams
		}
	}
	else
	{
		// Cuberite's Compression::Compressor + Extractor roundtrip:
		ContiguousByteBufferView view(reinterpret_cast<const std::byte *>(payload), payloadSize);
		const int level = opt % 13;
		Compression::Compressor comp(level);
		Compression::Extractor ext;

		if ((opt & 0x10) == 0)
		{
			auto z = comp.CompressZLib(view);
			auto u = ext.ExtractZLib(z.GetView(), payloadSize);
			if ((u.Size != payloadSize) || ((payloadSize > 0) && (std::memcmp(u.GetView().data(), payload, payloadSize) != 0)))
			{
				__builtin_trap();
			}
		}
		else
		{
			auto g = comp.CompressGZip(view);
			auto u = ext.ExtractGZip(g.GetView());
			if ((u.Size != payloadSize) || ((payloadSize > 0) && (std::memcmp(u.GetView().data(), payload, payloadSize) != 0)))
			{
				__builtin_trap();
			}
		}
	}

	return 0;
}
